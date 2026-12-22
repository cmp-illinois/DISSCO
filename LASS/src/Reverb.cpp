//----------------------------------------------------------------------------//
//
//	MOSS - Musical Object-Oriented Sound Synthesis
//
//	Reverb.cpp
//
//	Written by Andrew Kurtz & Jim Lindstrom 2002
//
//      Edited for use with Reverb Envelopes by Andy Latham, March 2005
//      April 25, 2005:  Finished updating for reverb envelopes.
//        I'm not sure if the XML output will work correctly. -AL
//.
//
//----------------------------------------------------------------------------//

/* Best if viewed with 4-space tabs */

#ifndef __MOSS_REVERB_CPP
#define __MOSS_REVERB_CPP

//----------------------------------------------------------------------------//

#include "SoundSample.h"
#include "Track.h"
#include "MultiTrack.h"
#include "LPCombFilter.h"
#include "AllPassFilter.h"
#include "Reverb.h"
#include "Types.h"
#include <cmath>

#ifdef __APPLE__
#include <vecLib/vDSP.h>
#endif

//----------------------------------------------------------------------------//


/**
 *  default constructor
 **/
Reverb::Reverb(m_rate_type samplingRate)
{
  float comb_gain_list[REVERB_NUM_COMB_FILTERS];
  float lp_gain_list[REVERB_NUM_COMB_FILTERS];
  int i;

  comb_gain_list[0] = 0.46f;
  comb_gain_list[1] = 0.48f;
  comb_gain_list[2] = 0.50;
  comb_gain_list[3] = 0.52f;
  comb_gain_list[4] = 0.53f;
  comb_gain_list[5] = 0.55f;

  vector<envelope_segment> segmentCollection;
  envelope_segment seg;

  seg.x = 0.0; seg.y = 0.83f;
  seg.interType = LINEAR; seg.lengthType = FLEXIBLE;
  segmentCollection.push_back(seg);
  seg.x = 1.0; seg.y = 0.83f;
  segmentCollection.push_back(seg);

  percentReverb = new Envelope(segmentCollection);

  float hi_low_spread = 0.05f;
  for(i=0;i<REVERB_NUM_COMB_FILTERS;i++)
    lp_gain_list[i] = static_cast<float>(0.05 + (hi_low_spread * (0.95 - comb_gain_list[i])));

  ConstructorCommon(percentReverb, &comb_gain_list[0], &lp_gain_list[0],
		    0.7f, 0.6f, samplingRate);

}

Reverb::Reverb(float room_size, m_rate_type samplingRate)
{
  float comb_gain_list[REVERB_NUM_COMB_FILTERS];
  float lp_gain_list[REVERB_NUM_COMB_FILTERS];
  int i;

  vector<envelope_segment> segmentCollection;
  envelope_segment seg;

  float flatReverb = static_cast<float>(0.345 + (0.625 * room_size));
  seg.x = 0.0; seg.y = flatReverb;
  seg.interType = LINEAR; seg.lengthType = FLEXIBLE;
  segmentCollection.push_back(seg);
  seg.x = 1.0; seg.y = flatReverb;
  segmentCollection.push_back(seg);
  percentReverb = new Envelope(segmentCollection);
  float hilow_spread  = static_cast<float>(0.056 + (0.430 * room_size));
  float gainAllPass   = 0.7f;
  float delay         = static_cast<float>(0.176 + (0.233 * room_size));

//  percentReverb->Print();
  comb_gain_list[0] = 0.46f;
  comb_gain_list[1] = 0.48f;
  comb_gain_list[2] = 0.50;
  comb_gain_list[3] = 0.52f;
  comb_gain_list[4] = 0.53f;
  comb_gain_list[5] = 0.55f;

  for(i=0;i<REVERB_NUM_COMB_FILTERS;i++)
    lp_gain_list[i] = static_cast<float>(0.05 + (hilow_spread * (0.95 - comb_gain_list[i])));

  ConstructorCommon(percentReverb, &comb_gain_list[0], &lp_gain_list[0],
		    gainAllPass, delay, samplingRate);

}

Reverb::Reverb(Envelope *percentReverb, float hilow_spread, float gainAllPass,
	       float delay, m_rate_type samplingRate)
{
  float comb_gain_list[REVERB_NUM_COMB_FILTERS];
  float lp_gain_list[REVERB_NUM_COMB_FILTERS];
  int i;
  Envelope* temp = new Envelope(*percentReverb);
  percentReverb = new Envelope(*temp);

  comb_gain_list[0] = 0.46f;
  comb_gain_list[1] = 0.48f;
  comb_gain_list[2] = 0.50;
  comb_gain_list[3] = 0.52f;
  comb_gain_list[4] = 0.53f;
  comb_gain_list[5] = 0.55f;

  for(i=0;i<REVERB_NUM_COMB_FILTERS;i++)
    {
//      cout<<i<<endl;
      lp_gain_list[i] = static_cast<float>(0.05 + (hilow_spread * (0.95 - comb_gain_list[i])));
    }
  ConstructorCommon(percentReverb, &comb_gain_list[0], &lp_gain_list[0],
		    gainAllPass, delay, samplingRate);
  delete temp;
}

/**
 *  advanced constructor
 *
 * percentReverb - this Envelope that defines the intended mix between reverb
 *   sound and the original sound over the length of the sound.
 *   1.00 is all reverb sound, 0.00 is all original sound.
 * combGainList - this is an array of 6 floats that acts like an equalizer
 *   for the reverbed sound.  Each float controls the gain on one band of
 *   the reverbed sound.  If, for example, you zero the first number, you
 *   the reverberator will have no effect on the lowest frequencies in your
 *   source sound, but will still respond to higher frequencies.
 * gainAllPasss - this parameter has two effects.  For delay values in the
 *   range that 'Elements of Computer Music' intended for this reverberator
 *   to be used with (anything on the order of milliseconds), this
 *   allPassGain acts to delay the reverb'ed sound slightly and smooth the
 *   reverb'ed sound.  At much higher delay values, on the order of seconds
 *   or tenth of seconds, the gainAllPass parameter primarily acts as a rate
 *   of echo decay parameter.  If you imagine an infinite series of echos,
 *   multiplied by an exponentially decaying envelope, this parameter acts
 *   as the decay rate of the envelope (higher values mean higher decay rate,
 *   lower values mean lower decay rate, and thus more echos)
 * delay - this is the overall delay in units of seconds.  This is analogous
 *   to room size.
 * samplingRate - the sampling rate of the input sounds
 **/
Reverb::Reverb(Envelope *percentReverb, float *combGainList, float *lpGainList,
	       float gainAllPass, float delay, m_rate_type samplingRate)
{
  // We have to copy this envelope, to prevent a seg fault when the common
  // constructor deletes it  --- cavis
  Envelope* temp = new Envelope(*percentReverb);
  percentReverb = new Envelope(*temp);

  ConstructorCommon(percentReverb, combGainList, lpGainList, gainAllPass,
		    delay, samplingRate);
  // The medium constructor above frees its temporary copy; this one leaked it
  // on every construction. ConstructorCommon has already taken its own copy.
  delete temp;
}

/*
 * constructor common - this code is used to unify code from the two
 *   constructors. Both do the same work, but based on varying degrees
 *   of user specification of parameters
 *
 * percentReverb - this Envelope defines the intended mix between reverb
 *   sound and the original sound over the length of the sound.
 *   1.00 is all reverb sound, 0.00 is all original sound.
 * combGainList - this is an array of 6 floats that acts like an equalizer
 *   for the reverbed sound.  Each float controls the gain on one band of
 *   the reverbed sound.  If, for example, you zero the first number, you
 *   the reverberator will have no effect on the lowest frequencies in your
 *   source sound, but will still respond to higher frequencies.
 * gainAllPasss - this parameter has two effects.  For delay values in the
 *   range that 'Elements of Computer Music' intended for this reverberator
 *   to be used with (anything on the order of milliseconds), this
 *   allPassGain acts to delay the reverb'ed sound slightly and smooth the
 *   reverb'ed sound.  At much higher delay values, on the order of seconds
 *   or tenth of seconds, the gainAllPass parameter primarily acts as a rate
 *   of echo decay parameter.  If you imagine an infinite series of echos,
 *   multiplied by an exponentially decaying envelope, this parameter acts
 *   as the decay rate of the envelope (higher values mean higher decay rate,
 *   lower values mean lower decay rate, and thus more echos)
 * delay - this is the overall delay in units of seconds.  This is analogous
 *   to room size.
 * hilow_spread - this is a value between 0.0 and 1.0 (inclusive) that
 *   determines the ratio of low-repsonse to high response.  For a value of
 *   1.0, the low-frequence response of the reverb will be as high as possible
 *   given the values of the other parameters.  For a value of 0.0, the reverb
 *   will have as uniform a response with respect to freqeuency as allowed by
 *   the other reverb parameters
 * samplingRate - the sampling rate of the input sounds
 **/
void Reverb::ConstructorCommon(Envelope *percentReverbInput, float *combGainList,
			       float *lpGainList, float gainAllPass, float delay,
			       m_rate_type samplingRate)
{
  long combdelay[REVERB_NUM_COMB_FILTERS];
  int i;
  // Own a private copy of the mix envelope, then release the caller's.
  this->percentReverb = new Envelope(*percentReverbInput);
  delete percentReverbInput;
  // figure out allpass filter parameters
  //gainReverb = percentReverb;              //these two lines need fixing
  //    actually, the above and below two lines probably won't be needed
  //gainDirect = 1 - percentReverb;

  combdelay[0] = (long)(samplingRate*0.050);
  combdelay[1] = (long)(samplingRate*0.056);
  combdelay[2] = (long)(samplingRate*0.061);
  combdelay[3] = (long)(samplingRate*0.068);
  combdelay[4] = (long)(samplingRate*0.072);
  combdelay[5] = (long)(samplingRate*0.078);

  // Make comb filters (figure out low-pass gains better)
  for(i=0;i<REVERB_NUM_COMB_FILTERS;i++)
    {
      lpcfilter[i] = new LPCombFilter(combGainList[i], combdelay[i], lpGainList[i]);
    }

  // Make an all pass filter
  allPassDelay = delay;
  apfilter = new AllPassFilter(gainAllPass, (long)((m_time_type)allPassDelay*samplingRate) );

  // Find the decay time
  float alpha = 0.0; // alpha is the steady state gain (which is also the max of the gain fn
#define max(x,y) ((x) > (y) ? (x) : (y))
  for(i=0;i<6;i++)
    alpha = static_cast<float>(max(alpha, combGainList[i]/(1.0 - lpGainList[i])));
  float T_r = static_cast<float>(-3.0 * delay / log(alpha));
  decay_duration = static_cast<float>(T_r*1.0);

  for(i=0;i<REVERB_NUM_COMB_FILTERS;i++)
    echoesFade = echoesFade && echoFadesOut(combGainList[i], lpGainList[i]);
  allPassFades = std::abs(gainAllPass * (1 - gainAllPass * gainAllPass)) < 1;
}

bool Reverb::echoFadesOut(float combGain, float lpGain)
{
  // Each round trip multiplies the echo by at most comb / (1 - low-pass).
  // From 0.9999 on, fading would take the better part of an hour. The
  // comparisons are written so that "not a number" gains don't pass.
  const float lp = std::abs(lpGain);
  return lp < 1 && std::abs(combGain) / (1 - lp) < 0.9999f;
}

/**
 *	destructor
 **/
Reverb::~Reverb()
{
  //cout << "&&&&&&&&&&&&&&&&&&&&& REVERB DESTRUCTOR CALLED!" << endl;
  int i;

  for(i=0;i<REVERB_NUM_COMB_FILTERS;i++)
    delete lpcfilter[i];

  delete apfilter;
  delete percentReverb;
}

/**
 *	This method applies reverb to a single sample
 **/
m_sample_type Reverb::do_reverb(m_sample_type x_t, float x_value)
{
  return do_reverb(x_t, x_value, percentReverb);
}
m_sample_type Reverb::do_reverb(m_sample_type x_t, float x_value, Envelope *percentReverbinput)
{
  m_sample_type y;
  // Retain our envelope's lookup cache on the normal sample path. Copy external
  // envelopes as before, and preserve the copy constructor's duration/rate
  // reset if a caller edited those settings through getEnvelope().
  if (percentReverbinput != percentReverb ||
      percentReverbinput->getDuration() != 1.0f ||
      percentReverbinput->getSamplingRate() != DEFAULT_SAMPLING_RATE) {
    Envelope* temp = new Envelope(*percentReverbinput);
    delete percentReverb;
    percentReverb = temp;
  }

  // run the sample through various comb filters (for effeciency
  // reasons, I hard coded this (instead of looping from 0 to
  // (REVERB_NUM_COMB_FILTERS-1).
  y  = lpcfilter[0]->do_filter(x_t);
  y += lpcfilter[1]->do_filter(x_t);
  y += lpcfilter[2]->do_filter(x_t);
  y += lpcfilter[3]->do_filter(x_t);
  y += lpcfilter[4]->do_filter(x_t);
  y += lpcfilter[5]->do_filter(x_t);
  y /= (m_sample_type)REVERB_NUM_COMB_FILTERS;

  // after adding up the results, run it through an allpass filter
  y = apfilter->do_filter(y);
  // Mix it with the input sound
  float durationofEnv = percentReverb->getDuration();
  float EnvelopeValueAtx = percentReverb->getValue(x_value,durationofEnv);
  y = (EnvelopeValueAtx*y) + ((1 - EnvelopeValueAtx)*x_t);
  return y;
}

/**
 *  This method resets the reverb unit.  Comb-filters and all-pass
 *    filters are state-ful machines -- meaning that use not only the
 *    parameter from the current call, but also the previous n parameters
 *    and combine them, in some fashion, to produce the current output.
 *    Thus two calls to reverb or a filter with identical parameters might
 *    not produce the same output, unless you call the reset() member to
 *    reset internal buffers.
 **/
void Reverb::reset(void)
{
  int i;

  for(i=0;i<REVERB_NUM_COMB_FILTERS;i++)
    lpcfilter[i]->reset();
  apfilter->reset();
}

/**
 *	This method applies reverb to MultiTrack
 **/
MultiTrack &Reverb::do_reverb_MultiTrack(MultiTrack &inWave)
{
  return do_reverb_MultiTrack(inWave, percentReverb);
}

MultiTrack &Reverb::do_reverb_MultiTrack(MultiTrack &inWave, Envelope *percentReverbinput)
{
  MultiTrack *newMultiTrack;
  SoundSample *newWave, *newAmp;

  // create the new MultiTrack
  newMultiTrack = new MultiTrack();

  Envelope* temp = new Envelope(*percentReverbinput);
  delete percentReverb;
  percentReverb = temp;
  // iterate over all individual tracks
  // for each track:
  //  grab the SoundSample from inside the Track
  //  filter the SoundSample, which returns a NEW SoundSample
  //  reset the filter so that it can be used fresh next time
  //  create a new track based on the returned, filtered SoundSample
  //  add this new track to the output MultiTrack
  for (Track* curTrack : inWave)
    {
      newWave = do_reverb_SoundSample(&curTrack->getWave(), percentReverb);
      reset();
      // Only rebuild the amplitude envelope if the source carried one; when
      // amplitude tracking is off this avoids a full-length allocation per track.
      newAmp  = curTrack->hasAmp() ? constructAmp(newWave) : 0;
      reset();
      newMultiTrack->add(new Track(newWave, newAmp));
    }

  return *newMultiTrack;
}

/**
 *	This method applies reverb to Track
 **/
Track &Reverb::do_reverb_Track(Track &inWave)
{
  return do_reverb_Track(inWave, percentReverb);
}
Track &Reverb::do_reverb_Track(Track &inWave, Envelope *percentReverbinput)
{
  Track *newTrack;
  SoundSample *newWave, *newAmp;
  // delete percentReverb;
  // percentReverb = new Envelope(*percentReverbinput);

  Envelope* temp = new Envelope(*percentReverbinput);
  delete percentReverb;
  percentReverb = temp;
  // grab the SoundSample from inside the Track
  // filter the SoundSample, which returns a NEW SoundSample
  // create a new track based on the returned, filtered SoundSample
  newWave = do_reverb_SoundSample(&inWave.getWave(), percentReverb);
  reset();
  newAmp  = inWave.hasAmp() ? constructAmp(newWave) : 0;
  newTrack = new Track(newWave, newAmp);

  return *newTrack;
}

/**
 *	This method applies reverb to a SoundSample object
 **/
// do_reverb's mix of the reverberated samples (wet) and the input (dry).
#ifndef __APPLE__
static void mixWetDry(const float* __restrict in, float* __restrict out, float wet, long n)
{
  for (long i = 0; i < n; i++)
    out[i] = (wet * out[i]) + ((1 - wet) * in[i]);
}
#endif

SoundSample *Reverb::do_reverb_SoundSample(SoundSample *inWave)
{
  return do_reverb_SoundSample(inWave, percentReverb);
}
SoundSample *Reverb::do_reverb_SoundSample(SoundSample *inWave, Envelope *percentReverbinput)
{
  SoundSample *outWave;

  Envelope* temp = new Envelope(*percentReverbinput);
  delete percentReverb;
  percentReverb = temp;

  outWave = new SoundSample(inWave->getSampleCount(),
			    inWave->getSamplingRate());

#ifdef __APPLE__
  // macOS buffer path: process entire audio buffer at once using
  // do_filter_buffer (tight loops / vDSP SIMD) instead of per-sample calls.
  long N = (long)inWave->getSampleCount();
  float* inData  = &(*inWave)[0];
  float* outData = &(*outWave)[0];

  // Accumulate the 6 comb filter outputs.
  vector<float> combSum(N, 0.0f);
  vector<float> filterBuf(N);
  for (int f = 0; f < REVERB_NUM_COMB_FILTERS; f++) {
    lpcfilter[f]->do_filter_buffer(inData, filterBuf.data(), N);
    vDSP_vadd(combSum.data(), 1, filterBuf.data(), 1,
              combSum.data(), 1, (vDSP_Length)N);
  }

  // Scale by 1 / REVERB_NUM_COMB_FILTERS.
  float scale = 1.0f / (float)REVERB_NUM_COMB_FILTERS;
  vDSP_vsmul(combSum.data(), 1, &scale, combSum.data(), 1, (vDSP_Length)N);

  // All-pass filter into outData.
  apfilter->do_filter_buffer(combSum.data(), outData, N);

  // Precompute envelope values and apply wet/dry mix:
  //   out[i] = env[i] * apOut[i] + (1-env[i]) * in[i]
  //          = env[i] * (apOut[i] - in[i]) + in[i]
  float duration = percentReverb->getDuration();
  float invN = 1.0f / (float)N;
  vector<float> envVals(N);
  for (long i = 0; i < N; i++)
    envVals[i] = percentReverb->getValue((float)i * invN, duration);

  // diff[i] = apOut[i] - in[i]  (vDSP_vsub: C = B - A)
  vector<float> diff(N);
  vDSP_vsub(inData, 1, outData, 1, diff.data(), 1, (vDSP_Length)N);

  // outData[i] = envVals[i] * diff[i] + in[i]
  vDSP_vma(envVals.data(), 1, diff.data(), 1, inData, 1,
           outData, 1, (vDSP_Length)N);

#else
  // The sample count and data pointers are read once instead of per sample.
  // (float)s / N divides by the count converted to float, exactly as
  // (float)i / getSampleCount() did. From DISSCO 2.1 viskores-restructure b8360cc.
  const m_sample_count_type N = inWave->getSampleCount();
  if (N > 0) {
    const float* inData = &(*inWave)[0];
    float* outData = &(*outWave)[0];
    const float fN = (float)N;
    // do_reverb copies percentReverb again on every sample unless it has
    // the copy constructor's duration and rate; only then is it the same
    // envelope throughout, as the block path below assumes.
    if (percentReverb->getDuration() != 1.0f ||
        percentReverb->getSamplingRate() != DEFAULT_SAMPLING_RATE) {
      for (m_sample_count_type s = 0; s < N; s++)
        outData[s] = do_reverb(inData[s], (float)s / fN, percentReverb);
    } else {
      // The same operations as do_reverb, filter by filter over the whole
      // block instead of sample by sample (so bit-identical): the six comb
      // filters, summed in order and divided by six; the all-pass filter;
      // then the wet/dry mix.
      vector<float> sum((size_t)N);
      LPCombFilter::do_filter_sum(lpcfilter, REVERB_NUM_COMB_FILTERS, inData, sum.data(), (long)N);
      apfilter->do_filter_block(sum.data(), outData, (long)N);
      // Mix: y = (E * y) + ((1 - E) * x), with E = getValue((float)s / N).
      // E is the same for many samples in a row.
      const float durationofEnv = percentReverb->getDuration();
      for (long s = 0; s < (long)N;) {
        float wet;
        const long runEnd = percentReverb->getValueRun(s, (long)N, fN, durationofEnv, wet);
        mixWetDry(inData + s, outData + s, wet, runEnd - s);
        s = runEnd;
      }
    }
  }
#endif

  return outWave;
}

/**
 *  This method returns the delay (analogous to the hall size, and in
 *    units of seconds) that the reverberator is using
 **/
float Reverb::getDecay(void)
{
  // this value used to be multiplied by 4 for some reason that I can't fathom.  this
  // was the cause of a multitude of extra silence at the end of the file, so I killed it.
  //  -AL
  return decay_duration;
}

/**
 *  This method returns a pointer to the reverb envelope
 *
 **/
Envelope* Reverb::getEnvelope(void)
{
  return percentReverb;
}

/**
 *  Reconstruct an Amp SoundSample given the Wave SoundSample
 *
 * This function works by scanning from t=0 to t=max over a
 * 'wave' SoundSample and finding the max over a window around
 * every sample.  The size of the window (see windowRadius) is
 * calculated so that the lowest possible sound component (20
 * Hz) will fit one cycle into that window.  Then, no matter
 * what partials are present in a SoundSample, we can always
 * be assured of finding at least one full cycle of every frequency
 * component.
 *
 * the algorithm used here is a slight optimization of simply running
 * a nested loop (once over all samples, and an inner one over the
 * window surrounding that point, plus or minus windowRadius).  Instead,
 * we only search the full window once at the beginning, or if the previous
 * maximum amplitude value falls out of the left end (lower time values) of
 * the window.  Otherwise, we simply increment our step through time values
 * (pos) and compare the new sample in the right-most position in our window
 * with the max amplitude from the last step.  This way we SIGNIFICANTLY
 * cut down on running time.  The simple nested-loop algorithm evaluates every
 * point 2205 times.  This algorithm evaluates only as much as needed.  I
 * have no idea what that average- or worst-case complexity is, but suffice
 * to say, this is WAY faster.
 **/
SoundSample *Reverb::constructAmp(SoundSample *wave)
{
  m_sample_count_type nSamples, windowRadius;
  long ctr1, pos, maxAmpPos;
  m_rate_type sampRate;
  SoundSample *ampWave;
  m_sample_type maxAmp;

  // initialize various variables
  // loop over all samples
  nSamples = wave->getSampleCount();
  sampRate = wave->getSamplingRate();
  ampWave = new SoundSample(nSamples, sampRate, false);
  windowRadius = (m_sample_count_type) (1.0/20.0*sampRate / 2.0);

  // find the initial max (over a window of plus/minus windowRadius,
  // with the center at index=0 of the wave SoundSample
  maxAmp = (*wave)[0];
  maxAmpPos = 0;
  for(ctr1=1; ctr1<min(windowRadius,nSamples); ctr1++)
    {
      if((*wave)[ctr1] > maxAmp)
	{
	  maxAmp = (*wave)[ctr1];
	  maxAmpPos = ctr1;
	}
    }

  // loop over all samples
  for(; ctr1<nSamples; ctr1++)
    {
      // has the old maximum gone out of range (too far to the left
      //  of the window) ?
      if(maxAmpPos <= (ctr1 - windowRadius))
	{
	  // yes, so find a new maximum over the whole window
	  maxAmp = 0.0;
	  for(pos = max(ctr1-windowRadius,0); pos < min(ctr1+windowRadius,nSamples); pos++)
	    {
	      if((*wave)[pos] > maxAmp)
		{
		  maxAmp = (*wave)[pos];
		  maxAmpPos = pos;
		}
	    }
	}
      // Valid indices are 0..nSamples-1; clamping to nSamples read one
      // element past the end of the wave buffer near the end of every track.
      // (Fix adapted from DISSCO 2.1 bd151af.)
      else if(maxAmp < (*wave)[min(ctr1+windowRadius, nSamples-1)])
	{
	  maxAmp = (*wave)[min(ctr1+windowRadius, nSamples-1)];
	  maxAmpPos = min(ctr1+windowRadius, nSamples-1);
	}
      (*ampWave)[ctr1] = maxAmp;
    }
  return ampWave;
}

/**
 *   This outputs an XML representation of the object to STDOUT
 *
 **/
void Reverb::xml_print( ofstream& xmlOutput )
{
  int i;
  Reverb* pnt2rev = this;
  xmlOutput << "<reverb id=\"" << reinterpret_cast<m_xml_id_type>(pnt2rev) << "\">" << endl;
  //  I don't know if this next line will work -AL
  xmlOutput << "\t<percentReverb value=\"" << percentReverb << "\" />" << endl;
  xmlOutput << "\t<allPassDelay value=\"" << allPassDelay << "\" />" << endl;
  xmlOutput << "\t<decay_duration value=\"" << decay_duration << "\" />" << endl;

  // XML for each LPCombFilter
  for( i=0; i<REVERB_NUM_COMB_FILTERS; i++ )
    {
      lpcfilter[i]->xml_print( xmlOutput );
    }

  apfilter->xml_print( xmlOutput );
  xmlOutput << "</reverb>" << endl;
}

void Reverb::xml_read(XmlReader::xmltag *reverbtag)
{

  // Sanity Check
  if(strcmp("reverb",reverbtag->name))
    {
      printf("Not a reverb tag!  This is a %s tag!\n",reverbtag->name);
      return;
    }

  char *value;
  if((value = reverbtag->findChildParamValue("gainDirect","value")) != 0)
      set_gainDirect(static_cast<float>(atof(value)));

  if((value = reverbtag->findChildParamValue("gainReverb","value")) != 0)
      set_gainReverb(static_cast<float>(atof(value)));

  if((value = reverbtag->findChildParamValue("allPassDelay","value")) != 0)
      set_allPassDelay(static_cast<float>(atof(value)));

  if((value = reverbtag->findChildParamValue("decay_duration","value")) != 0)
      set_decay_duration(static_cast<float>(atof(value)));

  XmlReader::xmltag *childtag;
  int lpIndex = 0;
  while((childtag = reverbtag->children->find("LPCombFilter")) != 0)
  {
    LPCombFilter* lp = new LPCombFilter();
    lp->xml_read(childtag);
    setLPComb(lpIndex, lp);
    lpIndex++;
  }

  while((childtag = reverbtag->children->find("AllPassFilter")) != 0)
  {
    AllPassFilter* apf = new AllPassFilter();
    apf->xml_read(childtag);
    setAllPass(apf);
  }
}

void Reverb::set_gainDirect(float new_gainDirect)
{
  // new_gainDirect = 0.0;
  // TODO: unused variable
  (void) new_gainDirect;
  gainDirect = 1; //new_gainDirect
}

void Reverb::set_gainReverb(float new_gainReverb)
{
  // new_gainReverb = 0.0;
  // TODO: unused variable
  (void) new_gainReverb;
  gainReverb = 1; //new_gainReverb;
}

void Reverb::set_allPassDelay(float new_allPassDelay)
{
  allPassDelay = new_allPassDelay;
}

void Reverb::set_decay_duration(float new_decay_duration)
{
  decay_duration = new_decay_duration;
}

void Reverb::setLPComb(int idx, LPCombFilter *f)
{
  lpcfilter[idx] = f;
}

void Reverb::setAllPass(AllPassFilter *f)
{
  apfilter = f;
}

#endif //MOSS_REVERB_CPP
