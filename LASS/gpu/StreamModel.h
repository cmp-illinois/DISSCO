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
//	StreamModel.h
//
//	Plain data and arithmetic shared by the host and the CUDA renderer
//	(GpuSynth.cu). Every formula here repeats, operation for operation and
//	type for type, what the CPU code it names computes, so the device makes
//	the same float values. Keep them in step with that code.
//
//----------------------------------------------------------------------------//

#ifndef __LASS_GPU_STREAM_MODEL_H
#define __LASS_GPU_STREAM_MODEL_H

#include <cmath>

#ifdef __CUDACC__
#define LASS_HD __host__ __device__
#else
#define LASS_HD
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846264338327950288
#endif

namespace lass_gpu {

/// How one piece of a parameter stream is produced.
enum SegmentKind : int
{
	/// `count` copies of vFrom.
	SEG_FILL = 0,
	/// LinearInterpolatorIterator: vFrom, then `value += delta` each sample,
	/// delta = (vTo - vFrom) / steps. count == steps > 0.
	SEG_LINEAR = 1,
	/// ExponentialInterpolatorIterator for j = 1 .. steps. Its pow() is the C
	/// library's powf, which is not correctly rounded (and differs between
	/// its FMA and non-FMA builds), so the device cannot recompute it: the
	/// host computes powf(base, I * alpha) for each j into a table (shared
	/// by segments with the same timing) and the device does the rest.
	SEG_EXPONENTIAL = 2,
};

/// One piece of a parameter stream, covering samples [start, start + count).
struct StreamSegment
{
	long start;
	long count;
	long steps;
	int kind;
	float vFrom, vTo;
	long table;     // SEG_EXPONENTIAL: offset of its powf table (steps values)
	float powAlpha; // SEG_EXPONENTIAL: powf(base, alpha)
};

/// ExponentialInterpolatorIterator's value from its two powf results.
LASS_HD inline float exponentialValue(float vFrom, float vTo, float powI, float powAlpha)
{
	float y1 = vFrom;
	float y2 = vTo;
	if (y1 == 0)
		y1 = .0001f;
	if (y2 == 0)
		y2 = .0001f;
	return y1 + (y2 - y1) * ((1 - powI) / (1 - powAlpha));
}

/// The iterator's alpha for a segment (after its 0 -> .0001f replacement).
LASS_HD inline float exponentialAlpha(float vFrom, float vTo)
{
	float y1 = vFrom == 0 ? .0001f : vFrom;
	float y2 = vTo == 0 ? .0001f : vTo;
	float alpha = 3;
	if (y1 > y2)
		alpha = -alpha;
	return alpha;
}

/// A count meaning "for the rest of the stream" (an iterator that never
/// moves on: see segmentsFromEnvelope in GpuFastSound.cpp).
constexpr long kForever = 1L << 62;

/// pmod from Partial.cpp, on the same float.
LASS_HD inline float pmod(float num)
{
	while (num > 1.0)
		num -= 1.0;
	return num;
}

/// Per-sample synthesis inputs for one partial at one sample.
struct SampleInputs
{
	float loudness, waveShape;
	float tremoloAmp, tremoloPhase;     // phase before this sample's step
	float ringModAmp, ringModPhase;     // phase before this sample's step
	float phaseOffset;
	float phaseModDepth, phaseModPhase; // phase before this sample's step
	float carrierPhase;                 // after this sample's step
	float amptransient;
	bool randomWave;
	int randomDraw;                     // the random wave's draw
	double randMax;
};

/// Partial::render's frequency for one sample (before the carrier step).
LASS_HD inline float sampleFrequency(float frequency, float freqEnv,
                                     float detuning, float vibratoAmp,
                                     float vibratoPhase, float freqtransient)
{
	float vibrato = (float) (vibratoAmp * sin(2.0 * M_PI * vibratoPhase));
	float f = frequency * freqEnv * detuning;
	f = (float) (f * (1.0 + vibrato));
	f += f * freqtransient;
	return f;
}

/// One of Partial::render's two transient generators (amplitude or
/// frequency), stepped once per sample with that sample's width, amplitude
/// and probability. Draws come from the partial's private stream, in the
/// CPU's order (the amplitude generator's, then the frequency one's).
struct TransientGenerator
{
	float width = 0.0;   // amptrans_width / freqtrans_width
	int flag = 0;        // amptransflag
	int place = 0;       // amptransplace
	int check = 0;       // amptranscheck = (int) width, with width 0.0
	float modifier = 0;  // amplifier / freqmod

	template <typename Random>
	LASS_HD float step(long s, long numSamplesToRender, float widthNow, float transAmp,
	                   float probability, Random& random, float randMax)
	{
		width = widthNow;
		float trans = transAmp;
		if (check <= 0 && s + width < numSamplesToRender) {
			float r = ((float) random.next() / randMax);
			if (r <= probability) {
				trans *= (float) random.next() / randMax;
				if (((float) random.next() / randMax) <= 0.5)
					trans *= -1;
				modifier = trans;
				flag = 1;
				place = 0;
			}
			check = (int) width;
		}
		float transient;
		if (flag) {
			if (place < width / 2)
				transient = modifier * place / (width / 2);
			else
				transient = modifier * (width - place) / (width / 2);
			place++;
			if (place >= width)
				flag = 0;
		} else {
			transient = 0;
		}
		check--;
		return transient;
	}
};

/// Partial::render's amplitude and sample for one sample.
LASS_HD inline void sampleOutput(const SampleInputs& in, float& amplitude,
                                 float& sample)
{
	float tremolo = (float) (in.tremoloAmp * sin(2.0 * M_PI * in.tremoloPhase));
	float amp = (float) (in.loudness * in.waveShape * (1.0 + tremolo));
	amp = amp + in.amptransient * amp;
	float rm = (float) (in.ringModAmp * sin(2.0 * M_PI * in.ringModPhase));
	amp = (float) (amp * ((1.0 - in.ringModAmp) + rm));

	float phase = in.carrierPhase + in.phaseOffset;
	if (in.phaseModDepth != 0.0)
		phase = (float) (phase + in.phaseModDepth * sin(2.0 * M_PI * in.phaseModPhase));

	amplitude = amp;
	if (in.randomWave)
		sample = (float) (amp * 2 * ((((double) in.randomDraw) / in.randMax) - 0.5));
	else
		sample = (float) (amp * (sin(2.0 * M_PI * phase)));
}

} // namespace lass_gpu

#endif //__LASS_GPU_STREAM_MODEL_H
