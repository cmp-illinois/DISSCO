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

#include <string>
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
/// serial recurrences, which are slow on one GPU thread): offsets into
/// SoundJob::hostValues, or -1 when the value is always 0 (a phase whose
/// amplitude is constant 0, a transient that never changes the sound).
struct PartialInfo
{
	long tremoloPhase, ringModPhase, phaseModPhase; // before each sample's step
	long carrierPhase;                              // after each sample's step
	long ampTransient;
	long randomDraw;  // random wave draws, as int bit patterns; -1: sine wave
};

/// A stream materialized on the device: from segments, or copied as is.
struct DenseStream
{
	int segmentBegin, segmentEnd; // into SoundJob::segments (if hostOffset < 0)
	long total;                   // samples the segments emit (then hold)
	long hostOffset;              // into SoundJob::hostValues, or -1
	int used = 1;                 // read on the device (else host-only)
};

/// Everything needed to render one Sound's partials and mix them.
struct SoundJob
{
	int partials = 0;
	long samplesToRender = 0;  // per partial (Partial::render's numSamplesToRender)
	long sampleCount = 0;      // track length (includes the reverb tail)
	unsigned samplingRate = 0;
	float channelScale = 1;    // Spatializer::spatialize_Track's factor
	bool trackAmplitude = false;

	std::vector<StreamRef> streams;        // partials * STREAM_COUNT
	std::vector<PartialInfo> partialInfo;  // partials
	std::vector<DenseStream> dense;
	std::vector<StreamSegment> segments;   // with `dense` set in segmentStream
	std::vector<int> segmentStream;        // dense stream of each segment
	std::vector<float> hostValues;
};

/// True once a CUDA GPU has been found and has run a test kernel.
bool deviceAvailable();

/// The GPU's name, or why none is usable.
std::string deviceDescription();

/// Bytes of device memory the job needs.
long long deviceBytes(const SoundJob& job);

/// Renders the job: wave (and amp, if trackAmplitude) get sampleCount
/// values each, the sum over partials of each partial's channel signal,
/// exactly as Sound::render mixes them. Returns false on any CUDA error.
/// Thread-safe; up to LASS_GPUFAST_STREAMS (default 4) jobs run at once.
bool renderJob(const SoundJob& job, std::vector<float>& wave,
               std::vector<float>& amp);

} // namespace lass_gpu

#endif //__LASS_GPU_SYNTH_H
