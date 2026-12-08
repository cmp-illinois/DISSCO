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
//	RenderRandom.h
//
//----------------------------------------------------------------------------//

#ifndef __RENDER_RANDOM_H
#define __RENDER_RANDOM_H

#include <cstdint>
#include <cstdlib>

// Also compiled into the optional CUDA renderer (gpu/GpuSynth.cu).
#ifdef __CUDACC__
#define RENDER_RANDOM_HD __host__ __device__
#else
#define RENDER_RANDOM_HD
#endif

/**
*	A private random stream for one sound or partial render.
*
*	Rendering normally draws from the C library's global rand()/random()
*	stream and reseeds it with srand(time(0)). That stream is also the one
*	CMOD composes the piece with, and render threads run while CMOD is still
*	composing (Score::add only blocks once 200 sounds are waiting). So renders
*	changed the piece's own random choices depending on timing and the clock,
*	and detune and transient values were seeded from the clock.
*
*	When a Score is given a render seed (Score::setRenderSeed), every sound
*	and partial instead gets a stream derived from that seed and its place in
*	the score, and never touches the global stream: the same project and seed
*	then give the same audio at any thread count.
*
*	next() returns an int in [0, RAND_MAX], like std::rand(), so callers keep
*	their existing "/ RAND_MAX" scaling. The values depend on RAND_MAX, which
*	differs between C libraries.
*
*	The generator is SplitMix64; derive() is its mixing function. Both are
*	fully specified, so streams do not depend on the standard library.
*	Adapted from DISSCO 2.1 viskores-restructure 831c764, which used a
*	per-partial minstd stream.
**/
class RenderRandom
{
public:
	RENDER_RANDOM_HD explicit RenderRandom(std::uint64_t seed) : state_(seed) {}

	/// A seed for child `index` of a stream seeded with `parent`.
	RENDER_RANDOM_HD static std::uint64_t derive(std::uint64_t parent, std::uint64_t index)
	{
		return mix(parent ^ mix(index + 0x9E3779B97F4A7C15ull));
	}

	/// The next value, uniform in [0, RAND_MAX].
	RENDER_RANDOM_HD int next()
	{
		state_ += 0x9E3779B97F4A7C15ull;
		const std::uint64_t bits = mix(state_) >> 33; // 31 random bits
		return static_cast<int>(bits % (static_cast<std::uint64_t>(RAND_MAX) + 1));
	}

private:
	RENDER_RANDOM_HD static std::uint64_t mix(std::uint64_t z)
	{
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		return z ^ (z >> 31);
	}

	std::uint64_t state_;
};

#endif //__RENDER_RANDOM_H
