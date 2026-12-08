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
//	Sound.cpp
//
//----------------------------------------------------------------------------//

#ifndef __SOUND_CPP
#define __SOUND_CPP

//----------------------------------------------------------------------------//
#include "Sound.h"
#include "Score.h"
#include "Loudness.h"
#include "StageProfiler.h"
#ifdef LASS_HAVE_CUDA
#include "../gpu/GpuFastSound.h"
#endif

#include <cstdlib>
#include <cstring>

#include <cmath>

//----------------------------------------------------------------------------//
Sound::Sound()
{
    setParam(DURATION, 1.0);
    setParam(START_TIME, 0.0);
    setParam(LOUDNESS, 44100.0);
    setParam(LOUDNESS_RATE, 44100.0);
    setParam(DETUNE_SPREAD, 0.0);		//0.3
    setParam(DETUNE_DIRECTION, -1.0);		//0.0
    setParam(DETUNE_VELOCITY, 0.5);		//-1.0
    setParam(DETUNE_FUNDAMENTAL, 1);		//-1.0
    filterObj = NULL;
    reverbObj = NULL;
    spatializer_ = new Spatializer();
    spa_modified_ = false;
}
  
//----------------------------------------------------------------------------//
Sound::Sound(int numPartials, m_value_type baseFreq)
{

    spatializer_ = new Spatializer();
    spa_modified_ = false; /* ZIYUAN CHEN, July 2023 */
    // Initialize these before the early return below -- otherwise a
    // too-small numPartials leaves them as uninitialized garbage, and
    // ~Sound()'s `if (reverbObj) delete reverbObj;` (same for filterObj)
    // reads and deletes whatever was on the heap at construction time.
    filterObj = NULL;
    reverbObj = NULL;
    if (numPartials < 1)
    {
        cerr << "ERROR: Sound: Creation with less than 1 partial." << endl;
        return;
    }
    
    // generate each subsequent partial
    for (int i=0; i<numPartials; i++)
    {
        Partial p;
        p.setParam(RELATIVE_AMPLITUDE, static_cast<m_value_type>(1/pow(2.71828,i)));

        // INCREMENT FREQUENCY MULTIPLIER FOR GLISSANDO
        p.setParam(FREQUENCY, baseFreq * (i+1));
        p.setParam(PARTIAL_NUM, static_cast<m_value_type>(i));
        partials_.push_back(p);
    }

    setParam(DURATION, 1.0);
    setParam(START_TIME, 0.0);
    setParam(LOUDNESS, 44100.0);
    setParam(LOUDNESS_RATE, 44100.0);

    setParam(DETUNE_SPREAD, 0.0);
    setParam(DETUNE_DIRECTION, -1.0);		//-1.0
    setParam(DETUNE_VELOCITY, 0.5);
    setParam(DETUNE_FUNDAMENTAL, 1.0);		//0.0

    reverbObj = NULL;

}



//----------------------------------------------------------------------------//
void Sound::add(const Partial& partial)
{
    partials_.push_back(partial);
}

//----------------------------------------------------------------------------//
Partial& Sound::get(int index)
{
    return partials_[index];
}

//----------------------------------------------------------------------------//
int Sound::size() const
{
    return (int) partials_.size();
}

//----------------------------------------------------------------------------//
void Sound::setPartialParam(PartialStaticParam p, m_value_type v)
{
    for (Partial& partial : partials_)
        partial.setParam(p,v);
}

//----------------------------------------------------------------------------//
void Sound::setPartialParam(PartialDynamicParam p, DynamicVariable& v)
{
    for (Partial& partial : partials_)
        partial.setParam(p,v);
}

//----------------------------------------------------------------------------//
void Sound::setPartialParam(PartialDynamicParam p, m_value_type v)
{
    int i = 1;

    for (Partial& partial : partials_)
    {
        m_value_type mod_val = v;

        // FOR GLISSANDO
        if( p == FREQUENCY )
	    mod_val *= i;

        partial.setParam(p,mod_val);
        i++;
    }
}


//----------------------------------------------------------------------------//
void Sound::setDetune(double direction, double spread, double velocity){

  // Preserve the historical all-zero sentinel as an explicit no-op.
  if (spread == 0.0 && direction == 0.0 && velocity == 0.0){
		return;
  }

  if (!std::isfinite(direction) || direction == 0.0){
    cerr << "ERROR: Sound: DETUNE_DIRECTION must be a finite, non-zero value."
         << endl;
		return;
  }

  if (!std::isfinite(spread) || spread < 0.0 || spread > 1.0){
    cerr << "ERROR: Sound: DETUNE_SPREAD must be between 0 and 1." << endl;
		return;
  }

  if (!std::isfinite(velocity) || velocity < -1.0 || velocity > 1.0){
    cerr << "ERROR: Sound: DETUNE_VELOCITY must be between -1 and 1." << endl;
		return;
  }

  // Direction is a sign, not a magnitude. Canonicalizing here keeps the
  // renderer's two envelope branches compatible with legacy positive and
  // negative values such as 0.5 and -0.5.
  setParam(DETUNE_DIRECTION, direction < 0.0 ? -1.0f : 1.0f);
  setParam(DETUNE_SPREAD, static_cast<m_value_type>(spread));
  setParam(DETUNE_VELOCITY, static_cast<m_value_type>(velocity));
//   setParam(DETUNE_FUNDAMENTAL, 1);
}

//----------------------------------------------------------------------------//
void Sound::setPartialDetune(int partialIndex, double direction, double spread,
                             double velocity){
  if (partialIndex < 0){
    cerr << "ERROR: Sound: partial detune needs a non-negative partial index."
         << endl;
    return;
  }

  if (!std::isfinite(direction) || direction == 0.0){
    cerr << "ERROR: Sound: partial DETUNE_DIRECTION must be a finite, non-zero value."
         << endl;
    return;
  }

  if (!std::isfinite(spread) || spread < 0.0 || spread > 1.0){
    cerr << "ERROR: Sound: partial DETUNE_SPREAD must be between 0 and 1." << endl;
    return;
  }

  if (!std::isfinite(velocity) || velocity < -1.0 || velocity > 1.0){
    cerr << "ERROR: Sound: partial DETUNE_VELOCITY must be between -1 and 1." << endl;
    return;
  }

  partialDetune_[partialIndex] =
      DetuneSettings{direction < 0.0 ? -1.0 : 1.0, spread, velocity};
}

//----------------------------------------------------------------------------//
void Sound::showDetune(){

  cout << "\t detune direction is " << getParam(DETUNE_DIRECTION) << endl;
  cout << "\t detune spread is " << getParam(DETUNE_SPREAD) << endl;
  cout << "\t detune velocity is... " << getParam(DETUNE_VELOCITY) << endl;
  cout << "\t detune fundamental is " << getParam(DETUNE_FUNDAMENTAL) << endl;
}

//----------------------------------------------------------------------------//
/*
void Sound::getPartialParamEnv(PartialDynamicParam p)
{
    Iterator<Partial> it = iterator();
    int i = 1;

    while(it.hasNext())
    {
        m_value_type mod_val = v;

        // FOR GLISSANDO
        if( p == FREQUENCY )
	    mod_val *= i;

        it.next().getParamEnv(p);
        i++;  
    }
}
*/
//----------------------------------------------------------------------------//
MultiTrack* Sound::render(
    int numChannels,
    m_rate_type samplingRate)
    // Remember, the default value for samplingRate (as defined in the
    //  .h file is DEFAULT_SAMPLING_RATE
{
    //------------------
    // calculate loudness for this sound.
    //------------------

    // negative loudness values signify that
    // loudness is not to be calculated for this sound.
    if (getParam(LOUDNESS) >= 0)
    {
        cout << "\t Calculating Loudness..." << endl;
        StageProfiler::Scope loudnessTime(StageProfiler::LOUDNESS);
        //m_rate_type loudnessRate = m_rate_type(getParam(LOUDNESS_RATE));
        //Loudness::calculate(*this, loudnessRate);
        Loudness::calculate(*this);
    }

    //------------------
    // do the detuning setup 
    //------------------
    // With a render seed, stream 0 is for this sound's detune draws and
    // stream i+1 is partial i's; otherwise everything uses the global stream.
    std::optional<RenderRandom> detuneRandom;
    if (renderSeed_)
      detuneRandom.emplace(RenderRandom::derive(*renderSeed_, 0));
    RenderRandom* detuneRandomPtr = detuneRandom ? &*detuneRandom : nullptr;
    for (size_t index = 0; index < partials_.size(); ++index)
      partials_[index].setRenderSeed(
          renderSeed_ ? std::optional<std::uint64_t>(
                            RenderRandom::derive(*renderSeed_, index + 1))
                      : std::nullopt);

    if (size() != 0) {
      cout << "\t Creating Envelopes..." << endl;

      if(getParam(DETUNE_FUNDAMENTAL) == 1.0){
	cout << "\t using DETUNE" << endl;
//      showDetune();

        const DetuneSettings soundDetune{
            getParam(DETUNE_DIRECTION), getParam(DETUNE_SPREAD),
            getParam(DETUNE_VELOCITY)};

        for (int index = 0; index < static_cast<int>(partials_.size()); ++index){
          Partial& partial = partials_[index];
          // A partial with its own settings (DETUNE applied by PARTIAL) uses
          // them; every other partial uses the Sound-level settings.
          const auto own = partialDetune_.find(index);
          const bool hasOwnDetune = own != partialDetune_.end();
          const DetuneSettings& settings =
              hasOwnDetune ? own->second : soundDetune;

          // Each partial always draws its envelope (and its random number),
          // so adding per-partial settings does not shift the random
          // sequence for the rest of the piece.
          if (settings.velocity == 0.5){
	    LinearInterpolator dv;
            setup_detuning_env(&dv, settings, detuneRandomPtr);
            // With no spread the envelope is a flat 1.0 (no detune). Skip it
            // so an envelope set directly on the partial is not overwritten.
            if (hasOwnDetune || settings.spread != 0.0)
              partial.setParam(DETUNING_ENV,dv);
  	  } else{
            ExponentialInterpolator detuning_env;
            setup_detuning_env(&detuning_env, settings, detuneRandomPtr);
            if (hasOwnDetune || settings.spread != 0.0)
              partial.setParam(DETUNING_ENV,detuning_env);
	  }
        }
      }
    }

    //------------------
    // render each partial, and composite into a single track.
    //------------------

    cout << "\t Rendering..." << endl;

    /*
     * duration gets tricky when you've got partials and sounds, either or both
     * of which can have different reverb applied.  'duration' refers to the
     * 'dry' duration of this sound.  This is analogous to the length of time an
     * instrument is buzzing a noise.  This is the duration of time we are
     * generating sine waves in the partial.  After 'duration', each partial may
     * or may not have reverb applied to it, and the overall sound may have
     * reverb (potentially on top -- meaning, in addition to -- the partials'
     * reverb.
     *
     * in contrast, getTotalDuration() returns the total audible length of time
     * during which this sound, its partials, and any reverb will produce noise.
     */
    m_time_type duration = getParam(DURATION);

    // compute # of samples, taking into account space for reverb die-out
    m_sample_count_type sampleCount;
    sampleCount = (m_sample_count_type) ((m_time_type)getTotalDuration() * (m_time_type)samplingRate);

    /* ZIYUAN CHEN, July 2023: Partial::render() now returns (potentially spatialized) MultiTracks */
    StageProfiler::Scope partialsTime(StageProfiler::PARTIALS);
    MultiTrack* composite = NULL;
    // True when every channel of `composite` holds the same samples.
    bool identicalChannels = false;

#ifdef LASS_HAVE_CUDA
    // CUDA rendering of the partials, in CUDA builds with a working GPU; see
    // gpu/GpuFastSound.h. NULL means this sound renders on the CPU below.
    if (size() != 0 && lass_gpu::gpuFastRequested())
    {
        composite = lass_gpu::renderPartials(*this, numChannels, sampleCount,
                                             duration, samplingRate);
        identicalChannels = composite != NULL;
        if (composite != NULL)
        {
            cout << "\t Rendered partials on the GPU" << endl;
            lass_gpu::verifyAgainstCpu(*this, *composite, numChannels,
                                       sampleCount, duration, samplingRate);
        }
    }
#endif

    if (composite != NULL)
    {
        // already rendered
    }
    else if (size() == 0)
    {
        // there are no partials
        // create a new empty MultiTrack:
        composite = new MultiTrack(numChannels, sampleCount, samplingRate);
        // should we zero this memory out?
    }
    else
    {
        composite = partials_[0].render(numChannels, sampleCount, duration, samplingRate);

        for (size_t i = 1; i < partials_.size(); i++)
        {
            MultiTrack* tempTrack = partials_[i].render(numChannels, sampleCount, duration, samplingRate);
            composite->composite(*tempTrack);
            delete tempTrack;
        }
    }
  
    /* Chain of Conversion:
     * Track ---do_reverb_Track-->       Track        in Partial::render()
     * ...   ---spatialize_Track-->      MultiTrack   in Partial::render()
     * ...   ---do_filter_MultiTrack-->  MultiTrack   in Sound::render()
     * ...   ---do_reverb_MultiTrack-->  MultiTrack   in Sound::render()
     * ...   ---spatialize_MultiTrack--> MultiTrack   in Sound::render()
     */
  
    partialsTime.stop();

    // do the filter
    if (filterObj != NULL){
      StageProfiler::Scope filterTime(StageProfiler::SOUND_FILTER);
      identicalChannels = false;
      cout << "\t Applying Filter..." << endl;
      MultiTrack &filteredTrack = filterObj->do_filter_MultiTrack(*composite);
		delete composite;
		composite = &filteredTrack;
    }
    
  
    // do the reverb
    if (reverbObj != NULL) {
      StageProfiler::Scope reverbTime(StageProfiler::SOUND_REVERB);
      cout << "\t Applying Reverb..." << endl;
      MultiTrack* reverbed;
      static const bool duplicateReverb = [] {
        const char* env = std::getenv("LASS_GPUFAST_DUP_REVERB");
        return !(env && std::strcmp(env, "0") == 0);
      }();
      if (identicalChannels && duplicateReverb && composite->size() > 1)
      {
        // Every channel is the same and do_reverb_MultiTrack resets the
        // reverb between channels, so reverberate one channel and copy it.
        // Adapted from DISSCO 2.1 viskores-restructure 3a8b566.
        MultiTrack first;
        first.add(new Track(*composite->get(0)));
        MultiTrack& once = reverbObj->do_reverb_MultiTrack(first);
        reverbed = new MultiTrack();
        for (int c = 0; c < composite->size(); c++)
          reverbed->add(new Track(*once.get(0)));
        delete &once;
      }
      else
      {
        reverbed = &reverbObj->do_reverb_MultiTrack(*composite);
      }
      MultiTrack &reverbedTrack = *reverbed;
      delete composite;
      reverbTime.stop();

	//------------------
	// spatialize the sound into a MultiTrack object
	//------------------

  /* ZIYUAN CHEN, July 2023: On the default behavior of spatialization (Sound side)
   *   If a non-placeholder subclass of Spatializer (Pan/MultiPan) is set in the partials,
   *     "spatializer_" in the sound will be a placeholder and should be IGNORED.
   *   Otherwise, (indirectly) calling Spatializer::spatialize_Track() will cause each
   *     track to be averaged across all channels (default placeholder behavior) and
   *     OVERWRITE any spatialization performed by the partials!
   *   Compare Partial::render().
   */
	cout << "\t Spatializing..." << endl;

	if (!spa_modified_)
		return &reverbedTrack;

	StageProfiler::Scope spatializeTime(StageProfiler::SOUND_SPATIALIZE);
	MultiTrack* mt = spatializer_->spatialize_MultiTrack(reverbedTrack, numChannels, sampleCount, samplingRate);

	// delete the temporary track object that held the unspatialized reverbed sound
	delete &reverbedTrack;

	return mt;
     }
       else
     {
	//------------------
	// spatialize the sound into a MultiTrack object
	//------------------

  /* ZIYUAN CHEN, July 2023 - See above */
	cout << "\t Spatializing..." << endl;

	if (!spa_modified_)
		return composite;

	StageProfiler::Scope spatializeTime(StageProfiler::SOUND_SPATIALIZE);
	MultiTrack* mt = spatializer_->spatialize_MultiTrack(*composite, numChannels, sampleCount, samplingRate);
	delete composite;
	return mt;
      }
}

//----------------------------------------------------------------------------//
void Sound::setSpatializer(Spatializer& s)
{
    delete spatializer_;
    spatializer_ = s.clone();
    spa_modified_ = true;
}

//----------------------------------------------------------------------------//
void Sound::use_reverb(Reverb *newReverbObj)
{
  if (reverbObj != NULL){
    delete reverbObj;
  }
	reverbObj = newReverbObj;
}


void Sound::use_filter(Filter *newFilterObj){
  if (filterObj!= NULL){
    delete filterObj;
  }
  filterObj = newFilterObj;
}


//----------------------------------------------------------------------------//
long Sound::detuneDraw(RenderRandom* random)
{
  return random ? random->next() : ::random();
}

//----------------------------------------------------------------------------//
void Sound::setup_detuning_env(ExponentialInterpolator *detuning_env,
                               const DetuneSettings& settings,
                               RenderRandom* random)
{
//cout << "               EXPONENTIAL Interpolator" << endl;

  // it does no detune/tune, return
  if(getParam(DETUNE_FUNDAMENTAL) != 1.0) {
       		return;
  }

  double x[3], y[3], spread0, spread, vel;
  double randy = (float)detuneDraw(random) / (float)RAND_MAX;

  // determine the shape of the envelope
  vel = settings.velocity;
  x[0] = 0.0;
  y[0] = 1.0;

  x[1] = vel * 0.95 + randy * 0.05;
  y[1] = x[1]; 
//cout << "orig x1= " <<x[1] << endl;
  x[2] = 1.0;
  y[2] = 0.0;

  // scale by the height spread of the envelope
  spread0 = settings.spread;
  spread = spread0 * randy * 2.0 - spread0;
/*
cout << "    randy=" << randy << endl; 
cout << 	"Final spread= " << spread << endl;
*/
  y[0] *= spread;
  y[1] *= spread * (randy * 0.5); 

  // then offset to normalize the whole thing at 1.0
  y[0] += 1.0;
  y[1] += 1.0;
  y[2] += 1.0;
	
  if(settings.direction < 0.0) // divergence (detuning)
  {
//cout << "		diverging (detuning)" << endl;
  detuning_env->addEntry(static_cast<m_time_type>(x[0]), static_cast<m_value_type>(y[2]));
  detuning_env->addEntry(static_cast<m_time_type>(x[1]), static_cast<m_value_type>(y[1]));
  detuning_env->addEntry(static_cast<m_time_type>(x[2]), static_cast<m_value_type>(y[0]));
/*
cout << "  x0=" << x[0] << " y2=" << y[2] << endl;
cout << "  x1=" << x[1] << " y1=" << y[1] << endl;
cout << "  x2=" << x[2] << " y0=" << y[0] << endl;
//int sever; cin >> sever;
*/
  } else if(settings.direction > 0.0) {      // convergence (tuning)
//cout << "		 converging (tuning)" << endl;
  detuning_env->addEntry(static_cast<m_time_type>(x[0]), static_cast<m_value_type>(y[0]));
  detuning_env->addEntry(static_cast<m_time_type>(x[1]), static_cast<m_value_type>(y[1]));
  detuning_env->addEntry(static_cast<m_time_type>(x[2]), static_cast<m_value_type>(y[2]));
/*
cout << "    	x0=" << x[0] << " y0=" << y[0] << endl;
cout << "    	x1=" << x[1] << " y1=" << y[1] << endl;
cout << "   	x2=" << x[2] << " y2=" << y[2] << endl;
//int sever; cin >> sever;
*/
  }

}


//----------------------------------------------------------------------------//

void Sound::setup_detuning_env(LinearInterpolator *detuning_env,
                               const DetuneSettings& settings,
                               RenderRandom* random){
	
//cout << "		LINEAR Interpolator" << endl;

// it does no detune/tune, return
  if(getParam(DETUNE_FUNDAMENTAL) != 1.0) {
                return;
  }

  float x[3], y[3], spread0, spread, vel;
  double randy = (float)detuneDraw(random) / (float)RAND_MAX;

  // determine the shape of the envelope
  vel = static_cast<float>(settings.velocity);
  x[0] = 0.0;
  y[0] = 1.0;

  x[1] = static_cast<float>(((vel*0.95)+1.0)/2.0);
  y[1] = x[1];
  x[2] = 1.0;
  y[2] = 0.0;

  // scale by the height spread of the envelope
  spread0 = static_cast<float>(settings.spread);
  spread = static_cast<float>(spread0 * randy * 2.0 - spread0);
/*
cout << "    randy=" << randy << endl;
cout <<         "Final spread= " << spread << endl;
*/
  y[0] *= spread;
  y[1] = static_cast<float>(y[1] * (spread * (randy * 0.5)));

  // then offset to normalize the whole thing at 1.0
  y[0] += 1.0;
  y[1] += 1.0;
  y[2] += 1.0;

  if(settings.direction < 0.0) // divergence (detuning)
  {
//cout << "			divergence (detuning)" << endl;
  detuning_env->addEntry(x[0], y[2]);
  detuning_env->addEntry(x[1], y[1]);
  detuning_env->addEntry(x[2], y[0]);
/*
cout << "  x0=" << x[0] << " y2=" << y[2] << endl;
cout << "  x1=" << x[1] << " y1=" << y[1] << endl;
cout << "  x2=" << x[2] << " y0=" << y[0] << endl;
*/
  } else if(settings.direction > 0.0) {      // convergence (tuning)
  
//cout << "			convergence (tuning)" << endl;
  detuning_env->addEntry(x[0], y[0]);
  detuning_env->addEntry(x[1], y[1]);
  detuning_env->addEntry(x[2], y[2]);
/*
cout << "  x0=" << x[0] << " y0=" << y[0] << endl;
cout << "  x1=" << x[1] << " y1=" << y[1] << endl;
cout << "  x2=" << x[2] << " y2=" << y[2] << endl;
*/
  }
}
//----------------------------------------------------------------------------//
m_time_type Sound::getTotalDuration(void)
{
	m_time_type curDuration, maxDuration;

	maxDuration = getParam(DURATION);
	for (Partial& partial : partials_)
	{
		curDuration = partial.getTotalDuration(getParam(DURATION));
		if(curDuration > maxDuration)
			maxDuration = curDuration;
	}

	maxDuration = static_cast<m_time_type>(maxDuration + ( (reverbObj != NULL) ? reverbObj->getDecay() : 0.0));

	return maxDuration;
}

//----------------------------------------------------------------------------//
void Sound::xml_print( ofstream& xmlOutput, list<Reverb*>& revObjs, list<DynamicVariable*>& dynObjs )
{
	xmlOutput << "\t<sound>" << endl;

	// Output reverb ID and update reverb collection if necessary
	xmlOutput << "\t\t<reverb_ptr id=\"" << reinterpret_cast<m_xml_id_type>(reverbObj) << "\" />" << endl;
	list<Reverb*>::const_iterator revit;
	
	for( revit=revObjs.begin(); revit != revObjs.end(); revit++ )
	{
		if( (*revit) == reverbObj )
			break;
	}
	if( revit == revObjs.end() ){
		revObjs.push_back( reverbObj );
	}

	// Static Parameters
	xmlOutput << "\t\t<duration value=\"" << getParam(DURATION) << "\" />" << endl;	
	xmlOutput << "\t\t<start_time value=\"" << getParam(START_TIME) << "\" />" << endl;
	xmlOutput << "\t\t<loudness value=\"" << getParam(LOUDNESS) << "\" />" << endl;
	xmlOutput << "\t\t<loudness_rate value=\"" << getParam(LOUDNESS_RATE) << "\" />" << endl;
	xmlOutput << "\t\t<detune_spread value=\"" << getParam(DETUNE_SPREAD) << "\" />" << endl;
	xmlOutput << "\t\t<detune_direction value=\"" << getParam(DETUNE_DIRECTION) << "\" />" << endl;
	xmlOutput << "\t\t<detune_velocity value=\"" << getParam(DETUNE_VELOCITY) << "\" />" << endl;
	xmlOutput << "\t\t<detune_fundamental value=\"" << getParam(DETUNE_FUNDAMENTAL) << "\" />" << endl;

	//Dynamic Parameters
	spatializer_->xml_print( xmlOutput );
	
	// Output XML for partials
	for (Partial& partial : partials_)
    {
		partial.xml_print( xmlOutput, revObjs, dynObjs );
	}

	xmlOutput << "\t</sound>" << endl;
}

//----------------------------------------------------------------------------//
void Sound::xml_read(XmlReader::xmltag* soundtag, DISSCO_HASHMAP<m_xml_id_type, Reverb *>* reverbHash, DISSCO_HASHMAP<m_xml_id_type, DynamicVariable *>* dvHash)
{
	if(strcmp("sound",soundtag->name))
	{
		printf("Not a sound tag?!  This is a %s tag!\n", soundtag->name);
		return;
	}

	char *value;
	
	if((value=soundtag->findChildParamValue("reverb_ptr","id")) != 0)
		if(Reverb* temp = (*reverbHash)[static_cast<m_xml_id_type>(std::strtoll(value, nullptr, 10))])
			use_reverb(temp);
	if((value = soundtag->findChildParamValue("duration","value")) != 0)
		setParam(DURATION, static_cast<m_value_type>(atof(value)));
	if((value = soundtag->findChildParamValue("start_time","value")) != 0)
		setParam(START_TIME, static_cast<m_value_type>(atof(value)));
	if((value = soundtag->findChildParamValue("loudness","value")) != 0)
		setParam(LOUDNESS, static_cast<m_value_type>(atof(value)));
	if((value = soundtag->findChildParamValue("loudness_rate","value")) != 0)
		setParam(LOUDNESS_RATE, static_cast<m_value_type>(atof(value)));
	double detuneSpread = getParam(DETUNE_SPREAD);
	double detuneDirection = getParam(DETUNE_DIRECTION);
	double detuneVelocity = getParam(DETUNE_VELOCITY);
	bool hasDetuneParameters = false;
	if((value = soundtag->findChildParamValue("detune_spread","value")) != 0) {
		detuneSpread = atof(value);
		hasDetuneParameters = true;
	}
	if((value = soundtag->findChildParamValue("detune_direction","value")) != 0) {
		detuneDirection = atof(value);
		hasDetuneParameters = true;
	}
	if((value = soundtag->findChildParamValue("detune_velocity","value")) != 0) {
		detuneVelocity = atof(value);
		hasDetuneParameters = true;
	}
	if(hasDetuneParameters)
		setDetune(detuneDirection, detuneSpread, detuneVelocity);
	if((value = soundtag->findChildParamValue("detune_fundamental","value")) != 0)
		setParam(DETUNE_FUNDAMENTAL, static_cast<m_value_type>(atof(value)));
	
	XmlReader::xmltag *partialtag;

	while((partialtag=soundtag->children->find("partial")) != 0)
	{
		Partial p;
		p.xml_read(partialtag, reverbHash, dvHash);
		partials_.push_back(p);
	}
}

//----------------------------------------------------------------------------//
Sound::~Sound(){
  if(reverbObj)delete reverbObj;
  if(filterObj)delete filterObj;
  if(spatializer_) delete spatializer_;
  
}


//----------------------------------------------------------------------------//
#endif //__SOUND_H
