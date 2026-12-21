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
//	GpuSynth.h
//
//	The CUDA half of the gpu-fast renderer: plain data in, mixed partials
//	out. GpuFastSound.cpp builds the job from LASS objects; GpuSynth.cu runs
//	it. Kept free of LASS headers so nvcc only sees this and StreamModel.h.
//
//----------------------------------------------------------------------------//

#ifndef __LASS_GPU_SYNTH_H
#define __LASS_GPU_SYNTH_H

#include "StreamModel.h"

#include <algorithm>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace lass_gpu {

/// The per-partial parameter streams, in the order the job lists them.
enum StreamId : int
{
	STREAM_LOUDNESS = 0, // LOUDNESS_SCALAR
	STREAM_WAVE_SHAPE,
	STREAM_TREMOLO_AMP,
	STREAM_TREMOLO_RATE,
	STREAM_RING_MOD_AMP,
	STREAM_RING_MOD_RATE,
	STREAM_VIBRATO_AMP,
	STREAM_VIBRATO_RATE,
	STREAM_FREQUENCY,    // clone of FREQUENCY
	STREAM_FREQ_ENV,     // clone of FREQ_ENV
	STREAM_DETUNING,     // clone of DETUNING_ENV
	STREAM_PHASE,
	STREAM_PHASE_MOD_AMP,
	STREAM_PHASE_MOD_RATE,
	STREAM_AMPTRANS_WIDTH,   // AMPTRANS_WIDTH
	STREAM_AMPTRANS_AMP,     // clone of AMPTRANS_AMP_ENV
	STREAM_AMPTRANS_RATE,    // clone of AMPTRANS_RATE_ENV
	STREAM_FREQTRANS_WIDTH,  // FREQTRANS_WIDTH
	STREAM_FREQTRANS_AMP,    // clone of FREQTRANS_AMP_ENV
	STREAM_FREQTRANS_RATE,   // clone of FREQTRANS_RATE_ENV
	STREAM_COUNT
};

/// One partial parameter: a constant, or one of the job's dense streams.
struct StreamRef
{
	int dense;      // index into SoundJob::dense, or -1 for a constant
	float constant;
};

/// Per-partial values the host computed for every sample (Partial::render's
/// recurrences that need the C library's sin or the random streams): offsets
/// into SoundJob::hostValues, or -1 when the value is always 0 (a phase whose
/// amplitude is constant 0, a transient that never changes the sound). The
/// carrier phases are made on the device, from these and the streams.
struct PartialInfo
{
	std::int64_t tremoloPhase, ringModPhase, phaseModPhase; // before each sample's step
	std::int64_t vibratoSin;    // sin(2 pi vibrato phase): doubles, two values each
	std::int64_t ampTransient, freqTransient;
	std::int64_t randomDraw; // random wave draws, as int bit patterns; -1: sine wave
};

/// Page-locked host memory, which the GPU copies from several times faster
/// than from ordinary memory (copies from ordinary memory go through the
/// driver's buffers in pieces). Blocks are kept for later sounds, since
/// locking memory is slow. Ordinary memory if no page-locked memory is left.
void* hostAllocate(size_t bytes);
void hostRelease(void* block);

template <typename T>
struct PinnedAllocator
{
	using value_type = T;
	PinnedAllocator() = default;
	template <typename U>
	PinnedAllocator(const PinnedAllocator<U>&) {}
	T* allocate(size_t count) { return static_cast<T*>(hostAllocate(count * sizeof(T))); }
	void deallocate(T* block, size_t) { hostRelease(block); }
	// resize() leaves new values unset instead of writing zeros that are
	// overwritten right after.
	template <typename U>
	void construct(U* value) { ::new (static_cast<void*>(value)) U; }
	template <typename U, typename... Args>
	void construct(U* value, Args&&... args)
	{
		::new (static_cast<void*>(value)) U(std::forward<Args>(args)...);
	}
	template <typename U>
	bool operator==(const PinnedAllocator<U>&) const { return true; }
	template <typename U>
	bool operator!=(const PinnedAllocator<U>&) const { return false; }
};

/// Host memory the GPU copies to and from directly.
using PinnedFloats = std::vector<float, PinnedAllocator<float>>;

/// A stream materialized on the device: from segments, or copied as is.
struct DenseStream
{
	int segmentBegin, segmentEnd; // into SoundJob::segments (if hostOffset < 0)
	std::int64_t total; // samples the segments emit (then hold)
	std::int64_t hostOffset; // into SoundJob::hostValues, or -1
	int used = 1;                 // read on the device (else host-only)
};

/// Everything needed to render one Sound's partials and mix them.
struct SoundJob
{
	int partials = 0;
	std::int64_t samplesToRender = 0; // per partial (Partial::render's numSamplesToRender)
	std::int64_t sampleCount = 0; // track length (includes the reverb tail)
	unsigned samplingRate = 0;
	float channelScale = 1;    // Spatializer::spatialize_Track's factor
	bool trackAmplitude = false;

	std::vector<StreamRef> streams;        // partials * STREAM_COUNT
	std::vector<PartialInfo> partialInfo;  // partials
	std::vector<DenseStream> dense;
	std::vector<StreamSegment> segments;   // with `dense` set in segmentStream
	std::vector<int> segmentStream;        // dense stream of each segment
	// Uploaded whole: so it lives in page-locked memory.
	PinnedFloats hostValues;
};

/// True once a CUDA GPU has been found and has run a test kernel, until a
/// fatal CUDA error (after which every sound renders on the CPU).
bool deviceAvailable();

/// Bytes one job may use on the device: LASS_GPUFAST_MAX_MB if set, else
/// jobBudgetBytes() for the GPU's free memory when it was first used.
long long jobBudget();

/// How much of the GPU's free memory rendering may use in all: it leaves a
/// reserve for the display and other programs (a tenth, at least 256 MB).
inline long long usableBytes(long long freeBytes)
{
	return std::max(0LL, freeBytes - std::max(freeBytes / 10, 256LL << 20));
}

/// The default budget for one job: small enough that `jobs` of that size are
/// on the GPU at once (smaller ones: more), and never over `capBytes`. A
/// job's buffers are each rounded up to a power of two, so they can take
/// twice the job.
/// Bug fix: every job could use 1 GB whatever the GPU had, so on a GPU with
/// 4 to 8 GB the buffers could fill it, and sounds then failed there and
/// rendered on the CPU. -- Tony Chai, 2026
inline long long jobBudgetBytes(long long freeBytes, int jobs, long long capBytes)
{
	return std::min(usableBytes(freeBytes) / (2LL * std::max(jobs, 1)), capBytes);
}

/// The GPU's name, or why none is usable.
std::string deviceDescription();

/// Bytes of device memory the job needs.
long long deviceBytes(const SoundJob& job);

/// Renders the job: wave (and amp, if trackAmplitude) get sampleCount
/// values each, the sum over partials of each partial's channel signal,
/// exactly as Sound::render mixes them. Returns false on any CUDA error.
/// Thread-safe; up to LASS_GPUFAST_STREAMS (default 16) jobs are on the
/// GPU at once, and those that are ready together are sent as one batch.
bool renderJob(const SoundJob& job, PinnedFloats& wave, PinnedFloats& amp);

} // namespace lass_gpu

#endif //__LASS_GPU_SYNTH_H
