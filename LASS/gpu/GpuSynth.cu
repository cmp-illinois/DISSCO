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

#include <cuda_runtime.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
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

// Fill and exponential segments: one thread per sample of each segment-built stream (these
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
// Synthesis (Partial::render)

// Each partial's sample and amplitude, from the parameter streams and the
// host-computed phases, transients and draws.
__global__ void synthesize(const DeviceRef* refs, const PartialInfo* info, int partials,
                           std::int64_t n, const float* hostValues, float* samples, float* amps)
{
	std::int64_t i = (std::int64_t) blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= (std::int64_t) partials * n) return;
	int p = (int) (i / n);
	std::int64_t s = i - (std::int64_t) p * n;
	const DeviceRef* r = refs + p * STREAM_COUNT;
	const PartialInfo& pi = info[p];
	auto host = [&](std::int64_t offset) { return offset >= 0 ? hostValues[offset + s] : 0.0f; };

	SampleInputs in;
	in.loudness = r[STREAM_LOUDNESS].at(s);
	in.waveShape = r[STREAM_WAVE_SHAPE].at(s);
	in.tremoloAmp = r[STREAM_TREMOLO_AMP].at(s);
	in.tremoloPhase = host(pi.tremoloPhase);
	in.ringModAmp = r[STREAM_RING_MOD_AMP].at(s);
	in.ringModPhase = host(pi.ringModPhase);
	in.phaseOffset = r[STREAM_PHASE].at(s);
	in.phaseModDepth = r[STREAM_PHASE_MOD_AMP].at(s);
	in.phaseModPhase = host(pi.phaseModPhase);
	in.carrierPhase = host(pi.carrierPhase);
	in.amptransient = host(pi.ampTransient);
	in.randomWave = pi.randomDraw >= 0;
	in.randomDraw = in.randomWave ? __float_as_int(hostValues[pi.randomDraw + s]) : 0;
	in.randMax = (double) RAND_MAX;

	float amplitude, sample;
	sampleOutput(in, amplitude, sample);
	samples[i] = sample;
	amps[i] = amplitude;
}

// Spatializer::spatialize_Track scales each partial; Sound::render then
// composites the partials in order onto the first one.
__global__ void mixPartials(const float* samplesIn, const float* ampsIn, int partials, std::int64_t n,
                            std::int64_t sampleCount, float scale, bool trackAmplitude,
                            float* wave, float* amp)
{
	std::int64_t s = (std::int64_t) blockIdx.x * blockDim.x + threadIdx.x;
	if (s >= sampleCount) return;
	if (s >= n) {
		wave[s] = 0;
		if (trackAmplitude) amp[s] = 0;
		return;
	}
	float w = samplesIn[s] * scale;
	for (int p = 1; p < partials; p++)
		w += samplesIn[(std::int64_t) p * n + s] * scale;
	wave[s] = w;
	if (trackAmplitude) {
		float a = ampsIn[s] * scale;
		for (int p = 1; p < partials; p++)
			a += ampsIn[(std::int64_t) p * n + s] * scale;
		amp[s] = a;
	}
}

//----------------------------------------------------------------------------//
// Device memory: a small pool of arenas, each with its own stream, grown on
// demand and kept for later sounds.

bool check(cudaError_t error, const char* what)
{
	if (error == cudaSuccess) return true;
	std::fprintf(stderr, "gpu-fast: CUDA error in %s: %s (rendering this sound on the CPU)\n",
	             what, cudaGetErrorString(error));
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
};

struct Arena
{
	cudaStream_t stream = nullptr;
	DeviceBuffer<float> values;          // segment-built streams
	DeviceBuffer<float> hostValues;      // host-iterated streams, as uploaded
	DeviceBuffer<float> perPartial;      // samples + amplitudes, 2 * partials * n
	DeviceBuffer<float> output;          // wave + amp
	DeviceBuffer<StreamSegment> segments;
	DeviceBuffer<int> segmentStream;
	DeviceBuffer<DenseStream> dense;
	DeviceBuffer<DeviceRef> refs;
	DeviceBuffer<PartialInfo> info;
};

std::once_flag g_initOnce;
bool g_available = false;
std::mutex g_poolMutex;
std::condition_variable g_poolReady;
// Arenas live for the whole process, so the pool is never destroyed either:
// freeing device memory during static destruction is not safe.
std::vector<Arena*>& g_pool = *new std::vector<Arena*>();

std::string g_description;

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
	int arenas = 4;
	if (const char* env = std::getenv("LASS_GPUFAST_STREAMS")) {
		int v = std::atoi(env);
		if (v >= 1 && v <= 16) arenas = v;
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

class Lease
{
public:
	Lease()
	{
		std::unique_lock<std::mutex> lock(g_poolMutex);
		g_poolReady.wait(lock, [] { return !g_pool.empty(); });
		arena_ = g_pool.back();
		g_pool.pop_back();
	}
	~Lease()
	{
		std::lock_guard<std::mutex> lock(g_poolMutex);
		g_pool.push_back(arena_);
		g_poolReady.notify_one();
	}
	Arena& arena() { return *arena_; }
private:
	Arena* arena_;
};

} // namespace

//----------------------------------------------------------------------------//
bool deviceAvailable()
{
	std::call_once(g_initOnce, initialize);
	return g_available;
}

//----------------------------------------------------------------------------//
std::string deviceDescription()
{
	std::call_once(g_initOnce, initialize);
	return g_description;
}

//----------------------------------------------------------------------------//
long long deviceBytes(const SoundJob& job)
{
	long long n = job.samplesToRender;
	return (long long) sizeof(float) *
	           ((long long) job.dense.size() * n + (long long) job.hostValues.size() +
	            2LL * job.partials * n + 2LL * job.sampleCount) +
	       (long long) sizeof(StreamSegment) * job.segments.size() +
	       (long long) sizeof(int) * job.segmentStream.size() +
	       (long long) sizeof(DenseStream) * job.dense.size() +
	       (long long) sizeof(DeviceRef) * job.streams.size() +
	       (long long) sizeof(PartialInfo) * job.partialInfo.size();
}

//----------------------------------------------------------------------------//
bool renderJob(const SoundJob& job, std::vector<float>& wave, std::vector<float>& amp)
{
	if (!deviceAvailable()) return false;

	const std::int64_t n = job.samplesToRender;
	const int partials = job.partials;
	const int numDense = (int) job.dense.size();
	const int numSegments = (int) job.segments.size();

	Lease lease;
	Arena& a = lease.arena();
	cudaStream_t st = a.stream;

	// LASS_GPUFAST_PROFILE=1: time each stage on the device (stderr).
	static const bool profile = [] {
		const char* env = std::getenv("LASS_GPUFAST_PROFILE");
		return env && env[0] == '1';
	}();
	cudaEvent_t marks[8];
	int numMarks = 0;
	auto mark = [&] {
		if (!profile || numMarks >= 8) return;
		cudaEventCreate(&marks[numMarks]);
		cudaEventRecord(marks[numMarks++], st);
	};
	mark();

	// Segment-built streams get consecutive slots in `values`; host-iterated
	// ones are read straight from the uploaded hostValues.
	std::vector<int> slot(numDense, -1);
	std::vector<DenseStream> built;
	for (int d = 0; d < numDense; d++) {
		if (job.dense[d].hostOffset >= 0 || !job.dense[d].used) continue;
		slot[d] = (int) built.size();
		built.push_back(job.dense[d]);
	}
	// Segments of streams only the host uses are not evaluated here.
	std::vector<StreamSegment> segments;
	std::vector<int> segmentSlot;
	for (int k = 0; k < numSegments; k++) {
		int d = slot[job.segmentStream[k]];
		if (d < 0) continue;
		segments.push_back(job.segments[k]);
		segmentSlot.push_back(d);
	}
	// ... and the built streams' segment ranges are renumbered to match.
	{
		int k = 0;
		for (DenseStream& stream : built) {
			int count = stream.segmentEnd - stream.segmentBegin;
			stream.segmentBegin = k;
			stream.segmentEnd = k + count;
			k += count;
		}
	}
	const int numUsedSegments = (int) segments.size();
	const int numBuilt = (int) built.size();

	if (!a.values.reserve(std::max<size_t>(1, (size_t) numBuilt * n), "values") ||
	    !a.hostValues.reserve(std::max<size_t>(1, job.hostValues.size()), "hostValues") ||
	    !a.perPartial.reserve(2 * (size_t) partials * n, "perPartial") ||
	    !a.output.reserve(2 * (size_t) job.sampleCount, "output") ||
	    !a.segments.reserve(std::max(1, numSegments), "segments") ||
	    !a.segmentStream.reserve(std::max(1, numSegments), "segmentStream") ||
	    !a.dense.reserve(std::max(1, numBuilt), "dense") ||
	    !a.refs.reserve(job.streams.size(), "refs") ||
	    !a.info.reserve(partials, "info"))
		return false;

	// Parameter references, pointing into this arena's buffers.
	std::vector<DeviceRef> refs(job.streams.size());
	for (size_t i = 0; i < job.streams.size(); i++) {
		const StreamRef& ref = job.streams[i];
		refs[i].constant = ref.constant;
		refs[i].dense = nullptr;
		if (ref.dense >= 0) {
			const DenseStream& stream = job.dense[ref.dense];
			refs[i].dense = stream.hostOffset >= 0
			                    ? a.hostValues.data + stream.hostOffset
			                    : a.values.data + (std::int64_t) slot[ref.dense] * n;
		}
	}

	if (!check(cudaMemcpyAsync(a.refs.data, refs.data(), refs.size() * sizeof(DeviceRef),
	                           cudaMemcpyHostToDevice, st), "upload refs") ||
	    !check(cudaMemcpyAsync(a.info.data, job.partialInfo.data(),
	                           partials * sizeof(PartialInfo), cudaMemcpyHostToDevice, st),
	           "upload info"))
		return false;
	if (!job.hostValues.empty() &&
	    !check(cudaMemcpyAsync(a.hostValues.data, job.hostValues.data(),
	                           job.hostValues.size() * sizeof(float),
	                           cudaMemcpyHostToDevice, st), "upload values"))
		return false;
	if (numBuilt > 0) {
		if (!check(cudaMemcpyAsync(a.dense.data, built.data(), numBuilt * sizeof(DenseStream),
		                           cudaMemcpyHostToDevice, st), "upload streams") ||
		    !check(cudaMemcpyAsync(a.segments.data, segments.data(),
		                           numUsedSegments * sizeof(StreamSegment),
		                           cudaMemcpyHostToDevice, st), "upload segments") ||
		    !check(cudaMemcpyAsync(a.segmentStream.data, segmentSlot.data(),
		                           numUsedSegments * sizeof(int),
		                           cudaMemcpyHostToDevice, st), "upload segments"))
			return false;
		evalFillSegments<<<blocks((std::int64_t) numBuilt * n), kThreads, 0, st>>>(
		    a.dense.data, numBuilt, a.segments.data, a.hostValues.data, a.values.data, n);
		evalLinearSegments<<<blocks(numUsedSegments), kThreads, 0, st>>>(
		    a.segments.data, a.segmentStream.data, numUsedSegments, a.values.data, n);
		holdTails<<<blocks((std::int64_t) numBuilt * n), kThreads, 0, st>>>(
		    a.dense.data, numBuilt, a.values.data, n);
	}

	mark(); // 1: streams
	float* samples = a.perPartial.data;
	float* amps = a.perPartial.data + (std::int64_t) partials * n;
	synthesize<<<blocks((std::int64_t) partials * n), kThreads, 0, st>>>(
	    a.refs.data, a.info.data, partials, n, a.hostValues.data, samples, amps);
	mark(); // 2: synthesis
	float* dWave = a.output.data;
	float* dAmp = a.output.data + job.sampleCount;
	mixPartials<<<blocks(job.sampleCount), kThreads, 0, st>>>(
	    samples, amps, partials, n, job.sampleCount, job.channelScale,
	    job.trackAmplitude, dWave, dAmp);
	if (!check(cudaGetLastError(), "kernel launch")) return false;

	wave.resize(job.sampleCount);
	if (!check(cudaMemcpyAsync(wave.data(), dWave, job.sampleCount * sizeof(float),
	                           cudaMemcpyDeviceToHost, st), "download"))
		return false;
	if (job.trackAmplitude) {
		amp.resize(job.sampleCount);
		if (!check(cudaMemcpyAsync(amp.data(), dAmp, job.sampleCount * sizeof(float),
		                           cudaMemcpyDeviceToHost, st), "download"))
			return false;
	}
	mark(); // 3: mix + download
	bool ok = check(cudaStreamSynchronize(st), "synchronize");
	if (profile && numMarks == 4) {
		const char* names[3] = {"upload+streams", "synth", "mix+copy"};
		std::fprintf(stderr, "gpu-fast profile: P=%d n=%lld dense=%d segs=%d |", partials,
		             (long long) n, numDense, numSegments);
		for (int i = 0; i < 3; i++) {
			float ms = 0;
			cudaEventElapsedTime(&ms, marks[i], marks[i + 1]);
			std::fprintf(stderr, " %s %.2f", names[i], ms);
		}
		std::fprintf(stderr, " ms\n");
	}
	for (int i = 0; i < numMarks; i++) cudaEventDestroy(marks[i]);
	return ok;
}

} // namespace lass_gpu
