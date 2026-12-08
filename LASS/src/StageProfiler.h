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
//	StageProfiler.h
//
//	Opt-in timing of the render's stages. Set DISSCO_PROFILE=1 to print a
//	summary when cmod finishes, or DISSCO_PROFILE=<file>.json to also write
//	it as JSON. Unset, each timed scope costs one cached flag check, and
//	profiling never changes what is rendered: it only reads clocks.
//
//	Stages that run on the render threads (loudness, partial synthesis, ...)
//	are summed over all threads, so with several threads they can add up to
//	more than the wall time.
//
//	Adapted from DISSCO 2.1 viskores-restructure aed354c.
//
//----------------------------------------------------------------------------//

#ifndef __STAGE_PROFILER_H
#define __STAGE_PROFILER_H

#include <chrono>

namespace StageProfiler {

/// The timed stages, in report order.
enum Stage : int
{
	COMPOSE = 0,      // CMOD building the piece (includes waits for a free slot)
	LOUDNESS,         // Loudness::calculate, per sound
	PARTIALS,         // rendering and mixing a sound's partials (CPU or GPU)
	SOUND_FILTER,
	SOUND_REVERB,
	SOUND_SPATIALIZE,
	SCORE_MIX,        // mixing rendered sounds into the score
	FINISH_RENDERING, // after composing: waiting for the last sounds
	SCORE_REVERB,
	CLIPPING,
	WRITE_FILE,
	STAGE_COUNT
};

/// True when DISSCO_PROFILE is set (read once).
bool enabled();

/// Adds one timed interval to a stage. Thread-safe.
void add(Stage stage, std::chrono::steady_clock::duration elapsed);

/// Prints the summary (and writes the JSON file, if asked for). Does
/// nothing when profiling is off.
void report();

/// Times the enclosing scope as `stage` when profiling is on.
class Scope
{
public:
	explicit Scope(Stage stage)
	    : stage_(stage), on_(enabled()),
	      start_(on_ ? std::chrono::steady_clock::now()
	                 : std::chrono::steady_clock::time_point())
	{
	}
	~Scope() { stop(); }

	/// Ends the interval early (later calls and the destructor do nothing).
	void stop()
	{
		if (on_)
			add(stage_, std::chrono::steady_clock::now() - start_);
		on_ = false;
	}
	Scope(const Scope&) = delete;
	Scope& operator=(const Scope&) = delete;

private:
	Stage stage_;
	bool on_;
	std::chrono::steady_clock::time_point start_;
};

} // namespace StageProfiler

#endif //__STAGE_PROFILER_H
