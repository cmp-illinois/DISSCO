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
//	Partial.h	
//
//----------------------------------------------------------------------------//

#ifndef __PARTIAL_H
#define __PARTIAL_H

//----------------------------------------------------------------------------//
#include "StandardHeaders.h"

#include "XmlReader.h"
#include "Types.h"
#include "ParameterLib.h"
#include "Track.h"
#include "Spatializer.h"
#include "Reverb.h"

#include <cstdint>
#include <memory>
#include <optional>

//----------------------------------------------------------------------------//
/**
*	@file Partial.h
*	Defines a Partial object, as well as the static and dynamic parameters
*	that pertain to said object.
**/

/**
*	Defines the static parameters that can be set for a Partial object.
*	- RELATIVE_AMPLITUDE
*		- Used by Loudness to balance the amplitude of partials.
*		- Set these values in any range you like.
*	- PARTIAL_NUM
*		- Defines the number partial.
*		- 0 is the lowest partial.
*		- Currently only used for Frequency Deviation calculations.
*	- WAVE_TYPE
*	    - Specify type of wave
**/
enum PartialStaticParam
{
    RELATIVE_AMPLITUDE,
    PARTIAL_NUM,
    WAVE_TYPE
};

/**
*	Defines the Dynamic parameters that can be set for a Partial object.
*	- FREQUENCY
*		- The pitch at which a partial is heard.
*		- Set in Hz. (no bounds checking)
*	- WAVE_SHAPE
*		- How the partial changes it's amplitude over time.
*		- Envelope should start and end at y=0; otherwise "clicks" and 
*	           "pops" will be created
*	- TREMOLO_AMP
*		- The amplitude of tremolo (size of the effect).
*		- Given as a scaling factor to amplitude.
*	- TREMOLO_RATE
*		- Given in Hz. (see vibrato rate)
*	- VIBRATO_AMP
*		- The amplitude of vibrato (size of the effect).
*		- Given as a scaling factor to frequency.
*	- VIBRATO_RATE
*		- Given in Hz. (6 Hz is a "normal" vibrato)
*	- PHASE / CARRIER_PHASE
*		- The fixed carrier phase offset, expressed as a normalized cycle.
*		- 0.0 is 0 degrees, 0.25 is 90 degrees, and 1.0 is one full cycle.
*	- PHASE_AMP_ENV
*		- The depth of phase modulation, expressed as a normalized cycle.
*	- PHASE_RATE_ENV
*		- The phase-modulation oscillator rate, expressed in Hz.
*   - RING_MOD_AMP
*       - The depth of ring modulation: how much of the partial is
*         multiplied by the ring modulation sine wave.
*       - 0 leaves the partial unchanged; 1 is full ring modulation
*         (the partial is multiplied by a sine from -1 to +1, so its
*         pitch is replaced by two sidebands at pitch +/- RING_MOD_RATE);
*         values in between mix the two.
*       - Bug fix: this said 0 produces silence, but 0 leaves the
*         partial unchanged (every partial starts at 0). -- Tony Chai, 2026
*   - RING_MOD_RATE
*       - The frequency of the ring modulation sine wave.
*       - Given in Hz.
*	- FREQUENCY_DEVIATION ****Commmented out (i.e. not used anywhere, but can be put back in)*****
*		- Specifies how randomly scaled the frequencies
*		  of this partial will be.
*		- Range [0 - 1]
*		- Could be specified as a value or as an envelope which will
*		  affect the frequency.  Exactly the same effect can be obtained
*		  by using GLISSANDO_ENV or DETUNING_ENV. See comment for
*		  glissando envelope.
*	- LOUDNESS_SCALAR
*		- Not to be set by users.
*		- This variable is set by the Loudness routines.
*		- The scaling factor is then taken into account at every sample.
*	- GLISSANDO_ENV *******Commented Out (i.e. not used anywhere, but can be put back in) *****
*		- This is a glissando envelope.  It is multiplied by the
*		- frequency at every point.  Thus, if you leave it at 1.0 (The
*		  default, it will not affect anything).  If you leave it at 1.0
*		  for most of the sound, then interpolate it down to 0.5, the 
*		  partial will trail off (by an octave down) at the end of the
*		  sound.
*		- The y values for this envelope can be any positive number.  a
*		  value of 0 will kill the sound (0 frequency), and too high of
*		  a value could make the frequency inaudible or above Nyquist
*		  (no bounds checking).
*	- DETUNING_ENV ******** (Commmented Out) *********
*		- used to gradually tune or detune a partial.  It's an envelope,
*		  and acts just like a glissando envelope, but more general.
*       - AMPTRANS_AMP_ENV
*               - used to control the value of amplitude transients
*               - the value of the amp envelope is a maximum transient modifier
*               - this value is multiplied by a random percentage and then
*                 used to modify the amplitude as follows:
*                  If the value after the percentage is applied is 0.7, then
*		   the amplitude will be 1.7 or 0.3 times its original value.
*       - AMPTRANS_RATE_ENV
*               - used to control the rate of amplitude transients
*               - the value of the rate envelope is the percentage chance of a
*                 transient occuring at that particular time
*       - FREQTRANS_AMP_ENV
*               - used to control the amplitude of frequency transients
*               - see AMPTRANS_AMP_ENV for an explanation
*       - FREQTRANS_RATE_ENV
*               - used to control the rate of frequency transients
*               - see AMPTRANS_RATE_ENV for an explanation
*       - AMPTRANS_WIDTH
*               - the width of any amplitude transient in samples
*               - defaults to 1103, or 0.025 seconds.
*       - FREQTRANS_WIDTH
*               -the width of any frequency transient in samples
*               - defaults to 1103, or 0.025 seconds.
**/
enum PartialDynamicParam
{
    FREQUENCY,
    WAVE_SHAPE,
    TREMOLO_AMP,
    TREMOLO_RATE,
    VIBRATO_AMP,
    VIBRATO_RATE,
    PHASE,
    CARRIER_PHASE = PHASE,
    //FREQUENCY_DEVIATION,
    LOUDNESS_SCALAR,
    //GLISSANDO_ENV,
    FREQ_ENV,
    DETUNING_ENV,
    AMPTRANS_AMP_ENV,
    AMPTRANS_RATE_ENV,
    FREQTRANS_AMP_ENV,
    FREQTRANS_RATE_ENV,
    AMPTRANS_WIDTH,
    FREQTRANS_WIDTH,
    PHASE_AMP_ENV,
    PHASE_RATE_ENV,
	RING_MOD_AMP,
	RING_MOD_RATE
};

// the loudness routines will look at RELATIVE_AMPLITUDE, FREQUENCY,
// and WAVE_SHAPE, then fill out LOUDNES_SCALAR.

/**
*	A partial is a building block of all sounds.  It is a simple Sin wave
*	that is manipulated by several dynamic and static parameters.
**/
class Partial : public ParameterLib<PartialStaticParam, PartialDynamicParam>
{
public:

	/**
	 * Default constructor that sets a few basic parameters
	 * - RELATIVE_AMPLITUDE = 1.0
	 * - PARTIAL_NUM = 1.0
	 * - WAVE_SHAPE = 1.0
	 * - FREQUENCY = 440
	 * - LOUDNESS_SCALAR = 1.0
	 * - CARRIER_PHASE = 0.0 cycles
	 * - PHASE_AMP_ENV = 0.0 cycles
	 * - PHASE_RATE_ENV = 0.0 Hz
	 * - All trans envelopes = 0
	 * - Both TRANS_WIDTH = 1103
	 **/
	Partial();

	/**
	 * Copying a Partial gives the copy its own clone of the Spatializer and
	 * shares the Reverb (see the members below). Partials are copied while a
	 * Sound is being built, so the Spatializer used to leak on every copy.
	 **/
	Partial(const Partial& other);
	Partial& operator=(const Partial& other);
	~Partial() override;

	/** ZIYUAN CHEN, July 2023
	 * This returns a MultiTrack object of the rendered partial.
	 * (In the former version, it returned a Track object, which is
	 * then added together in Sound::render(). But spatializing the
	 * partials independently calls for a MultiTrack for each.)
	 * The object must be deleted by the user calling the function.
	 * \param sampleCount The number of samples
     * \param numChannels The number of channels in the MultiTrack
	 * \param duration The duration
	 * \param samplingRate The sampling rate
	 * \return A Track
	**/
	MultiTrack* render(int numChannels,
		m_sample_count_type sampleCount,
		m_time_type duration,
		m_rate_type samplingRate = DEFAULT_SAMPLING_RATE);

	/**
	 * Give render() a private random stream (see RenderRandom.h) for its
	 * transients and random wave, instead of reseeding and drawing from the
	 * global rand() stream. Sound::render sets this when its Score has a
	 * render seed; std::nullopt (the default) keeps the global stream.
	 **/
	void setRenderSeed(std::optional<std::uint64_t> seed) { renderSeed_ = seed; }

	/** The render seed set by setRenderSeed, if any. **/
	std::optional<std::uint64_t> getRenderSeed() const { return renderSeed_; }

	/** LASS's random effects. Each has its own stream of numbers, so one
	 *  doesn't shift another. **/
	enum class RandomEffect { AmplitudeTransients = 0, FrequencyTransients = 1, Noise = 2 };

	/**
	 * Bug fix: #244 gave every partial its own transients and noise, but
	 * Prof. Tipei decided (2026-12-01) that this follows the modifier's
	 * Apply setting: applied by SOUND, a sound's partials share them (as a
	 * one-thread render did through v2.2.2); applied by PARTIAL, that partial
	 * gets its own. -- Tony Chai, 2026
	 *
	 * The seed of the stream the sound's partials share. Sound::render sets
	 * it next to setRenderSeed (which is this partial's own).
	 **/
	void setSoundRenderSeed(std::optional<std::uint64_t> seed) { soundRenderSeed_ = seed; }

	/**
	 * Whether this partial has its own numbers for `effect` (the modifier
	 * was applied by PARTIAL) or shares the sound's (by SOUND, the default).
	 **/
	void setOwnRandomNumbers(RandomEffect effect, bool own);

	/**
	 * The seed `effect` draws from in render() (and in the CUDA renderer):
	 * from this partial's own seed or the sound's shared one, as set above.
	 * std::nullopt without a render seed (the global rand() stream is used).
	 **/
	std::optional<std::uint64_t> randomSeedFor(RandomEffect effect) const;

	/** True when this partial has its own Reverb. **/
	bool hasReverb() const { return reverbObj != nullptr; }

	/** True when this partial's Spatializer is the default one, which
	 *  spreads the partial evenly over all channels (not a Pan/MultiPan). **/
	bool hasDefaultSpatializer() const;

    /** ZIYUAN CHEN, July 2023
    *	This function sets the Spatializer used for this partial.
    *	The given parameter is copied into this object's memory.
    *	\param s The Spatializer to use
    **/
    void setSpatializer(Spatializer& s);
    
	/**
	 *   Use this object to perform reverb in the render() method.
	 *   The Partial takes ownership of the Reverb (as Sound::use_reverb does)
	 *   and frees it when the last copy of the Partial is destroyed.
	 *   \param newReverbObj A pointer to a Reverb object allocated with new
	**/
	void use_reverb(Reverb *newReverbObj);
    
	/**
	*	\deprecated
	*   This outputs an XML representation of the object to STDOUT
	**/
	void xml_print( ofstream& xmlOutput, list<Reverb*>& revObjs, list<DynamicVariable*>& dynObjs );
	/**
	* \deprecated
	**/
	void xml_read( XmlReader::xmltag* partialtag, DISSCO_HASHMAP<m_xml_id_type, Reverb *>* reverbHash, DISSCO_HASHMAP<m_xml_id_type, DynamicVariable *> *dvHash);

	/**
	 *  This returns the total length (in seconds) of the partial.  
	 *  \param dryDuration The input 'dryDuration' is the duration 
	 *		of the sound without any effects added on.  
	 *  \return The total length of time returned includes
	 *  		time for the reverb to die out.
	 **/
	m_time_type getTotalDuration(m_time_type dryDuration);

private:

	/**
	 * \deprecated
	 *  Auxillary function to assist in loading dv's from XML
	 **/
	void auxLoadParam(enum PartialDynamicParam param,XmlReader::xmltag *tag, DISSCO_HASHMAP<m_xml_id_type, DynamicVariable *> *dvHash);
        
	/**
	 * This is phase-modulation. It basically does an inline 
	 * modulus 1 on a float value.
	 **/
	m_value_type pmod(m_value_type num);

	/** The per-partial Reverb, if any. Owned, and shared between copies of
	 *  this Partial: copies only happen while the Sound is being built, and
	 *  only the copy stored in the Sound renders, so sharing the filter
	 *  state is safe (and is what the copies did before, without freeing). **/
	std::shared_ptr<Reverb> reverbObj;

	/** The Spatializer, owned; every copy of the Partial gets its own clone. **/
	std::unique_ptr<Spatializer> spatializer_;

	/** Seed of the private random stream for render(), if any. **/
	std::optional<std::uint64_t> renderSeed_;

	/** Seed of the stream shared by the sound's partials, if any, and
	 *  which effects use this partial's own seed instead (see
	 *  setSoundRenderSeed and setOwnRandomNumbers). **/
	std::optional<std::uint64_t> soundRenderSeed_;
	bool ownRandomNumbers_[3] = {false, false, false};

};


//----------------------------------------------------------------------------//
#endif //__PARTIAL_H
