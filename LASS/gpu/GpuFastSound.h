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
//	GpuFastSound.h
//
//	Optional CUDA rendering of a Sound's partials. Built with
//	-DDISSCO_ENABLE_CUDA=ON, LASS uses it whenever a working CUDA GPU is
//	present (checked once with a test kernel) and renders on the CPU
//	otherwise; LASS_PIPELINE=cpu always uses the CPU. The CUDA runtime is
//	linked statically, so the build runs on machines without CUDA installed.
//
//	It replaces the per-partial render loop in Sound::render: the partials'
//	parameter streams go to the GPU (constants as values, envelopes as their
//	interpolator segments, anything else as iterated values), the GPU runs
//	Partial::render's synthesis for all partials at once and mixes them, and
//	Sound::render carries on with the mix as before (filter, reverb,
//	spatializer). Loudness is still computed on the CPU.
//
//	The device repeats the CPU's float operations in the same order (see
//	StreamModel.h). What can differ is the last bit of a double-precision
//	sin(): the GPU's and the C library's are both accurate to an ulp or two
//	but not always equal, which very rarely changes the float result.
//	(Exponential envelope segments use the C library's powf, which the GPU
//	cannot reproduce, so those envelopes are iterated on the CPU.)
//
//	A sound is rendered on the CPU instead when any partial has a random
//	wave, possible transients, its own reverb, or a Pan/MultiPan, when the
//	render has no private random streams (DISSCO_DETERMINISTIC_RENDER=0:
//	the GPU skips the transient draws the CPU makes from the shared stream),
//	when the job would need more than LASS_GPUFAST_MAX_MB (default 1024) of
//	device memory, or when no CUDA device is available.
//
//----------------------------------------------------------------------------//

#ifndef __LASS_GPU_FAST_SOUND_H
#define __LASS_GPU_FAST_SOUND_H

#include "Types.h"

class MultiTrack;
class Sound;

namespace lass_gpu {

/// True when partials should render on the GPU: a working CUDA GPU is
/// present and LASS_PIPELINE is not "cpu". Prints the choice once.
bool gpuFastRequested();

/// Renders and mixes `sound`'s partials like Sound::render's partial loop.
/// Returns NULL when the sound is not eligible or the GPU fails; the caller
/// then renders on the CPU. Every channel of the result holds the same
/// samples.
MultiTrack* renderPartials(Sound& sound, int numChannels,
                           m_sample_count_type sampleCount,
                           m_time_type duration, m_rate_type samplingRate);

/// LASS_GPUFAST_VERIFY=1 (a slow diagnostic): render `sound`'s partials on
/// the CPU too and print how that mix differs from `gpuMix`.
void verifyAgainstCpu(Sound& sound, MultiTrack& gpuMix, int numChannels,
                      m_sample_count_type sampleCount, m_time_type duration,
                      m_rate_type samplingRate);

} // namespace lass_gpu

#endif //__LASS_GPU_FAST_SOUND_H
