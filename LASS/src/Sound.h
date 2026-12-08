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
//	Sound.h	
//
//----------------------------------------------------------------------------//

#ifndef __SOUND_H
#define __SOUND_H

//----------------------------------------------------------------------------//
#include "StandardHeaders.h"

#include "XmlReader.h"
#include "Types.h"
#include "Partial.h"
#include "MultiTrack.h"
#include "DynamicVariable.h"
#include "Spatializer.h"
#include "Reverb.h"
#include "Filter.h"
#include "InterpolatorTypes.h"
#include "RenderRandom.h"

#include <cstdint>
#include <optional>

//----------------------------------------------------------------------------//

/**
*	@file Sound.h
*	Defines a Sound object, as well as the static and dynamic parameters
*	that pertain to said object.
**/

/**
*	\var SoundStaticParam START_TIME
*		- When placed in a Score, the sound will start at this time.
**/

/**
*	\var SoundStaticParam DURATION
*		- The sound lasts this long (in seconds)
**/

/**
*	\var SoundStaticParam LOUDNESS
*		- Describes how loud the sound should be perceived 
*		  at its loudest point.
*		- Given in Sones, the valid range is [0,255]
**/

/**
*	\var SoundStaticParam LOUDNESS_RATE
*		- Loudness does not have to be calculated EVERY sample.
*		- This specifies how often loudness is calculated.
*		- the default is 10Hz. NOTE: changed to 44,100Hz
**/

/**
*	\var SoundStaticParam DETUNE_SPREAD
*		- Detuning describes the effect of letting all partials
*		  exponentially converge from random points to their intended
*		  frequencies, or to diverge in the reverse fashion
*		- Detuning spread refers to the the variance in frequences
*		  at the divergent end of the sound (the beginning for
*		  convergence (tuning), the end for divergence (detuning))
*		- A value of 0.0 effectively disables detuning
*		- A value of, say, 0.3 causes the detuned frequencies to fall
*		  within the range [(1.0-0.3)*Freq, (1.0+0.3)*Freq].  In other
*		  words, the SPREAD value is a percent that corresponds to a
*		  range in which the partial will (randomly) fall at the max.
*		  detuning portion of the sound.
**/

/**
*	\var SoundStaticParam DETUNE_DIRECTION
*		- Negative values mean detuning (divergence)
*		- Positive values mean tuning (convergence)
*		- Sound::setDetune() stores the direction canonically as -1.0 or +1.0
**/

/**
*	\var SoundStaticParam DETUNE_VELOCITY
*		- Values over [-1.0, 1.0]
*		- For VELOCITY=0.5, the transition will be linear from start
*		  to end.  For any other value, the transition will be 
*		  exponentially interpolated.
**/

/**
*	\var SoundStaticParam DETUNE_FUNDAMENTAL
*		- Positive values = TRUE (tune/detune the fundamental)
*		- Negative Values = FALSE (do not tune/detune ...)
**/

enum SoundStaticParam
{
    START_TIME,
    DURATION,
    LOUDNESS,
    LOUDNESS_RATE,
    DETUNE_SPREAD,
    DETUNE_DIRECTION,
    DETUNE_VELOCITY,
    DETUNE_FUNDAMENTAL
};

/**
*	\enum SoundDynamicParam
*	Defines the DynamicParameters that can be set for a Sound object.
**/
enum SoundDynamicParam
{
};

/**
*	Conceptually, A Sound is made up from a set of partials.
*	\author Braden Kowitz	
**/
class Sound
    : public ParameterLib<SoundStaticParam, SoundDynamicParam>
{
private:
    Spatializer* spatializer_;
    bool spa_modified_; /* ZIYUAN CHEN, July 2023 */

    /** The partials that make up this sound. **/
    vector<Partial> partials_;

public:

    /**
    *	Appends a partial to this sound.
    **/
    void add(const Partial& partial);

    /**
    *	\return A reference to the partial at the given index.
    **/
    Partial& get(int index);

    /**
    *	\return The number of partials in this sound.
    **/
    int size() const;

    /**
    *	This is a default constructor that sets a few basic parameters
    *	- DURATION = 1.0
    *	- START_TIME = 0.0
    *	- LOUDNESS = 100 (out of 255) Sones
    *	- LOUDNESS_RATE = 10 Hz
    **/
    Sound();
    
    /**
    *	This is a constructor that creates a Sound object
    *	with proper partials already created.
    *	\param numPartials The number of partials in the Sound
    *	\param baseFreq The base freqency of the Sound
    **/
    Sound(int numPartials, m_value_type baseFreq);
    
    
    /**
    * Destructor
    *
    */
    ~Sound();
    /**
    *	This function iterates through the partials, calling setParam on them.
    *	\param p The PartialStaticParam to set
    *	\param v The value to set the parameter to 
    **/
    void setPartialParam(PartialStaticParam p, m_value_type v);
    
    /**
    *	This function iterates through the partials, calling setParam on them.
    *	\param p The PartialDynamicParam to set
    *	\param v The value to set the parameter to
    *	\todo Change FREQUENCY param like old MOSS
    **/
    void setPartialParam(PartialDynamicParam p, DynamicVariable& v);
    
    /**
    *	This function iterates through the partials, calling setParam on them.
    *	\param p The PartialDynamicParam to set
    *	\param v The value to set the parameter to
    **/
    void setPartialParam(PartialDynamicParam p, m_value_type v);


    /**
    *	This function iterates through the partials, calling getParam on them.
    *	\param p The PartialDynamicParam to get the envelope which was used on it
    **/
    void getPartialParamEnv(PartialDynamicParam p);

    /**
    *	This returns a MultiTrack object of the rendered partial.
    *	\param numChannels The number of channels in the MultiTrack
    *	\param samplingRate The sampling rate
    *	\return A MultiTrack
    *	\note The object must be deleted by the user calling the function.
    **/
    MultiTrack* render(
        int numChannels,
        m_rate_type samplingRate = DEFAULT_SAMPLING_RATE);

   
    /**
    *	This function sets the Spatializer used for this sound.
    *	The given parameter is copied into this object's memory.
    *	\param s The Spatializer to use
    **/
    void setSpatializer(Spatializer& s);
    
    /**
    *   This function performs filter in the render() method
    *	\param newFilterObj The Filter object
    **/
    void use_filter(Filter *newFilterObj);

    
    /**
    *   This function performs reverb in the render() method
    *	\param newReverbObj The Reverb object
    **/
    void use_reverb(Reverb *newReverbObj);

    /**
    *	\deprecated
    *   This outputs an XML representation of the object to STDOUT
    **/
    void xml_print( ofstream& xmlOutput, list<Reverb*>& revObjs, list<DynamicVariable*>& dynObjs );
    /**
    *	\deprecated
    **/
    void xml_read(XmlReader::xmltag* soundtag, DISSCO_HASHMAP<m_xml_id_type, Reverb *>* reverbHash, DISSCO_HASHMAP<m_xml_id_type, DynamicVariable *>* dvHash);

    /**
     *  This returns the total duration of the sound.  If there is no reverb
     *  on this sound or any of its partials, this will return exactly
     *  the value of getParam(DURATION).  If any partial has reverb,
     *  though, that partial will need extra time for the reverb to
     *  die out.  Likewise, if the sound has reverb, that will also
     *  take time to die out.
     *	\return The total duration of the sound including reverb
     **/
    m_time_type getTotalDuration(void);

       /**
   * This function changes the parameters resolved around detune
   *    \param direction DETUNE_DIRECTION
   *    \param spread DETUNE_SPREAD
   *    \param velocity
   **/
   void setDetune(double direction, double spread, double velocity);

   /**
   * Gives one partial its own detune settings. They replace the Sound-level
   * DETUNE_* values for that partial only; the other partials keep using the
   * Sound-level values. Arguments are validated like setDetune().
   *    \param partialIndex Zero-based index of the partial
   *    \param direction Negative = detune (diverge), positive = tune (converge)
   *    \param spread Detune spread in [0, 1]
   *    \param velocity Detune velocity in [-1, 1]; 0.5 is a linear transition
   **/
   void setPartialDetune(int partialIndex, double direction, double spread,
                         double velocity);

   /** 
   This function shows the corresponding detune parameters when detune is called on
   **/
   void showDetune();

   /**
   *	Render this sound with private random streams derived from `seed`
   *	(see RenderRandom.h) instead of the global rand() stream. Score::add
   *	sets this when the Score has a render seed. std::nullopt (the default)
   *	keeps the global stream.
   **/
   void setRenderSeed(std::optional<std::uint64_t> seed) { renderSeed_ = seed; }
    
private:
  
    /** Detune settings for one partial (or for the whole Sound). **/
    struct DetuneSettings {
        double direction;
        double spread;
        double velocity;
    };

    /** Per-partial detune settings, keyed by partial index. **/
    map<int, DetuneSettings> partialDetune_;

    /**
    *	This function creates a detuning envelope
	 when exponentially interpolated.
    *	\param env The envelope
    *	\param settings The detune settings to use
    **/
    void setup_detuning_env(ExponentialInterpolator *env,
                            const DetuneSettings& settings,
                            RenderRandom* random);

    /**
    *   This function creates a detuning envelope
         when linearly interpolated(DETUNE_VELOCITY == 0.5).
    *   \param env The envelope
    *	\param settings The detune settings to use
    **/
    void setup_detuning_env(LinearInterpolator *detuning_env,
                            const DetuneSettings& settings,
                            RenderRandom* random);

    /** Draws for the detune envelopes: from `random` if given, otherwise
     *  from the global random() stream. **/
    static long detuneDraw(RenderRandom* random);

    /** Seed of this sound's private random streams, if any. **/
    std::optional<std::uint64_t> renderSeed_;

    /**
    *	Pointer to a filter object that will apply filter to this sound
    **/
    Filter *filterObj;
    
    /**
    *	Pointer to a reverb object that will apply reverb to this sound
    **/
    Reverb *reverbObj;
};


//----------------------------------------------------------------------------//
#endif //__SOUND_H
