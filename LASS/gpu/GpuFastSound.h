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
//	The result is the CPU's, bit for bit. The device repeats the CPU's float
//	operations in the same order (see StreamModel.h), and what it cannot
//	repeat is done here: transients, random-wave draws and the modulations'
//	phases are iterated on the CPU, and exponential segments and vibratos use
//	tables made with the C library's powf and sin. The carrier phases are
//	serial additions, made by one device thread per partial. Linear segments
//	are filled in parallel from pieces that give each addition's exact float
//	(linearPieces), and the sines (float) (a * sin(2.0 * M_PI * x)) come from
//	float arithmetic when that is sure to give the doubles' float, and from
//	doubles otherwise (scaledSinFloat).
//
//	A sound is rendered on the CPU instead when any partial has its own
//	reverb or a Pan/MultiPan, when the job would need more device memory than
//	its share of what is free (LASS_GPUFAST_MAX_MB sets it), when no CUDA
//	device is available, or after the GPU stopped working (a fatal CUDA
//	error).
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

/// Whether the last sound this thread rendered with renderPartials went to the
/// GPU (true before the first).
bool lastRenderUsedGpu();

/// LASS_GPUFAST_VERIFY=1 (a slow diagnostic): render `sound`'s partials on
/// the CPU too and print how that mix differs from `gpuMix`.
void verifyAgainstCpu(Sound& sound, MultiTrack& gpuMix, int numChannels,
                      m_sample_count_type sampleCount, m_time_type duration,
                      m_rate_type samplingRate);

} // namespace lass_gpu

#endif //__LASS_GPU_FAST_SOUND_H
