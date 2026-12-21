/*
LASS (additive sound synthesis library)
Copyright (C) 2005  Sever Tipei (s-tipei@uiuc.edu)

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/

//----------------------------------------------------------------------------//
//
//	GpuSynth.cu
//
//	Device side of the gpu-fast renderer. Must be compiled with --fmad=false:
//	the arithmetic mirrors the CPU's separately rounded operations, and a
//	fused multiply-add would round differently.
//
//	Adapted from DISSCO 2.1 viskores-restructure f82c0a9 / 83d5a05 / 3a8b566
//	(fused device synthesis, device-side envelope evaluation, arena and stream
//	pool). Unlike 2.1, loudness stays on the CPU (exact), the phase
//	accumulators are the CPU's sequential float recurrences rather than
//	double-precision scans, and envelopes accumulate like the CPU iterator, so
//	the result matches the CPU render instead of a looser tolerance.
//
//----------------------------------------------------------------------------//

#include "GpuSynth.h"
#include "RenderRandom.h"

#include <cuda_runtime.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <new>
#include <string>

namespace lass_gpu {
namespace {

constexpr int kThreads = 256;

struct DeviceRef
{
	const float* dense;
	float constant;
	__device__ float at(std::int64_t s) const { return dense ? dense[s] : constant; }
};

inline unsigned blocks(std::int64_t n) { return (unsigned) ((n + kThreads - 1) / kThreads); }

//----------------------------------------------------------------------------//
// Streams

// Last segment in [begin, end) whose start <= s.
__device__ int findSegment(const StreamSegment* segments, int begin, int end, std::int64_t s)
{
	int lo = begin, hi = end - 1;
	while (lo < hi) {
		int mid = (lo + hi + 1) >> 1;
		if (segments[mid].start <= s) lo = mid; else hi = mid - 1;
	}
	return lo;
}

// Fill, keys and exponential segments: one thread per sample of each segment-built stream (these
// are numbered 0 .. numStreams-1 here, in `values` order).
__global__ void evalFillSegments(const DenseStream* streams, int numStreams,
                                  const StreamSegment* segments,
                                  const float* hostValues, float* values, std::int64_t n)
{
	std::int64_t i = (std::int64_t) blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= (std::int64_t) numStreams * n) return;
	int d = (int) (i / n);
	std::int64_t s = i - (std::int64_t) d * n;
	const DenseStream& stream = streams[d];
	if (s >= stream.total) return;
	const StreamSegment& seg = segments[findSegment(segments, stream.segmentBegin,
	                                                stream.segmentEnd, s)];
	if (seg.kind == SEG_FILL)
		values[i] = seg.vFrom;
	else if (seg.kind == SEG_KEYS)
		values[i] = keysValue(seg, s);
	else if (seg.kind == SEG_EXPONENTIAL)
		values[i] = exponentialValue(seg.vFrom, seg.vTo,
		                             hostValues[seg.table + (s - seg.start)], seg.powAlpha);
}

// Linear segments: one thread per segment, accumulating like
// LinearInterpolatorIterator::next() (value_ += delta_ each sample).
__global__ void evalLinearSegments(const StreamSegment* segments,
                                   const int* segmentStream, int numSegments,
                                   float* values, std::int64_t n)
{
	int k = blockIdx.x * blockDim.x + threadIdx.x;
	if (k >= numSegments) return;
	const StreamSegment& seg = segments[k];
	if (seg.kind != SEG_LINEAR) return;
	float* out = values + (std::int64_t) segmentStream[k] * n;
	float value = seg.vFrom;
	float delta = (seg.vTo - seg.vFrom) / ((float) seg.steps);
	std::int64_t end = seg.start + seg.count;
	if (end > n) end = n;
	for (std::int64_t s = seg.start; s < end; s++) {
		out[s] = value;
		value += delta;
	}
}

// Past its last emitted sample an iterator keeps returning that value.
__global__ void holdTails(const DenseStream* streams, int numStreams, float* values, std::int64_t n)
{
	std::int64_t i = (std::int64_t) blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= (std::int64_t) numStreams * n) return;
	int d = (int) (i / n);
	std::int64_t s = i - (std::int64_t) d * n;
	const DenseStream& stream = streams[d];
	if (s < stream.total) return;
	values[i] = values[(std::int64_t) d * n + stream.total - 1];
}

//----------------------------------------------------------------------------//
// Carrier phases (Partial::render): carrier = pmod(carrier + step) at each
// sample, from 0, with step = sampleFrequency(...) / samplingRate. Row p of
// `phases` is partial p's, `stride` values long (n rounded up to whole
// batches). The steps are made first, one thread each; then the phases, which
// are serial float additions, replace them.
// -- Tony Chai, 2026

constexpr int kBatch = 1024; // samples of a row added up at a time
// Samples per launch of the serial kernel: a launch stays far below the 2 s
// after which Windows resets a GPU, however long the sound.
constexpr std::int64_t kSerialSamples = 1 << 21;

__global__ void phaseSteps(const DeviceRef* refs, const PartialInfo* info, int partials,
                           std::int64_t n, std::int64_t stride, const float* hostValues,
                           unsigned samplingRate, float* phases)
{
	std::int64_t i = (std::int64_t) blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= (std::int64_t) partials * stride) return;
	int p = (int) (i / stride);
	std::int64_t s = i - (std::int64_t) p * stride;
	if (s >= n) {
		phases[i] = 0;
		return;
	}
	const DeviceRef* r = refs + p * STREAM_COUNT;
	const PartialInfo& pi = info[p];
	// Without vibrato its amplitude and sine are 0, as Partial::render's are.
	float vibratoAmp = 0;
	double vibratoSin = 0;
	if (pi.vibratoSin >= 0) {
		const float* sine = hostValues + pi.vibratoSin + 2 * s;
		vibratoAmp = r[STREAM_VIBRATO_AMP].at(s);
		vibratoSin = __hiloint2double(__float_as_int(sine[1]), __float_as_int(sine[0]));
	}
	float transient = pi.freqTransient >= 0 ? hostValues[pi.freqTransient + s] : 0.0f;
	phases[i] = sampleFrequencyWithSin(r[STREAM_FREQUENCY].at(s), r[STREAM_FREQ_ENV].at(s),
	                                   r[STREAM_DETUNING].at(s), vibratoAmp, vibratoSin,
	                                   transient) / samplingRate;
}

// Samples s0 .. s1 - 1 (both whole batches) of every row, one block a row.
// The rows can be of several jobs, so that one launch does all of them: it
// takes about as long for hundreds of rows as for one. One thread adds up,
// in shared memory; the others meanwhile fetch the next batch.
__global__ void accumulatePhases(float* const* rows, const std::int64_t* strides,
                                 std::int64_t s0, std::int64_t s1)
{
	__shared__ alignas(16) float batches[2][kBatch]; // aligned as float4
	__shared__ bool large[2]; // the batch has a step over 1
	const int t = threadIdx.x, threads = blockDim.x;
	float* row = rows[blockIdx.x];
	if (s1 > strides[blockIdx.x]) s1 = strides[blockIdx.x];
	if (s0 >= s1) return;
	int now = 0;
	if (t == 0) large[0] = large[1] = false;
	__syncthreads();
	for (int i = t; i < kBatch; i += threads) {
		const float step = row[s0 + i];
		batches[0][i] = step;
		if (step > 1.0f) large[0] = true;
	}
	float carrier = t == 0 && s0 > 0 ? row[s0 - 1] : 0.0f;
	for (std::int64_t s = s0; s < s1; s += kBatch) {
		__syncthreads();
		if (t == 0) {
			float4* values = reinterpret_cast<float4*>(batches[now]);
			if (!large[now]) {
				for (int i = 0; i < kBatch / 4; i++) {
					float4 v = values[i];
					v.x = carrier = carrierStep(carrier, v.x);
					v.y = carrier = carrierStep(carrier, v.y);
					v.z = carrier = carrierStep(carrier, v.z);
					v.w = carrier = carrierStep(carrier, v.w);
					values[i] = v;
				}
			} else { // carrierStep is for steps up to 1
				for (int i = 0; i < kBatch; i++)
					batches[now][i] = carrier = pmod(carrier + batches[now][i]);
				large[now] = false;
			}
		} else if (s + kBatch < s1) {
			for (int i = t - 1; i < kBatch; i += threads - 1) {
				const float step = row[s + kBatch + i];
				batches[1 - now][i] = step;
				if (step > 1.0f) large[1 - now] = true;
			}
		}
		__syncthreads();
		for (int i = t; i < kBatch; i += threads) row[s + i] = batches[now][i];
		now = 1 - now;
	}
}

//----------------------------------------------------------------------------//
// Synthesis (Partial::render)

// One partial's sample and amplitude at sample s, from the parameter
// streams, its carrier phase and the host-computed phases, transients and draws.
__device__ void partialSample(const DeviceRef* refs, const PartialInfo* info, int p,
                              std::int64_t s, const float* hostValues, float carrierPhase,
                              float& amplitude, float& sample)
{
	const DeviceRef* r = refs + p * STREAM_COUNT;
	const PartialInfo& pi = info[p];
	auto host = [&](std::int64_t offset) { return offset >= 0 ? hostValues[offset + s] : 0.0f; };

	SampleInputs in;
	in.loudness = r[STREAM_LOUDNESS].at(s);
	in.waveShape = r[STREAM_WAVE_SHAPE].at(s);
	in.tremoloAmp = r[STREAM_TREMOLO_AMP].at(s);
	in.tremoloPhase = host(pi.tremoloPhase);
	in.tremolo = pi.tremoloPhase >= 0;
	in.ringModAmp = r[STREAM_RING_MOD_AMP].at(s);
	in.ringModPhase = host(pi.ringModPhase);
	in.ringMod = pi.ringModPhase >= 0;
	in.phaseOffset = r[STREAM_PHASE].at(s);
	in.phaseModDepth = r[STREAM_PHASE_MOD_AMP].at(s);
	in.phaseModPhase = host(pi.phaseModPhase);
	in.carrierPhase = carrierPhase;
	in.amptransient = host(pi.ampTransient);
	in.randomWave = pi.randomDraw >= 0;
	in.randomDraw = in.randomWave ? __float_as_int(hostValues[pi.randomDraw + s]) : 0;
	in.randMax = (double) RenderRandom::maxValue;
	sampleOutput(in, amplitude, sample);
}

// Partial::render for every partial, then Spatializer::spatialize_Track's
// scaling and Sound::render's mix: partials in order, onto the first one.
// One thread per sample, so no partial's samples are stored on the device.
// (Bug fix: two kernels used to keep 2 * partials * n values in between, the
// largest buffer of a job. The sums are the same operations in the same
// order. -- Tony Chai, 2026)
__global__ void synthesizeAndMix(const DeviceRef* refs, const PartialInfo* info, int partials,
                                 std::int64_t n, std::int64_t sampleCount,
                                 const float* hostValues, const float* phases,
                                 std::int64_t stride, float scale, bool trackAmplitude,
                                 float* wave, float* amp)
{
	std::int64_t s = (std::int64_t) blockIdx.x * blockDim.x + threadIdx.x;
	if (s >= sampleCount) return;
	if (s >= n) {
		wave[s] = 0;
		if (trackAmplitude) amp[s] = 0;
		return;
	}
	float amplitude, sample;
	partialSample(refs, info, 0, s, hostValues, phases[s], amplitude, sample);
	float w = sample * scale;
	float a = amplitude * scale;
	for (int p = 1; p < partials; p++) {
		partialSample(refs, info, p, s, hostValues, phases[p * stride + s], amplitude, sample);
		w += sample * scale;
		a += amplitude * scale;
	}
	wave[s] = w;
	if (trackAmplitude) amp[s] = a;
}

//----------------------------------------------------------------------------//
// Device memory: a small pool of arenas, each with its own stream, grown on
// demand and kept for later sounds.

// Set after a fatal CUDA error: every later sound renders on the CPU.
std::atomic<bool> g_failed{false};

// Errors after which this program's CUDA context stays broken, so every
// later CUDA call fails too.
bool isFatal(cudaError_t error)
{
	switch (error) {
	case cudaErrorIllegalAddress:
	case cudaErrorLaunchFailure:
	case cudaErrorLaunchTimeout:
	case cudaErrorHardwareStackError:
	case cudaErrorIllegalInstruction:
	case cudaErrorMisalignedAddress:
	case cudaErrorInvalidAddressSpace:
	case cudaErrorInvalidPc:
	case cudaErrorECCUncorrectable:
	case cudaErrorNoDevice:
	case cudaErrorDevicesUnavailable:
	case cudaErrorCudartUnloading:
		return true;
	default:
		return false;
	}
}

// Bug fix: an error only sent its own sound to the CPU. After a fatal one
// (a GPU reset or timeout) every later sound still built its whole GPU job
// and failed, so a piece took about twice as long as on the CPU; and an
// error such as a failed allocation stayed behind for cudaGetLastError, so
// the next sound on that thread fell back to the CPU too. Now the error is
// cleared, and after a fatal one the GPU is not used again. -- Tony Chai, 2026
bool check(cudaError_t error, const char* what)
{
	if (error == cudaSuccess) return true;
	std::fprintf(stderr, "gpu-fast: CUDA error in %s: %s (rendering this sound on the CPU)\n",
	             what, cudaGetErrorString(error));
	cudaGetLastError(); // clears a non-fatal error
	// An error not on the list is fatal if the device no longer works.
	bool fatal = isFatal(error) || cudaDeviceSynchronize() != cudaSuccess;
	if (fatal && !g_failed.exchange(true))
		std::fprintf(stderr, "gpu-fast: the GPU stopped working (%s); the rest of the piece "
		                     "renders on the CPU\n", cudaGetErrorString(error));
	return false;
}

template <typename T>
struct DeviceBuffer
{
	T* data = nullptr;
	size_t capacity = 0;
	// Grows to the next power of two: cudaMalloc/cudaFree synchronize the
	// whole device, stalling every other arena, so reallocate rarely.
	bool reserve(size_t count, const char* what)
	{
		if (count <= capacity) return true;
		size_t grown = 1024;
		while (grown < count) grown *= 2;
		if (data) cudaFree(data);
		data = nullptr;
		capacity = 0;
		if (!check(cudaMalloc(&data, grown * sizeof(T)), what)) return false;
		capacity = grown;
		return true;
	}
	size_t bytes() const { return capacity * sizeof(T); }
	void release()
	{
		if (data) cudaFree(data);
		data = nullptr;
		capacity = 0;
	}
};

struct Arena
{
	cudaStream_t stream = nullptr;
	DeviceBuffer<float> values;          // segment-built streams
	DeviceBuffer<float> hostValues;      // host-iterated streams, as uploaded
	DeviceBuffer<float> phases;          // carrier phases, one row a partial
	DeviceBuffer<float> output;          // wave + amp
	DeviceBuffer<StreamSegment> segments;
	DeviceBuffer<int> segmentStream;
	DeviceBuffer<DenseStream> dense;
	DeviceBuffer<DeviceRef> refs;
	DeviceBuffer<PartialInfo> info;
	DeviceBuffer<float*> phaseRows;      // of a whole batch
	DeviceBuffer<std::int64_t> phaseStrides;

	// What the buffers hold, and may grow to for the job that has the arena.
	size_t held() const
	{
		return values.bytes() + hostValues.bytes() + phases.bytes() + output.bytes() +
		       segments.bytes() + segmentStream.bytes() + dense.bytes() + refs.bytes() +
		       info.bytes() + phaseRows.bytes() + phaseStrides.bytes();
	}
	size_t reserved = 0;
	void release()
	{
		values.release(); hostValues.release(); phases.release(); output.release();
		segments.release(); segmentStream.release(); dense.release(); refs.release();
		info.release(); phaseRows.release(); phaseStrides.release();
	}
};

std::once_flag g_initOnce;
bool g_available = false;
std::mutex g_poolMutex;
std::condition_variable g_poolReady;
// Arenas live for the whole process, so the pool is never destroyed either:
// freeing device memory during static destruction is not safe.
std::vector<Arena*>& g_pool = *new std::vector<Arena*>();

std::string g_description;
long long g_jobBudget = 0;
long long g_usableBytes = 0;   // for all arenas together
long long g_reservedBytes = 0; // by the jobs under way; guarded by g_poolMutex

// Writes 1; launching it proves this build's kernels run on this GPU.
__global__ void smokeTest(int* out) { *out = 1; }

void initialize()
{
	// Missing driver, no GPU, or a driver older than this CUDA runtime.
	int count = 0;
	cudaError_t error = cudaGetDeviceCount(&count);
	if (error != cudaSuccess || count < 1) {
		g_description = error != cudaSuccess ? cudaGetErrorString(error) : "no CUDA GPU";
		return;
	}
	cudaDeviceProp props{};
	if (cudaGetDeviceProperties(&props, 0) != cudaSuccess) {
		g_description = "cannot read the CUDA GPU's properties";
		return;
	}
	// Threads waiting for their sound's GPU work sleep instead of spinning,
	// leaving the CPU to the other threads, which prepare the next sounds.
	// (Before any CUDA context exists; if it can't be set, CUDA's default is
	// kept.)
	if (cudaSetDeviceFlags(cudaDeviceScheduleBlockingSync) != cudaSuccess)
		cudaGetLastError();
	// A GPU older than the architectures this build has code for fails here.
	int* flag = nullptr;
	int result = 0;
	error = cudaMalloc(&flag, sizeof(int));
	if (error == cudaSuccess) {
		smokeTest<<<1, 1>>>(flag);
		error = cudaGetLastError();
		if (error == cudaSuccess)
			error = cudaMemcpy(&result, flag, sizeof(int), cudaMemcpyDeviceToHost);
		cudaFree(flag);
	}
	if (error != cudaSuccess || result != 1) {
		g_description = std::string(props.name) + ": " +
		                (error != cudaSuccess ? cudaGetErrorString(error) : "test kernel failed");
		cudaGetLastError(); // clear it
		return;
	}
	g_description = std::string(props.name) + " (compute " + std::to_string(props.major) +
	                "." + std::to_string(props.minor) + ")";
	int arenas = 16;
	if (const char* env = std::getenv("LASS_GPUFAST_STREAMS")) {
		int v = std::atoi(env);
		if (v >= 1 && v <= 16) arenas = v;
	}
	// See usableBytes() and jobBudgetBytes(), from the memory that is free
	// now. LASS_GPUFAST_MAX_MB sets one job's budget instead.
	size_t freeBytes = 0, totalBytes = 0;
	if (cudaMemGetInfo(&freeBytes, &totalBytes) != cudaSuccess) {
		cudaGetLastError();
		freeBytes = 0;
	}
	g_usableBytes = usableBytes((long long) freeBytes);
	g_jobBudget = jobBudgetBytes((long long) freeBytes, 4, 1024LL << 20);
	if (const char* env = std::getenv("LASS_GPUFAST_MAX_MB")) {
		long long mb = std::atoll(env);
		if (mb > 0) g_jobBudget = mb << 20;
	}
	for (int i = 0; i < arenas; i++) {
		Arena* arena = new Arena();
		if (!check(cudaStreamCreateWithFlags(&arena->stream, cudaStreamNonBlocking),
		           "cudaStreamCreate")) {
			delete arena;
			break;
		}
		g_pool.push_back(arena);
	}
	g_available = !g_pool.empty();
}

// Lends an arena to a job that needs `bytes`. It waits while the arenas of the
// jobs under way might not leave enough of the GPU's memory: so many small
// jobs, or a few large ones, are on the GPU at once. -- Tony Chai, 2026
class Lease
{
public:
	explicit Lease(long long bytes)
	{
		// A buffer grows to a power of two: up to twice the job.
		const long long need = 2 * bytes;
		std::unique_lock<std::mutex> lock(g_poolMutex);
		g_poolReady.wait(lock, [&] {
			return !g_pool.empty() &&
			       (g_reservedBytes == 0 || g_reservedBytes + need <= g_usableBytes);
		});
		// The largest one the job can need, so that buffers rarely grow.
		auto larger = [](const Arena* a, const Arena* b) { return a->held() < b->held(); };
		auto best = std::max_element(g_pool.begin(), g_pool.end(), larger);
		arena_ = *best;
		g_pool.erase(best);
		// What it holds beyond the job's need must fit too; and so must the
		// idle arenas' buffers, or they are freed.
		if (g_reservedBytes + (long long) arena_->held() > g_usableBytes) arena_->release();
		arena_->reserved = std::max<size_t>(arena_->held(), (size_t) need);
		g_reservedBytes += (long long) arena_->reserved;
		long long idle = 0;
		for (Arena* arena : g_pool) idle += (long long) arena->held();
		for (Arena* arena : g_pool) {
			if (g_reservedBytes + idle <= g_usableBytes) break;
			idle -= (long long) arena->held();
			arena->release();
		}
	}
	~Lease()
	{
		std::lock_guard<std::mutex> lock(g_poolMutex);
		g_reservedBytes -= (long long) arena_->reserved;
		g_pool.push_back(arena_);
		g_poolReady.notify_all();
	}
	Arena& arena() { return *arena_; }
private:
	Arena* arena_;
};

} // namespace

//----------------------------------------------------------------------------//
// Page-locked blocks, kept in a pool for later sounds and never freed while
// they are few (CUDA must not be called during static destruction). Each
// block starts with its size and whether it is page-locked.
namespace {

struct BlockHeader
{
	size_t bytes;
	bool pinned;
};
constexpr size_t kHeader = 64; // keeps the data 64-byte aligned
constexpr size_t kPoolKeep = 1024ULL << 20; // free bytes kept for reuse

std::mutex g_hostMutex;
std::vector<BlockHeader*>& g_hostPool = *new std::vector<BlockHeader*>();
size_t g_hostPoolBytes = 0;

void freeBlock(BlockHeader* header)
{
	if (header->pinned) cudaFreeHost(header);
	else std::free(header);
}

} // namespace

void* hostAllocate(size_t bytes)
{
	{
		std::lock_guard<std::mutex> lock(g_hostMutex);
		int best = -1;
		for (int i = 0; i < (int) g_hostPool.size(); i++)
			if (g_hostPool[i]->bytes >= bytes &&
			    (best < 0 || g_hostPool[i]->bytes < g_hostPool[best]->bytes))
				best = i;
		if (best >= 0) {
			BlockHeader* header = g_hostPool[best];
			g_hostPool.erase(g_hostPool.begin() + best);
			g_hostPoolBytes -= header->bytes;
			return reinterpret_cast<char*>(header) + kHeader;
		}
	}
	void* raw = nullptr;
	bool pinned = deviceAvailable() &&
	              cudaHostAlloc(&raw, bytes + kHeader, cudaHostAllocDefault) == cudaSuccess;
	if (!pinned) {
		cudaGetLastError();
		raw = std::malloc(bytes + kHeader);
		if (!raw) throw std::bad_alloc();
	}
	BlockHeader* header = static_cast<BlockHeader*>(raw);
	header->bytes = bytes;
	header->pinned = pinned;
	return static_cast<char*>(raw) + kHeader;
}

void hostRelease(void* block)
{
	if (!block) return;
	BlockHeader* header = reinterpret_cast<BlockHeader*>(static_cast<char*>(block) - kHeader);
	std::lock_guard<std::mutex> lock(g_hostMutex);
	g_hostPool.push_back(header);
	g_hostPoolBytes += header->bytes;
	// Too much kept: free the smallest blocks first.
	while (g_hostPoolBytes > kPoolKeep && !g_hostPool.empty()) {
		auto smallest = std::min_element(g_hostPool.begin(), g_hostPool.end(),
		    [](BlockHeader* a, BlockHeader* b) { return a->bytes < b->bytes; });
		g_hostPoolBytes -= (*smallest)->bytes;
		freeBlock(*smallest);
		g_hostPool.erase(smallest);
	}
}

//----------------------------------------------------------------------------//
bool deviceAvailable()
{
	std::call_once(g_initOnce, initialize);
	return g_available && !g_failed;
}

//----------------------------------------------------------------------------//
long long jobBudget()
{
	std::call_once(g_initOnce, initialize);
	return g_jobBudget;
}

//----------------------------------------------------------------------------//
std::string deviceDescription()
{
	std::call_once(g_initOnce, initialize);
	return g_description;
}

//----------------------------------------------------------------------------//
namespace {
// The length of one partial's row of phases: n in whole batches.
long long phaseStride(long long n) { return (n + kBatch - 1) / kBatch * kBatch; }
} // namespace

long long deviceBytes(const SoundJob& job)
{
	long long n = job.samplesToRender;
	return (long long) sizeof(float) *
	           ((long long) job.dense.size() * n + (long long) job.hostValues.size() +
	            job.partials * phaseStride(n) +
	            2LL * job.sampleCount) +
	       (long long) sizeof(StreamSegment) * job.segments.size() +
	       (long long) sizeof(int) * job.segmentStream.size() +
	       (long long) sizeof(DenseStream) * job.dense.size() +
	       (long long) sizeof(DeviceRef) * job.streams.size() +
	       (long long) sizeof(PartialInfo) * job.partialInfo.size();
}

//----------------------------------------------------------------------------//
namespace {

//----------------------------------------------------------------------------//
// Rendering in batches. A job's phases take one thread per partial, which
// keeps the GPU's other thousands idle, and Windows runs the work of
// different CPU threads one after the other. So the jobs that are ready at
// the same time are sent together, with one launch for all their phases.
// -- Tony Chai, 2026

// A job on its way through the GPU. What the queued copies read stays here
// until the batch is done.
class DeviceJob
{
public:
	DeviceJob(const SoundJob& job, Arena& arena, PinnedFloats& wave, PinnedFloats& amp)
	    : job_(job), a_(arena), wave_(wave), amp_(amp), n_(job.samplesToRender),
	      stride_(phaseStride(job.samplesToRender))
	{
	}

	// Host and device memory; on the job's own thread, before it is queued.
	bool prepare()
	{
		const int numDense = (int) job_.dense.size();
		// Segment-built streams get consecutive slots in `values`;
		// host-iterated ones are read straight from the uploaded hostValues.
		std::vector<int> slot(numDense, -1);
		for (int d = 0; d < numDense; d++) {
			if (job_.dense[d].hostOffset >= 0 || !job_.dense[d].used) continue;
			slot[d] = (int) built_.size();
			built_.push_back(job_.dense[d]);
		}
		// Segments of streams only the host uses are not evaluated here.
		for (size_t k = 0; k < job_.segments.size(); k++) {
			int d = slot[job_.segmentStream[k]];
			if (d < 0) continue;
			segments_.push_back(job_.segments[k]);
			segmentSlot_.push_back(d);
			// Most linear segments arrive as SEG_KEYS pieces (filled in
			// parallel); the serial kernel runs only for the few that could
			// not be split.
			if (job_.segments[k].kind == SEG_LINEAR) anyLinear_ = true;
		}
		// ... and the built streams' segment ranges are renumbered to match.
		int k = 0;
		for (DenseStream& stream : built_) {
			int count = stream.segmentEnd - stream.segmentBegin;
			stream.segmentBegin = k;
			stream.segmentEnd = k + count;
			k += count;
		}

		if (!a_.values.reserve(std::max<size_t>(1, built_.size() * n_), "values") ||
		    !a_.hostValues.reserve(std::max<size_t>(1, job_.hostValues.size()), "hostValues") ||
		    !a_.phases.reserve((size_t) (job_.partials * stride_), "phases") ||
		    !a_.output.reserve(2 * (size_t) job_.sampleCount, "output") ||
		    !a_.segments.reserve(std::max<size_t>(1, segments_.size()), "segments") ||
		    !a_.segmentStream.reserve(std::max<size_t>(1, segments_.size()), "segmentStream") ||
		    !a_.dense.reserve(std::max<size_t>(1, built_.size()), "dense") ||
		    !a_.refs.reserve(job_.streams.size(), "refs") ||
		    !a_.info.reserve(job_.partials, "info"))
			return false;

		// Parameter references, pointing into this arena's buffers.
		refs_.resize(job_.streams.size());
		for (size_t i = 0; i < job_.streams.size(); i++) {
			const StreamRef& ref = job_.streams[i];
			refs_[i].constant = ref.constant;
			refs_[i].dense = nullptr;
			if (ref.dense >= 0) {
				const DenseStream& stream = job_.dense[ref.dense];
				if (stream.hostOffset >= 0)
					refs_[i].dense = a_.hostValues.data + stream.hostOffset;
				else if (slot[ref.dense] >= 0) // else read by the host only
					refs_[i].dense = a_.values.data + (std::int64_t) slot[ref.dense] * n_;
			}
		}
		wave_.resize(job_.sampleCount);
		if (job_.trackAmplitude) amp_.resize(job_.sampleCount);
		return true;
	}

	// The stages, each queued on the batch's stream.
	bool upload(cudaStream_t st)
	{
		return copyIn(a_.refs.data, refs_.data(), refs_.size(), st, "upload refs") &&
		       copyIn(a_.info.data, job_.partialInfo.data(), job_.partialInfo.size(), st,
		              "upload info") &&
		       copyIn(a_.hostValues.data, job_.hostValues.data(), job_.hostValues.size(), st,
		              "upload values") &&
		       copyIn(a_.dense.data, built_.data(), built_.size(), st, "upload streams") &&
		       copyIn(a_.segments.data, segments_.data(), segments_.size(), st,
		              "upload segments") &&
		       copyIn(a_.segmentStream.data, segmentSlot_.data(), segmentSlot_.size(), st,
		              "upload segments");
	}
	void evaluateStreams(cudaStream_t st)
	{
		const int numBuilt = (int) built_.size();
		if (numBuilt == 0) return;
		evalFillSegments<<<blocks(numBuilt * n_), kThreads, 0, st>>>(
		    a_.dense.data, numBuilt, a_.segments.data, a_.hostValues.data, a_.values.data, n_);
		if (anyLinear_)
			evalLinearSegments<<<blocks((std::int64_t) segments_.size()), kThreads, 0, st>>>(
			    a_.segments.data, a_.segmentStream.data, (int) segments_.size(), a_.values.data, n_);
		holdTails<<<blocks(numBuilt * n_), kThreads, 0, st>>>(a_.dense.data, numBuilt,
		                                                      a_.values.data, n_);
	}
	void makePhaseSteps(cudaStream_t st)
	{
		phaseSteps<<<blocks(job_.partials * stride_), kThreads, 0, st>>>(
		    a_.refs.data, a_.info.data, job_.partials, n_, stride_, a_.hostValues.data,
		    job_.samplingRate, a_.phases.data);
	}
	void addPhaseRows(std::vector<float*>& rows, std::vector<std::int64_t>& strides) const
	{
		for (int p = 0; p < job_.partials; p++) {
			rows.push_back(a_.phases.data + p * stride_);
			strides.push_back(stride_);
		}
	}
	void synthesize(cudaStream_t st)
	{
		synthesizeAndMix<<<blocks(job_.sampleCount), kThreads, 0, st>>>(
		    a_.refs.data, a_.info.data, job_.partials, n_, job_.sampleCount, a_.hostValues.data,
		    a_.phases.data, stride_, job_.channelScale, job_.trackAmplitude, a_.output.data,
		    a_.output.data + job_.sampleCount);
	}
	bool download(cudaStream_t st)
	{
		return check(cudaMemcpyAsync(wave_.data(), a_.output.data,
		                             job_.sampleCount * sizeof(float),
		                             cudaMemcpyDeviceToHost, st), "download") &&
		       (!job_.trackAmplitude ||
		        check(cudaMemcpyAsync(amp_.data(), a_.output.data + job_.sampleCount,
		                              job_.sampleCount * sizeof(float),
		                              cudaMemcpyDeviceToHost, st), "download"));
	}
	Arena& arena() const { return a_; }

	enum State { WAITING, RUNNING, DONE };
	State state = WAITING; // guarded by g_batchMutex
	bool rendered = false;

private:
	template <typename T>
	static bool copyIn(T* to, const T* from, size_t count, cudaStream_t st, const char* what)
	{
		return count == 0 || check(cudaMemcpyAsync(to, from, count * sizeof(T),
		                                           cudaMemcpyHostToDevice, st), what);
	}

	const SoundJob& job_;
	Arena& a_;
	PinnedFloats& wave_;
	PinnedFloats& amp_;
	const std::int64_t n_, stride_;
	std::vector<DenseStream> built_;
	std::vector<StreamSegment> segments_;
	std::vector<int> segmentSlot_;
	std::vector<DeviceRef> refs_;
	bool anyLinear_ = false;
};

// Renders the jobs of `batch` together, on the first one's stream.
bool runBatch(const std::vector<DeviceJob*>& batch)
{
	Arena& a = batch.front()->arena();
	cudaStream_t st = a.stream;

	// LASS_GPUFAST_PROFILE=1: time each stage on the device (stderr).
	static const bool profile = [] {
		const char* env = std::getenv("LASS_GPUFAST_PROFILE");
		return env && env[0] == '1';
	}();
	constexpr int kMaxMarks = 8;
	cudaEvent_t marks[kMaxMarks];
	int numMarks = 0;
	auto mark = [&] {
		if (!profile || numMarks >= kMaxMarks) return;
		cudaEventCreate(&marks[numMarks]);
		cudaEventRecord(marks[numMarks++], st);
	};
	std::vector<float*> rows;
	std::vector<std::int64_t> strides;
	// However this returns, nothing queued on the stream may still use the
	// jobs' host memory or the arenas' buffers, and the profiling events are
	// destroyed.
	struct Cleanup
	{
		cudaStream_t stream;
		cudaEvent_t* marks;
		int& numMarks;
		~Cleanup()
		{
			cudaStreamSynchronize(stream);
			for (int i = 0; i < numMarks; i++) cudaEventDestroy(marks[i]);
			cudaGetLastError();
		}
	} cleanup{st, marks, numMarks};

	for (DeviceJob* job : batch) job->addPhaseRows(rows, strides);
	const std::int64_t longest = *std::max_element(strides.begin(), strides.end());
	if (!a.phaseRows.reserve(rows.size(), "phase rows") ||
	    !a.phaseStrides.reserve(rows.size(), "phase rows"))
		return false;

	mark();
	for (DeviceJob* job : batch)
		if (!job->upload(st)) return false;
	if (!check(cudaMemcpyAsync(a.phaseRows.data, rows.data(), rows.size() * sizeof(float*),
	                           cudaMemcpyHostToDevice, st), "upload phase rows") ||
	    !check(cudaMemcpyAsync(a.phaseStrides.data, strides.data(),
	                           strides.size() * sizeof(std::int64_t),
	                           cudaMemcpyHostToDevice, st), "upload phase rows"))
		return false;
	mark(); // uploads
	for (DeviceJob* job : batch) job->evaluateStreams(st);
	mark(); // streams
	for (DeviceJob* job : batch) job->makePhaseSteps(st);
	mark(); // phase steps
	for (std::int64_t s0 = 0; s0 < longest; s0 += kSerialSamples)
		accumulatePhases<<<(unsigned) rows.size(), kThreads, 0, st>>>(
		    a.phaseRows.data, a.phaseStrides.data, s0, s0 + kSerialSamples);
	mark(); // phases
	for (DeviceJob* job : batch) job->synthesize(st);
	mark(); // synthesis and mix
	if (!check(cudaGetLastError(), "kernel launch")) return false;
	for (DeviceJob* job : batch)
		if (!job->download(st)) return false;
	mark(); // downloads
	if (!check(cudaStreamSynchronize(st), "synchronize")) return false;
	if (profile && numMarks >= 2) {
		std::string line = "gpu-fast profile: jobs=" + std::to_string(batch.size()) + " rows=" +
		                   std::to_string(rows.size()) + " longest=" + std::to_string(longest) + " |";
		for (int i = 0; i + 1 < numMarks; i++) {
			float ms = 0;
			cudaEventElapsedTime(&ms, marks[i], marks[i + 1]);
			char text[32];
			std::snprintf(text, sizeof text, " %.3f", ms);
			line += text;
		}
		std::fprintf(stderr, "%s ms (between marks)\n", line.c_str());
	}
	return true;
}

std::mutex g_batchMutex;
std::condition_variable g_batchDone;
std::vector<DeviceJob*>& g_waiting = *new std::vector<DeviceJob*>();
int g_batchesRunning = 0;

// Queues the job and returns when it is done. A waiting thread whose job is
// still queued sends off every queued job as a batch, unless enough batches
// are under way already: then more jobs gather for the next one.
void renderInBatch(DeviceJob& mine)
{
	static const int maxBatches = [] {
		const char* env = std::getenv("LASS_GPUFAST_BATCHES");
		return env ? std::max(1, std::atoi(env)) : 1;
	}();
	std::unique_lock<std::mutex> lock(g_batchMutex);
	g_waiting.push_back(&mine);
	while (mine.state != DeviceJob::DONE) {
		if (mine.state == DeviceJob::RUNNING || g_batchesRunning >= maxBatches) {
			g_batchDone.wait(lock);
			continue;
		}
		std::vector<DeviceJob*> batch;
		batch.swap(g_waiting);
		for (DeviceJob* job : batch) job->state = DeviceJob::RUNNING;
		g_batchesRunning++;
		lock.unlock();
		const bool rendered = runBatch(batch);
		lock.lock();
		g_batchesRunning--;
		for (DeviceJob* job : batch) {
			job->rendered = rendered;
			job->state = DeviceJob::DONE;
		}
		g_batchDone.notify_all();
	}
}

} // namespace

//----------------------------------------------------------------------------//
bool renderJob(const SoundJob& job, PinnedFloats& wave, PinnedFloats& amp)
{
	if (!deviceAvailable()) return false;

	// For CMOD.RenderParity, which checks that the sound stays the same:
	// LASS_GPUFAST_TEST_FAIL_AFTER=N makes every job after the first N fail
	// with the error of a GPU that stopped working (nothing breaks), and
	// LASS_GPUFAST_TEST_OOM_ONCE=1 makes the first job really fail to
	// allocate (it asks for far more memory than any GPU has).
	static const long long failAfter = [] {
		const char* env = std::getenv("LASS_GPUFAST_TEST_FAIL_AFTER");
		return env ? std::atoll(env) : -1LL;
	}();
	static std::atomic<long long> jobsStarted{0};
	if (failAfter >= 0 && jobsStarted++ >= failAfter)
		return check(cudaErrorLaunchFailure, "LASS_GPUFAST_TEST_FAIL_AFTER");
	static std::atomic<bool> oomPending{[] {
		const char* env = std::getenv("LASS_GPUFAST_TEST_OOM_ONCE");
		return env && env[0] == '1';
	}()};
	if (oomPending.exchange(false)) {
		void* huge = nullptr;
		if (!check(cudaMalloc(&huge, (size_t) 1 << 60), "LASS_GPUFAST_TEST_OOM_ONCE"))
			return false;
		cudaFree(huge);
	}

	Lease lease(deviceBytes(job));
	DeviceJob mine(job, lease.arena(), wave, amp);
	if (!mine.prepare()) return false;
	renderInBatch(mine);
	return mine.rendered;
}

} // namespace lass_gpu
