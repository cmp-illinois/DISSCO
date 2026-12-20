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

// Also compiled into the optional CUDA renderer (gpu/GpuSynth.cu).
#ifdef __CUDACC__
#define RENDER_RANDOM_HD __host__ __device__
#else
#define RENDER_RANDOM_HD
#endif

/**
*	A private random stream for one sound or partial render.
*
*	When a Score is given a render seed (Score::setRenderSeed), every sound
*	and partial gets a stream derived from that seed and its place in the
*	score: the same project and seed then give the same audio at any thread
*	count. Without one, unseeded() gives each sound a new seed.
*
*	CMOD composes with this generator too (CMOD/src/Random.cpp). DISSCO 3.0
*	no longer uses the C library's rand() or RAND_MAX: both differ between
*	macOS, Linux and Windows, so one project and seed gave a different piece
*	on each. -- Tony Chai, 2026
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

	/// The largest value next() returns, on every platform.
	static constexpr int maxValue = 2147483647;

	/// A seed that is different on every call and every run, for rendering
	/// without a render seed. Thread-safe.
	static std::uint64_t unseeded();

	/// The next value, uniform in [0, maxValue].
	RENDER_RANDOM_HD int next()
	{
		state_ += 0x9E3779B97F4A7C15ull;
		return static_cast<int>(mix(state_) >> 33); // 31 random bits
	}

	/// The next value, uniform in [0, 1): 53 random bits, as many as a double holds.
	RENDER_RANDOM_HD double nextDouble()
	{
		state_ += 0x9E3779B97F4A7C15ull;
		return static_cast<double>(mix(state_) >> 11) * (1.0 / 9007199254740992.0); // 2^-53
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
