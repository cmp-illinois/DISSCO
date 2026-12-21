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
#include <cstdint>
#include <cstring>
#include <vector>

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
	/// ExponentialInterpolatorIterator for steps 0 .. steps - 1. Its pow() is
	/// the C library's powf, which is not correctly rounded (and differs
	/// between its FMA and non-FMA builds), so the device cannot recompute
	/// it: the host computes exponentialPower() for each step into a table
	/// (shared by segments with the same steps and alpha) and the device
	/// does the rest.
	SEG_EXPONENTIAL = 2,
	/// Part of a linear segment, made by linearPieces(): the float whose key
	/// (floatKey) is table + (s - start) * steps at sample s.
	SEG_KEYS = 3,
};

/// One piece of a parameter stream, covering samples [start, start + count).
struct StreamSegment
{
	std::int64_t start;
	std::int64_t count;
	std::int64_t steps;
	int kind;
	float vFrom, vTo;
	std::int64_t table; // SEG_EXPONENTIAL: offset of its powf table (steps values); SEG_KEYS: first key
	float powAlpha; // SEG_EXPONENTIAL: powf(base, alpha)
};

/// A float's bits as an integer that grows with the value: +0 and -0 are 0,
/// the next float up is 1, the next one down is -1, and so on.
LASS_HD inline std::int64_t floatKey(float value)
{
#ifdef __CUDA_ARCH__
	const std::uint32_t bits = __float_as_uint(value);
#else
	std::uint32_t bits;
	std::memcpy(&bits, &value, sizeof bits);
#endif
	return (bits & 0x80000000u) ? -(std::int64_t) (bits & 0x7fffffffu) : (std::int64_t) bits;
}

/// The float with this key (0 gives +0).
LASS_HD inline float keyFloat(std::int64_t key)
{
	std::uint32_t bits = key >= 0 ? (std::uint32_t) key : 0x80000000u | (std::uint32_t) (-key);
#ifdef __CUDA_ARCH__
	return __uint_as_float(bits);
#else
	float value;
	std::memcpy(&value, &bits, sizeof value);
	return value;
#endif
}

/// The values of a linear segment as LinearInterpolatorIterator plays it
/// (vFrom, then value += delta, one addition after another), as pieces the
/// GPU can fill in parallel. Floats of one exponent are evenly spaced, by u,
/// and their keys are consecutive; while a value and the next stay among
/// them, adding delta always moves the key by the same q (delta / u rounded
/// to the nearest whole number; when that is exactly halfway, to the even
/// key, which stays even). So such a run is the keys k0, k0 + q, k0 + 2q, ...
/// (a SEG_KEYS piece). The additions that cross to another spacing are done
/// here one at a time and become one-value pieces. A delta of 0 holds
/// fl(vFrom + delta). Appends pieces for samples start .. start + count - 1;
/// returns false (and appends nothing) for a value that is not finite or
/// more than maxPieces pieces: then the caller keeps the serial segment.
/// -- Tony Chai, 2026
inline bool linearPieces(std::int64_t start, std::int64_t count, float vFrom, float delta,
                         std::vector<StreamSegment>& out, std::size_t maxPieces)
{
	std::vector<StreamSegment> pieces;
	auto add = [&](std::int64_t at, std::int64_t length, std::int64_t key, std::int64_t q) {
		StreamSegment seg{};
		seg.start = at;
		seg.count = length;
		seg.kind = SEG_KEYS;
		seg.table = key;
		seg.steps = q;
		pieces.push_back(seg);
	};
	auto addValue = [&](std::int64_t at, std::int64_t length, float value) {
		// A held value: -0 has its own bits, so it is a SEG_FILL.
		StreamSegment seg{};
		seg.start = at;
		seg.count = length;
		seg.kind = SEG_FILL;
		seg.vFrom = value;
		pieces.push_back(seg);
	};
	if (!std::isfinite(vFrom) || !std::isfinite(delta))
		return false;
	if (delta == 0) {
		addValue(start, 1, vFrom);
		if (count > 1)
			addValue(start + 1, count - 1, vFrom + delta);
		out.insert(out.end(), pieces.begin(), pieces.end());
		return true;
	}
	const std::int64_t tinyEnd = (std::int64_t) 1 << 24; // |key| below: spacing 2^-149
	float value = vFrom;
	std::int64_t k = 0;
	while (k < count) {
		if (!std::isfinite(value) || pieces.size() >= maxPieces)
			return false;
		if (k == 0 && value == 0 && std::signbit(value)) {
			addValue(start, 1, value); // -0, which keys can't hold
			value = value + delta;
			k++;
			continue;
		}
		const std::int64_t key = floatKey(value);
		const std::int64_t magnitude = key < 0 ? -key : key;
		const int exponent = (int) (magnitude >> 23);
		std::int64_t lo, hi;
		double u;
		if (magnitude < tinyEnd) {
			lo = -(tinyEnd - 1);
			hi = tinyEnd - 1;
			u = std::ldexp(1.0, -149);
		} else {
			const std::int64_t first = (std::int64_t) exponent << 23, last = first | 0x7fffff;
			lo = key > 0 ? first : -last;
			hi = key > 0 ? last : -first;
			u = std::ldexp(1.0, exponent - 150);
		}
		const double x = (double) delta / u; // exact: u is a power of 2
		const double below = std::floor(x);
		std::int64_t q = 0;
		bool steady = std::fabs(x) < 1.0e15;
		if (steady) {
			if (x - below == 0.5) {
				// Halfway: the even key wins, and stays even. From an odd key,
				// one addition first.
				q = (std::int64_t) below;
				if (q % 2 != 0)
					q += 1;
				steady = key % 2 == 0;
			} else {
				q = (std::int64_t) std::floor(x + 0.5);
			}
		}
		// How many more additions stay strictly inside this spacing (then
		// rounding to it is the float addition's own rounding).
		std::int64_t m = 0;
		if (steady) {
			if (q == 0) // delta is lost in the rounding: the value holds, unless it
			            // is at an edge, next to floats of another spacing
				m = key > lo && key < hi ? count : 0;
			else if (q > 0)
				m = (hi - 1 - key) / q;
			else
				m = (key - (lo + 1)) / -q;
			if (m < 0)
				m = 0;
		}
		const std::int64_t length = std::min<std::int64_t>(m + 1, count - k);
		add(start + k, length, key, q);
		if (k + length >= count)
			break;
		value = keyFloat(key + (length - 1) * q);
		value = value + delta; // the crossing, as the iterator adds it
		k += length;
	}
	out.insert(out.end(), pieces.begin(), pieces.end());
	return true;
}

/// A SEG_KEYS piece's value at sample s.
LASS_HD inline float keysValue(const StreamSegment& seg, std::int64_t s)
{
	return keyFloat(seg.table + (s - seg.start) * seg.steps);
}

// Bug fix: these three still repeated the iterator as it was before its
// segments began exactly at their start value, so exponential envelopes came
// out one step ahead on the GPU. They match it again, and LASS.Envelopes
// compares them with the iterator on every machine, with or without a GPU.
// -- Tony Chai, 2026

/// ExponentialInterpolatorIterator's value from its two powf results.
LASS_HD inline float exponentialValue(float vFrom, float vTo, float powI, float powAlpha)
{
	return vFrom + (vTo - vFrom) * ((1 - powI) / (1 - powAlpha));
}

/// The iterator's alpha for a segment.
LASS_HD inline float exponentialAlpha(float vFrom, float vTo)
{
	return vFrom > vTo ? -3.0f : 3.0f;
}

/// The iterator's powf for one step of a segment (host only, see
/// SEG_EXPONENTIAL). exponentialPower(1, 1, alpha) is powAlpha.
inline float exponentialPower(std::int64_t step, std::int64_t steps, float alpha)
{
	const float I = static_cast<float>(step) / static_cast<float>(steps);
	const float base = 2.718282f;
	return std::pow(base, I * alpha);
}

/// pmod from Partial.cpp, on the same float.
LASS_HD inline float pmod(float num)
{
	while (num > 1.0)
		num -= 1.0;
	return num;
}

/// pmod(carrier + step) for a carrier and a step of at most 1 (every step of a
/// frequency up to the sampling rate): then one turn at most is taken off,
/// and t - 1.0f is (float) (t - 1.0), since both round the exact difference
/// once. A carrier phase is a long chain of these, so the fewest operations
/// in a row count. -- Tony Chai, 2026
LASS_HD inline float carrierStep(float carrier, float step)
{
	const float t = carrier + step;
	return t - (t > 1.0f ? 1.0f : 0.0f);
}

/// sin and cos of 2 pi k / 256 for k = -32 .. 32, each as a float pair
/// (hi + lo, about 48 bits), rows {sin hi, sin lo, cos hi, cos lo}. Made
/// from 60-digit values. -- Tony Chai, 2026
#define LASS_SIN_TABLE \
	{ \
		{-0x1.6a09e60000000p-1f, -0x1.9fcef40000000p-27f, 0x1.6a09e60000000p-1f, 0x1.9fcef40000000p-27f}, \
		{-0x1.610b760000000p-1f, 0x1.5c5a640000000p-26f, 0x1.72d0840000000p-1f, -0x1.02000e0000000p-26f}, \
		{-0x1.57d6940000000p-1f, 0x1.6e626c0000000p-26f, 0x1.7b5df20000000p-1f, 0x1.3557d80000000p-28f}, \
		{-0x1.4e6cac0000000p-1f, 0x1.0706860000000p-27f, 0x1.83b0e00000000p-1f, 0x1.7ff2ee0000000p-26f}, \
		{-0x1.44cf320000000p-1f, -0x1.4247760000000p-27f, 0x1.8bc8060000000p-1f, 0x1.62a2e80000000p-26f}, \
		{-0x1.3affa20000000p-1f, -0x1.240a180000000p-26f, 0x1.93a2240000000p-1f, 0x1.324c800000000p-26f}, \
		{-0x1.30ff800000000p-1f, 0x1.8f47e60000000p-28f, 0x1.9b3e040000000p-1f, 0x1.fce1d00000000p-27f}, \
		{-0x1.26d0540000000p-1f, -0x1.9ba25c0000000p-26f, 0x1.a29a7a0000000p-1f, 0x1.189e080000000p-31f}, \
		{-0x1.1c73b40000000p-1f, 0x1.9465ce0000000p-27f, 0x1.a9b6620000000p-1f, 0x1.21d4340000000p-26f}, \
		{-0x1.11eb360000000p-1f, 0x1.7c969c0000000p-26f, 0x1.b090a60000000p-1f, -0x1.fabf800000000p-27f}, \
		{-0x1.07387a0000000p-1f, 0x1.b740040000000p-27f, 0x1.b728340000000p-1f, 0x1.465b900000000p-27f}, \
		{-0x1.f8ba4e0000000p-2f, 0x1.01d9520000000p-28f, 0x1.bd7c0a0000000p-1f, 0x1.8df2a60000000p-26f}, \
		{-0x1.e2b5d40000000p-2f, 0x1.fe42720000000p-28f, 0x1.c38b300000000p-1f, -0x1.cfe84a0000000p-26f}, \
		{-0x1.cc66ea0000000p-2f, 0x1.b38ee80000000p-28f, 0x1.c954b20000000p-1f, 0x1.3411f40000000p-29f}, \
		{-0x1.b5d1000000000p-2f, -0x1.3c2b980000000p-27f, 0x1.ced7b00000000p-1f, -0x1.7867120000000p-26f}, \
		{-0x1.9ef7940000000p-2f, -0x1.d476c60000000p-29f, 0x1.d4134e0000000p-1f, -0x1.d646d80000000p-26f}, \
		{-0x1.87de2a0000000p-2f, -0x1.abaa580000000p-28f, 0x1.d906bc0000000p-1f, 0x1.e651a80000000p-26f}, \
		{-0x1.7088540000000p-2f, 0x1.e0b74c0000000p-27f, 0x1.ddb13c0000000p-1f, -0x1.2667b80000000p-26f}, \
		{-0x1.58f9a80000000p-2f, 0x1.4a9c040000000p-27f, 0x1.e212100000000p-1f, 0x1.3da1ba0000000p-27f}, \
		{-0x1.4135ca0000000p-2f, 0x1.7d13400000000p-27f, 0x1.e6288e0000000p-1f, 0x1.891c220000000p-26f}, \
		{-0x1.2940620000000p-2f, -0x1.dab3e00000000p-27f, 0x1.e9f4160000000p-1f, -0x1.273a440000000p-26f}, \
		{-0x1.111d260000000p-2f, -0x1.58fb3c0000000p-29f, 0x1.ed740e0000000p-1f, 0x1.da12580000000p-27f}, \
		{-0x1.f19f980000000p-3f, 0x1.37a83a0000000p-29f, 0x1.f0a7f00000000p-1f, -0x1.1b73ca0000000p-27f}, \
		{-0x1.c0b8260000000p-3f, -0x1.4fc9ec0000000p-28f, 0x1.f38f3a0000000p-1f, 0x1.8c9cb20000000p-26f}, \
		{-0x1.8f8b840000000p-3f, 0x1.cb2cfa0000000p-30f, 0x1.f6297c0000000p-1f, 0x1.feeb960000000p-26f}, \
		{-0x1.5e21440000000p-3f, -0x1.22cff20000000p-29f, 0x1.f876500000000p-1f, -0x1.63ad160000000p-27f}, \
		{-0x1.2c81060000000p-3f, -0x1.d1cc280000000p-28f, 0x1.fa75580000000p-1f, -0x1.eeb5d20000000p-30f}, \
		{-0x1.f564e60000000p-4f, 0x1.2ad19e0000000p-29f, 0x1.fc26480000000p-1f, -0x1.e3cc060000000p-26f}, \
		{-0x1.917a6c0000000p-4f, 0x1.eb25ea0000000p-31f, 0x1.fd88da0000000p-1f, 0x1.e892920000000p-28f}, \
		{-0x1.2d520a0000000p-4f, 0x1.a63cc20000000p-29f, 0x1.fe9cda0000000p-1f, 0x1.a031080000000p-26f}, \
		{-0x1.91f6600000000p-5f, 0x1.de44fe0000000p-30f, 0x1.ff621e0000000p-1f, 0x1.bcb6be0000000p-28f}, \
		{-0x1.9215600000000p-6f, 0x1.0b93300000000p-31f, 0x1.ffd8860000000p-1f, 0x1.099a1a0000000p-30f}, \
		{0.0f, 0.0f, 0x1.0000000000000p+0f, 0.0f}, \
		{0x1.9215600000000p-6f, -0x1.0b93300000000p-31f, 0x1.ffd8860000000p-1f, 0x1.099a1a0000000p-30f}, \
		{0x1.91f6600000000p-5f, -0x1.de44fe0000000p-30f, 0x1.ff621e0000000p-1f, 0x1.bcb6be0000000p-28f}, \
		{0x1.2d520a0000000p-4f, -0x1.a63cc20000000p-29f, 0x1.fe9cda0000000p-1f, 0x1.a031080000000p-26f}, \
		{0x1.917a6c0000000p-4f, -0x1.eb25ea0000000p-31f, 0x1.fd88da0000000p-1f, 0x1.e892920000000p-28f}, \
		{0x1.f564e60000000p-4f, -0x1.2ad19e0000000p-29f, 0x1.fc26480000000p-1f, -0x1.e3cc060000000p-26f}, \
		{0x1.2c81060000000p-3f, 0x1.d1cc280000000p-28f, 0x1.fa75580000000p-1f, -0x1.eeb5d20000000p-30f}, \
		{0x1.5e21440000000p-3f, 0x1.22cff20000000p-29f, 0x1.f876500000000p-1f, -0x1.63ad160000000p-27f}, \
		{0x1.8f8b840000000p-3f, -0x1.cb2cfa0000000p-30f, 0x1.f6297c0000000p-1f, 0x1.feeb960000000p-26f}, \
		{0x1.c0b8260000000p-3f, 0x1.4fc9ec0000000p-28f, 0x1.f38f3a0000000p-1f, 0x1.8c9cb20000000p-26f}, \
		{0x1.f19f980000000p-3f, -0x1.37a83a0000000p-29f, 0x1.f0a7f00000000p-1f, -0x1.1b73ca0000000p-27f}, \
		{0x1.111d260000000p-2f, 0x1.58fb3c0000000p-29f, 0x1.ed740e0000000p-1f, 0x1.da12580000000p-27f}, \
		{0x1.2940620000000p-2f, 0x1.dab3e00000000p-27f, 0x1.e9f4160000000p-1f, -0x1.273a440000000p-26f}, \
		{0x1.4135ca0000000p-2f, -0x1.7d13400000000p-27f, 0x1.e6288e0000000p-1f, 0x1.891c220000000p-26f}, \
		{0x1.58f9a80000000p-2f, -0x1.4a9c040000000p-27f, 0x1.e212100000000p-1f, 0x1.3da1ba0000000p-27f}, \
		{0x1.7088540000000p-2f, -0x1.e0b74c0000000p-27f, 0x1.ddb13c0000000p-1f, -0x1.2667b80000000p-26f}, \
		{0x1.87de2a0000000p-2f, 0x1.abaa580000000p-28f, 0x1.d906bc0000000p-1f, 0x1.e651a80000000p-26f}, \
		{0x1.9ef7940000000p-2f, 0x1.d476c60000000p-29f, 0x1.d4134e0000000p-1f, -0x1.d646d80000000p-26f}, \
		{0x1.b5d1000000000p-2f, 0x1.3c2b980000000p-27f, 0x1.ced7b00000000p-1f, -0x1.7867120000000p-26f}, \
		{0x1.cc66ea0000000p-2f, -0x1.b38ee80000000p-28f, 0x1.c954b20000000p-1f, 0x1.3411f40000000p-29f}, \
		{0x1.e2b5d40000000p-2f, -0x1.fe42720000000p-28f, 0x1.c38b300000000p-1f, -0x1.cfe84a0000000p-26f}, \
		{0x1.f8ba4e0000000p-2f, -0x1.01d9520000000p-28f, 0x1.bd7c0a0000000p-1f, 0x1.8df2a60000000p-26f}, \
		{0x1.07387a0000000p-1f, -0x1.b740040000000p-27f, 0x1.b728340000000p-1f, 0x1.465b900000000p-27f}, \
		{0x1.11eb360000000p-1f, -0x1.7c969c0000000p-26f, 0x1.b090a60000000p-1f, -0x1.fabf800000000p-27f}, \
		{0x1.1c73b40000000p-1f, -0x1.9465ce0000000p-27f, 0x1.a9b6620000000p-1f, 0x1.21d4340000000p-26f}, \
		{0x1.26d0540000000p-1f, 0x1.9ba25c0000000p-26f, 0x1.a29a7a0000000p-1f, 0x1.189e080000000p-31f}, \
		{0x1.30ff800000000p-1f, -0x1.8f47e60000000p-28f, 0x1.9b3e040000000p-1f, 0x1.fce1d00000000p-27f}, \
		{0x1.3affa20000000p-1f, 0x1.240a180000000p-26f, 0x1.93a2240000000p-1f, 0x1.324c800000000p-26f}, \
		{0x1.44cf320000000p-1f, 0x1.4247760000000p-27f, 0x1.8bc8060000000p-1f, 0x1.62a2e80000000p-26f}, \
		{0x1.4e6cac0000000p-1f, -0x1.0706860000000p-27f, 0x1.83b0e00000000p-1f, 0x1.7ff2ee0000000p-26f}, \
		{0x1.57d6940000000p-1f, -0x1.6e626c0000000p-26f, 0x1.7b5df20000000p-1f, 0x1.3557d80000000p-28f}, \
		{0x1.610b760000000p-1f, -0x1.5c5a640000000p-26f, 0x1.72d0840000000p-1f, -0x1.02000e0000000p-26f}, \
		{0x1.6a09e60000000p-1f, 0x1.9fcef40000000p-27f, 0x1.6a09e60000000p-1f, 0x1.9fcef40000000p-27f} \
	}
/// 2 pi as hi + lo.
constexpr float kTwoPiHi = 0x1.921fb60000000p+2f, kTwoPiLo = -0x1.777a5c0000000p-23f;

/// A float pair hi + lo holding a value to about 48 bits.
struct FloatPair
{
	float hi, lo;
};

/// a + b exactly (Knuth's two-sum).
LASS_HD inline FloatPair twoSum(float a, float b)
{
	const float s = a + b;
	const float bb = s - a;
	const float e = (a - (s - bb)) + (b - bb);
	return {s, e};
}

/// a * b exactly (the fused multiply-add gives the rounding error).
LASS_HD inline FloatPair twoProduct(float a, float b)
{
	const float p = a * b;
	return {p, fmaf(a, b, -p)};
}

/// (float) (a * sin(2.0 * M_PI * x)), the form Partial::render's sines take,
/// from float arithmetic: false when it can't be sure of the result, and
/// then the caller computes it in doubles.
///
/// x = whole turns + q quarter turns + k / 256 + d, all exactly (|d| <= 1/512),
/// so sin(2 pi x) = A cos(2 pi d) + B sin(2 pi d) for A, B from the table, and
/// the short series for d are enough. The pair computed is within
/// |a| 2^-41.7 of a sin(2 pi x) (mostly the rounding of the theta^3/6 term and
/// of the low-part sum); the doubles are within |a| 2^-47 for |x| < 4 (their
/// sin() is within 2 ulp, and 2.0 * M_PI * x is rounded). So when the pair is
/// more than |a| 2^-38 from where float rounding changes, the true value, the
/// doubles and the pair all round to the same float: the pair's. For
/// |x| < 1/512 both are close relative to the value (the pair within 2^-37.3,
/// the doubles 2^-50), so there the margin is |value| 2^-34. Checked on the
/// GPU for every float x in (-2, 2) at six amplitudes.
/// -- Tony Chai, 2026
LASS_HD inline bool scaledSinFloat(float a, float x, const float (*table)[4], float& result)
{
	const float absX = fabsf(x), absA = fabsf(a);
	if (!(absX < 4.0f) || !(absA < 1.0e30f) || (absA != 0.0f && absA < 1.0e-30f))
		return false;
	if (absX == 0.0f) {
		result = a * x; // sin(+-0) is +-0 exactly
		return true;
	}
	const float r = x - rintf(x);         // [-1/2, 1/2]
	const float q4 = rintf(r * 4.0f);
	const float t = r - q4 * 0.25f;       // [-1/8, 1/8]
	const float k = rintf(t * 256.0f);
	const float d = t - k * 0.00390625f;  // [-1/512, 1/512]
	const int q = ((int) q4) & 3;
	const float* row = table[(int) k + 32];
	// sin(phi + theta + q pi/2) with phi = 2 pi k / 256, theta = 2 pi d.
	float ah, al, bh, bl;
	if (q == 0) {
		ah = row[0]; al = row[1]; bh = row[2]; bl = row[3];
	} else if (q == 1) {
		ah = row[2]; al = row[3]; bh = -row[0]; bl = -row[1];
	} else if (q == 2) {
		ah = -row[0]; al = -row[1]; bh = -row[2]; bl = -row[3];
	} else {
		ah = -row[2]; al = -row[3]; bh = row[0]; bl = row[1];
	}
	FloatPair theta = twoProduct(d, kTwoPiHi);
	const float thetaLo = d * kTwoPiLo;
	theta.lo += thetaLo;
	const float t2 = theta.hi * theta.hi;
	// sin(theta) - theta = -theta^3/6 + theta^5/120 (under 3.2e-7).
	const float sinTailInner = t2 * (1.0f / 120.0f) + (-1.0f / 6.0f);
	const float sinTailOuter = theta.hi * t2;
	const float sinTail = sinTailOuter * sinTailInner;
	const float sinLo = theta.lo + sinTail;
	// cos(theta) - 1 = -theta^2/2 + theta^4/24 (under 7.6e-5).
	FloatPair square = twoProduct(theta.hi, theta.hi);
	const float cross = 2.0f * theta.hi * theta.lo;
	square.lo += cross;
	const float fourth = t2 * t2 * (1.0f / 24.0f);
	const float cosHi = -0.5f * square.hi;
	const float cosLo = -0.5f * square.lo + fourth;
	// A (cos(theta) - 1) and B sin(theta).
	FloatPair p1 = twoProduct(ah, cosHi);
	const float p1a = ah * cosLo, p1b = al * cosHi;
	p1.lo += p1a + p1b;
	FloatPair p2 = twoProduct(bh, theta.hi);
	const float p2a = bh * sinLo, p2b = bl * theta.hi;
	p2.lo += p2a + p2b;
	// A + B sin(theta) + A (cos(theta) - 1).
	const FloatPair s1 = twoSum(ah, p2.hi);
	const FloatPair s2 = twoSum(s1.hi, p1.hi);
	const float lo = (((s1.lo + s2.lo) + al) + p1.lo) + p2.lo;
	const FloatPair sine = twoSum(s2.hi, lo);
	if (absA == 0.0f) {
		// 0 * sin: the sign of zero is the sine's, sure away from its zeros.
		if (!(fabsf(sine.hi) > 0x1p-20f))
			return false;
		result = a * sine.hi;
		return true;
	}
	FloatPair product = twoProduct(a, sine.hi);
	const float productLo = a * sine.lo;
	product.lo += productLo;
	const FloatPair value = twoSum(product.hi, product.lo);
	const float m = fabsf(value.hi);
	if (!(m >= 0x1p-100f) || !(m < 0x1p+120f))
		return false;
	// Half the distance to the float above and below (below is half as far
	// when m is a power of 2).
	std::uint32_t bits;
#ifdef __CUDA_ARCH__
	bits = __float_as_uint(m);
#else
	std::memcpy(&bits, &m, sizeof bits);
#endif
	const std::uint32_t exponent = bits >> 23;
	std::uint32_t halfBits = (exponent - 24) << 23;
	float halfUp, halfDown;
#ifdef __CUDA_ARCH__
	halfUp = __uint_as_float(halfBits);
#else
	std::memcpy(&halfUp, &halfBits, sizeof halfUp);
#endif
	halfDown = (bits & 0x7fffffu) == 0 ? halfUp * 0.5f : halfUp;
	const float outward = value.hi > 0.0f ? value.lo : -value.lo;
	const float room = outward >= 0.0f ? halfUp - outward : halfDown + outward;
	const float margin = absX < 0x1p-9f ? m * 0x1p-34f : absA * 0x1p-38f;
	if (!(room > margin))
		return false;
	result = value.hi;
	return true;
}

#ifdef __CUDACC__
static __device__ const float kDeviceSinTable[65][4] = LASS_SIN_TABLE;
#endif

/// (float) (a * sin(2.0 * M_PI * x)); on the GPU from floats when that is
/// sure to give the same float (scaledSinFloat), which is much faster there.
LASS_HD inline float scaledSin(float a, float x)
{
#ifdef __CUDA_ARCH__
	float result;
	if (scaledSinFloat(a, x, kDeviceSinTable, result))
		return result;
#endif
	return (float) (a * sin(2.0 * M_PI * x));
}

/// Per-sample synthesis inputs for one partial at one sample.
struct SampleInputs
{
	float loudness, waveShape;
	float tremoloAmp, tremoloPhase;     // phase before this sample's step
	float ringModAmp, ringModPhase;     // phase before this sample's step
	// False when the amplitude is constant 0 and the phase was not computed
	// (it is 0 then): the term is +-0, which leaves 1.0 + tremolo and
	// (1.0 - ringModAmp) + rm exactly 1.0, so its sine is skipped.
	bool tremolo = true, ringMod = true;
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
                                     float vibratoPhase, float freqtransient);

/// sampleFrequency with sin(2.0 * M_PI * vibratoPhase) already computed: the
/// partials of a sound whose vibrato phases are the same share it.
LASS_HD inline float sampleFrequencyWithSin(float frequency, float freqEnv,
                                            float detuning, float vibratoAmp,
                                            double vibratoSin, float freqtransient)
{
	float vibrato = (float) (vibratoAmp * vibratoSin);
	float f = frequency * freqEnv * detuning;
	f = (float) (f * (1.0 + vibrato));
	f += f * freqtransient;
	return f;
}

LASS_HD inline float sampleFrequency(float frequency, float freqEnv,
                                     float detuning, float vibratoAmp,
                                     float vibratoPhase, float freqtransient)
{
	return sampleFrequencyWithSin(frequency, freqEnv, detuning, vibratoAmp,
	                              sin(2.0 * M_PI * vibratoPhase), freqtransient);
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
	LASS_HD float step(std::int64_t s, std::int64_t numSamplesToRender, float widthNow, float transAmp,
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
	float tremolo = in.tremolo ? scaledSin(in.tremoloAmp, in.tremoloPhase) : 0.0f;
	float amp = (float) (in.loudness * in.waveShape * (1.0 + tremolo));
	amp = amp + in.amptransient * amp;
	float rm = in.ringMod ? scaledSin(in.ringModAmp, in.ringModPhase) : 0.0f;
	amp = (float) (amp * ((1.0 - in.ringModAmp) + rm));

	float phase = in.carrierPhase + in.phaseOffset;
	if (in.phaseModDepth != 0.0)
		phase = (float) (phase + in.phaseModDepth * sin(2.0 * M_PI * in.phaseModPhase));

	// The track stores the amplitude's size, as Partial::render's does: ring
	// modulation makes it negative half the time.
	amplitude = fabsf(amp);
	if (in.randomWave)
		sample = (float) (amp * 2 * ((((double) in.randomDraw) / in.randMax) - 0.5));
	else
		sample = scaledSin(amp, phase);
}

} // namespace lass_gpu

#endif //__LASS_GPU_STREAM_MODEL_H
