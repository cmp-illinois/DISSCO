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
//	GpuFastSound.cpp
//
//----------------------------------------------------------------------------//

#include "GpuFastSound.h"
#include "GpuSynth.h"

#include "Constant.h"
#include "Envelope.h"
#include "MultiTrack.h"
#include "Partial.h"
#include "Sound.h"
#include "SoundSample.h"
#include "Track.h"
#include "RenderRandom.h"
#include "SampledVariable.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <typeinfo>
#include <utility>

namespace lass_gpu {
namespace {

bool isConstantZero(DynamicVariable& dv)
{
	Constant* c = dynamic_cast<Constant*>(&dv);
	return c && c->getValue() == 0;
}

bool isConstantPositive(DynamicVariable& dv)
{
	Constant* c = dynamic_cast<Constant*>(&dv);
	return c && std::isfinite(c->getValue()) && c->getValue() > 0;
}

// Why this partial cannot be rendered on the GPU, or nullptr if it can.
const char* ineligibility(Partial& partial)
{
	// Transients and random waves draw from the partial's private stream,
	// which the GPU reproduces; the shared global stream it cannot.
	if (!partial.getRenderSeed())
		return "shared random stream";
	if (partial.hasReverb())
		return "partial reverb";
	if (!partial.hasDefaultSpatializer())
		return "partial pan";
	return nullptr;
}

// The interpolator sequence an EnvelopeIterator walks, as segments.
// An interpolator shorter than one sample (no steps) gives its first value
// once, as its iterator does.
//
// An exponential segment's powf values go into job.hostValues, once per
// distinct (steps, alpha): the partials of a sound mostly share them.
using PowTableKey = std::pair<std::int64_t, float>;

std::int64_t powTable(const Envelope::IteratorSegment& in, float alpha, SoundJob& job,
              std::map<PowTableKey, std::int64_t>& tables)
{
	PowTableKey key{in.steps, alpha};
	auto found = tables.find(key);
	if (found != tables.end())
		return found->second;
	std::int64_t offset = (std::int64_t) job.hostValues.size();
	for (std::int64_t step = 0; step < in.steps; step++)
		job.hostValues.push_back(exponentialPower(step, in.steps, alpha));
	tables.emplace(key, offset);
	return offset;
}

bool segmentsFromEnvelope(Envelope& envelope, std::vector<StreamSegment>& out, std::int64_t& total,
                          SoundJob& job, std::map<PowTableKey, std::int64_t>& tables)
{
	std::vector<Envelope::IteratorSegment> list;
	if (!envelope.iteratorSegments(list))
		return false;
	out.clear();
	std::int64_t start = 0;
	for (const Envelope::IteratorSegment& in : list) {
		StreamSegment seg{};
		seg.start = start;
		seg.steps = in.steps;
		seg.vFrom = in.vFrom;
		seg.vTo = in.vTo;
		if (in.steps > 0) {
			seg.count = in.steps;
			if (in.type == EXPONENTIAL) {
				seg.kind = SEG_EXPONENTIAL;
				float alpha = exponentialAlpha(in.vFrom, in.vTo);
				seg.powAlpha = exponentialPower(1, 1, alpha);
				seg.table = powTable(in, alpha, job, tables);
			} else {
				seg.kind = SEG_LINEAR;
				// As pieces the GPU fills in parallel (the same values), if
				// that takes few of them.
				const float delta = (in.vTo - in.vFrom) / ((float) in.steps);
				if (linearPieces(start, in.steps, in.vFrom, delta, out, 4096)) {
					start += in.steps;
					continue;
				}
			}
		} else {
			seg.kind = SEG_FILL;
			seg.count = 1;
		}
		out.push_back(seg);
		start += seg.count;
	}
	total = start;
	return total > 0;
}

// The job's dense streams by content: the partials of a sound mostly share
// their envelopes, and a stream with the same segments (or values) as one
// already in the job uses that one, so it is computed and read only once.
class StreamCache
{
public:
	// The index of a stream in job.dense whose segments are `segments` (and
	// emit `total` samples), or -1.
	int findSegments(const SoundJob& job, const std::vector<StreamSegment>& segments,
	                 std::int64_t total) const
	{
		auto range = bySegments_.equal_range(hashSegments(segments, total));
		for (auto it = range.first; it != range.second; ++it) {
			const DenseStream& stream = job.dense[it->second];
			if (stream.hostOffset < 0 && stream.total == total &&
			    stream.segmentEnd - stream.segmentBegin == (int) segments.size() &&
			    std::equal(segments.begin(), segments.end(),
			               job.segments.begin() + stream.segmentBegin, sameSegment))
				return it->second;
		}
		return -1;
	}
	void addSegments(const std::vector<StreamSegment>& segments, std::int64_t total, int index)
	{
		bySegments_.emplace(hashSegments(segments, total), index);
	}
	// The same for a stream of n values in job.hostValues.
	int findValues(const SoundJob& job, const float* values, std::int64_t n) const
	{
		auto range = byValues_.equal_range(hashValues(values, n));
		for (auto it = range.first; it != range.second; ++it) {
			const DenseStream& stream = job.dense[it->second];
			if (stream.hostOffset >= 0 &&
			    std::memcmp(job.hostValues.data() + stream.hostOffset, values,
			                n * sizeof(float)) == 0)
				return it->second;
		}
		return -1;
	}
	void addValues(const float* values, std::int64_t n, int index)
	{
		byValues_.emplace(hashValues(values, n), index);
	}

private:
	static bool sameBits(float a, float b)
	{
		return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
	}
	static bool sameSegment(const StreamSegment& a, const StreamSegment& b)
	{
		return a.start == b.start && a.count == b.count && a.steps == b.steps &&
		       a.kind == b.kind && sameBits(a.vFrom, b.vFrom) && sameBits(a.vTo, b.vTo) &&
		       a.table == b.table && sameBits(a.powAlpha, b.powAlpha);
	}
	static void mix(std::uint64_t& hash, std::uint64_t value)
	{
		hash = (hash ^ value) * 1099511628211ULL; // FNV-1a
	}
	static std::uint64_t hashSegments(const std::vector<StreamSegment>& segments,
	                                  std::int64_t total)
	{
		std::uint64_t hash = 14695981039346656037ULL;
		mix(hash, (std::uint64_t) total);
		for (const StreamSegment& seg : segments) {
			mix(hash, (std::uint64_t) seg.start);
			mix(hash, (std::uint64_t) seg.count);
			mix(hash, (std::uint64_t) seg.kind);
			mix(hash, std::bit_cast<std::uint32_t>(seg.vFrom));
			mix(hash, std::bit_cast<std::uint32_t>(seg.vTo));
		}
		return hash;
	}
	static std::uint64_t hashValues(const float* values, std::int64_t n)
	{
		std::uint64_t hash = 14695981039346656037ULL;
		for (std::int64_t s = 0; s < n; s++) mix(hash, std::bit_cast<std::uint32_t>(values[s]));
		return hash;
	}
	std::multimap<std::uint64_t, int> bySegments_, byValues_;
};

// Adds one parameter stream to the job.
StreamRef addStream(DynamicVariable& dv, std::int64_t n, SoundJob& job, std::vector<float>& scratch,
                    std::map<PowTableKey, std::int64_t>& tables, StreamCache& cache)
{
	if (Constant* c = dynamic_cast<Constant*>(&dv))
		return StreamRef{-1, c->getValue()};

	// A sampled variable whose entries all hold one value v gives v at every
	// sample: its iterator only adds (v - v) / steps, which is 0. Not for -0
	// (adding +0 makes it +0) or a value that is not finite: those are
	// iterated below. This saves iterating, say, a loudness of every partial.
	if (SampledVariable* sampled = dynamic_cast<SampledVariable*>(&dv)) {
		if (sampled->runCount() == 1 && sampled->entryCount() >= 2) {
			const float v = sampled->runs()[0].value;
			if (std::isfinite(v) && !(v == 0 && std::signbit(v)))
				return StreamRef{-1, v};
		}
	}

	if (Envelope* envelope = dynamic_cast<Envelope*>(&dv)) {
		std::vector<StreamSegment> segments;
		std::int64_t total = 0;
		const size_t hostValuesBefore = job.hostValues.size();
		std::map<PowTableKey, std::int64_t> tablesBefore = tables;
		if (segmentsFromEnvelope(*envelope, segments, total, job, tables)) {
			// Any powf table it added is the known stream's own (tables are
			// shared by steps and alpha), so there is nothing to drop.
			int known = cache.findSegments(job, segments, total);
			if (known >= 0)
				return StreamRef{known, 0};
			cache.addSegments(segments, total, (int) job.dense.size());
			DenseStream stream{};
			stream.segmentBegin = (int) job.segments.size();
			stream.total = total;
			stream.hostOffset = -1;
			int index = (int) job.dense.size();
			for (const StreamSegment& seg : segments) {
				job.segments.push_back(seg);
				job.segmentStream.push_back(index);
			}
			stream.segmentEnd = (int) job.segments.size();
			job.dense.push_back(stream);
			return StreamRef{index, 0};
		}
		// Not convertible after all: drop any tables it added.
		job.hostValues.resize(hostValuesBefore);
		tables = std::move(tablesBefore);
	}

	// Anything else: iterate it here, exactly as Partial::render would.
	scratch.resize(n);
	Iterator<m_value_type> it = dv.valueIterator();
	for (std::int64_t s = 0; s < n; s++)
		scratch[s] = it.next();

	// Count runs of identical bits; a single run is a constant.
	std::vector<StreamSegment> runs;
	std::int64_t runStart = 0;
	for (std::int64_t s = 1; s <= n; s++) {
		if (s == n || std::bit_cast<std::uint32_t>(scratch[s]) !=
		                  std::bit_cast<std::uint32_t>(scratch[runStart])) {
			StreamSegment seg{};
			seg.start = runStart;
			seg.count = s - runStart;
			seg.kind = SEG_FILL;
			seg.vFrom = scratch[runStart];
			runs.push_back(seg);
			runStart = s;
			if ((std::int64_t) runs.size() > n / 8)
				break; // not worth compressing
		}
	}
	if (runs.size() == 1 && runs[0].count == n)
		return StreamRef{-1, runs[0].vFrom};

	DenseStream stream{};
	int index = (int) job.dense.size();
	if ((std::int64_t) runs.size() <= n / 8) {
		int known = cache.findSegments(job, runs, n);
		if (known >= 0)
			return StreamRef{known, 0};
		cache.addSegments(runs, n, index);
		stream.segmentBegin = (int) job.segments.size();
		for (const StreamSegment& seg : runs) {
			job.segments.push_back(seg);
			job.segmentStream.push_back(index);
		}
		stream.segmentEnd = (int) job.segments.size();
		stream.total = n;
		stream.hostOffset = -1;
	} else {
		int known = cache.findValues(job, scratch.data(), n);
		if (known >= 0)
			return StreamRef{known, 0};
		cache.addValues(scratch.data(), n, index);
		stream.segmentBegin = stream.segmentEnd = 0;
		stream.total = n;
		stream.hostOffset = (std::int64_t) job.hostValues.size();
		job.hostValues.insert(job.hostValues.end(), scratch.begin(), scratch.begin() + n);
	}
	job.dense.push_back(stream);
	return StreamRef{index, 0};
}

bool profileEnabled()
{
	static const bool profile = [] {
		const char* env = std::getenv("LASS_GPUFAST_PROFILE");
		return env && env[0] == '1';
	}();
	return profile;
}

// A dense stream's values on the host, as the device kernels produce them.
std::vector<float> hostValuesOf(const SoundJob& job, const DenseStream& stream, std::int64_t n)
{
	if (stream.hostOffset >= 0)
		return std::vector<float>(job.hostValues.begin() + stream.hostOffset,
		                          job.hostValues.begin() + stream.hostOffset + n);
	std::vector<float> values(n);
	for (int k = stream.segmentBegin; k < stream.segmentEnd; k++) {
		const StreamSegment& seg = job.segments[k];
		std::int64_t end = seg.count >= n - seg.start ? n : seg.start + seg.count;
		if (seg.kind == SEG_FILL) {
			for (std::int64_t s = seg.start; s < end; s++) values[s] = seg.vFrom;
		} else if (seg.kind == SEG_LINEAR) {
			float value = seg.vFrom;
			float delta = (seg.vTo - seg.vFrom) / ((float) seg.steps);
			for (std::int64_t s = seg.start; s < end; s++) {
				values[s] = value;
				value += delta;
			}
		} else if (seg.kind == SEG_KEYS) {
			for (std::int64_t s = seg.start; s < end; s++) values[s] = keysValue(seg, s);
		} else {
			for (std::int64_t s = seg.start; s < end; s++)
				values[s] = exponentialValue(seg.vFrom, seg.vTo,
				                             job.hostValues[seg.table + (s - seg.start)],
				                             seg.powAlpha);
		}
	}
	for (std::int64_t s = stream.total; s < n; s++)
		values[s] = values[stream.total - 1];
	return values;
}

// Each dense stream's host values, made once a sound: its partials share
// most streams (see StreamCache). They are copies, so they stay where they
// are while job.hostValues grows.
using HostCopies = std::map<int, std::shared_ptr<const std::vector<float>>>;

// A parameter stream on the host: a constant, or a dense stream's values.
class HostStream
{
public:
	HostStream(const SoundJob& job, const StreamRef& ref, std::int64_t n, HostCopies& copies)
	    : constant_(ref.constant), dense_(ref.dense)
	{
		if (ref.dense < 0)
			return;
		std::shared_ptr<const std::vector<float>>& copy = copies[ref.dense];
		if (!copy)
			copy = std::make_shared<const std::vector<float>>(
			    hostValuesOf(job, job.dense[ref.dense], n));
		values_ = copy;
		data_ = values_->data();
	}
	float at(std::int64_t s) const { return data_ ? data_[s] : constant_; }
	// The same key for two streams means the same values: the dense stream's
	// index, or a constant's bits.
	std::int64_t key() const
	{
		return dense_ >= 0 ? -1 - (std::int64_t) dense_
		                   : (std::int64_t) std::bit_cast<std::uint32_t>(constant_);
	}

private:
	const float* data_ = nullptr;
	float constant_;
	int dense_;
	std::shared_ptr<const std::vector<float>> values_;
};

// What was computed from one rate stream, for the partials of a sound with
// the same rate stream (then the phases are the same, bit for bit).
template <typename T>
class RateCache
{
public:
	// The entry for this rate, and whether it was just added (then the caller
	// fills it in).
	std::pair<T*, bool> find(const HostStream& rate)
	{
		auto [entry, added] = items_.try_emplace(rate.key());
		return {&entry->second, added};
	}

private:
	std::map<std::int64_t, T> items_;
};

// Phases that depend only on a rate, shared by the partials of a sound
// (gathered in renderPartials, used by hostRecurrences).
struct SharedPhases
{
	// Tremolo, ring modulation and phase modulation step alike: the phase
	// before each sample's step, at this offset in job.hostValues.
	RateCache<std::int64_t> exclusive;
	// sin(2 pi vibrato phase) before each sample's step, as doubles (two
	// values each) at this offset.
	RateCache<std::int64_t> vibratoSin;
	HostCopies hostCopies;
};

// Partial::render's serial recurrences for one partial, into job.hostValues
// (see PartialInfo). Each mirrors the CPU loop's float arithmetic.
PartialInfo hostRecurrences(SoundJob& job, int p, Partial& part, std::int64_t n,
                            m_rate_type samplingRate, bool silentTransients,
                            SharedPhases& shared)
{
	const StreamRef* refs = &job.streams[(size_t) p * STREAM_COUNT];
	auto stream = [&](int id) { return HostStream(job, refs[id], n, shared.hostCopies); };
	auto append = [&](std::int64_t count) {
		std::int64_t offset = (std::int64_t) job.hostValues.size();
		job.hostValues.resize(job.hostValues.size() + count);
		return offset;
	};
	// A term whose amplitude is constant 0 adds (float) (0 * sin(phase)),
	// i.e. +-0, which changes nothing when the phase is finite: so its phase
	// is not needed if its rate is a finite constant.
	auto unused = [&](int amp, int rate) {
		return refs[amp].dense < 0 && refs[amp].constant == 0 && refs[rate].dense < 0 &&
		       std::isfinite(refs[rate].constant);
	};
	// The phase before each sample's step (tremolo, ring mod, phase mod).
	auto exclusivePhase = [&](int rateId) {
		HostStream rate = stream(rateId);
		auto [known, added] = shared.exclusive.find(rate);
		if (!added)
			return *known;
		std::int64_t offset = append(n);
		*known = offset;
		float* out = job.hostValues.data() + offset;
		m_value_type phase = 0.0;
		for (std::int64_t s = 0; s < n; s++) {
			out[s] = phase;
			phase = pmod(phase + (rate.at(s) / samplingRate));
		}
		return offset;
	};

	PartialInfo info;
	info.tremoloPhase = info.ringModPhase = info.phaseModPhase = -1;
	info.vibratoSin = info.ampTransient = info.freqTransient = info.randomDraw = -1;
	if (!unused(STREAM_TREMOLO_AMP, STREAM_TREMOLO_RATE))
		info.tremoloPhase = exclusivePhase(STREAM_TREMOLO_RATE);
	if (!unused(STREAM_RING_MOD_AMP, STREAM_RING_MOD_RATE))
		info.ringModPhase = exclusivePhase(STREAM_RING_MOD_RATE);
	// Phase modulation is skipped outright while its depth is 0.
	if (!(refs[STREAM_PHASE_MOD_AMP].dense < 0 && refs[STREAM_PHASE_MOD_AMP].constant == 0))
		info.phaseModPhase = exclusivePhase(STREAM_PHASE_MOD_RATE);

	// Transients and random-wave draws, from the same streams as the CPU's,
	// in the CPU's order. Skipped when no transient can change the sound and the
	// wave is a sine (the draws then affect nothing else).
	const bool randomWave = (int) part.getParam(WAVE_TYPE) == 1;
	if (randomWave || !silentTransients) {
		HostStream ampWidth = stream(STREAM_AMPTRANS_WIDTH), ampAmp = stream(STREAM_AMPTRANS_AMP),
		           ampRate = stream(STREAM_AMPTRANS_RATE), freqWidth = stream(STREAM_FREQTRANS_WIDTH),
		           freqAmp = stream(STREAM_FREQTRANS_AMP), freqRate = stream(STREAM_FREQTRANS_RATE);
		info.ampTransient = append(n);
		info.freqTransient = append(n);
		if (randomWave)
			info.randomDraw = append(n);
		// Each effect has its own stream, shared by the sound's partials or
		// this partial's own, as in Partial::render. -- Tony Chai, 2026
		RenderRandom ampRandom(*part.randomSeedFor(Partial::RandomEffect::AmplitudeTransients));
		RenderRandom freqRandom(*part.randomSeedFor(Partial::RandomEffect::FrequencyTransients));
		RenderRandom noiseRandom(*part.randomSeedFor(Partial::RandomEffect::Noise));
		const float randMax = (float) RenderRandom::maxValue;
		TransientGenerator amp, freq;
		for (std::int64_t s = 0; s < n; s++) {
			job.hostValues[info.ampTransient + s] =
			    amp.step(s, n, ampWidth.at(s), ampAmp.at(s), ampRate.at(s), ampRandom, randMax);
			job.hostValues[info.freqTransient + s] =
			    freq.step(s, n, freqWidth.at(s), freqAmp.at(s), freqRate.at(s), freqRandom, randMax);
			if (randomWave)
				job.hostValues[info.randomDraw + s] = std::bit_cast<float>(noiseRandom.next());
		}
	}

	// The vibrato's sines, from the C library's sin() as on the CPU. The
	// device makes the frequencies and the carrier phases from them.
	if (!unused(STREAM_VIBRATO_AMP, STREAM_VIBRATO_RATE)) {
		HostStream rate = stream(STREAM_VIBRATO_RATE);
		auto [known, added] = shared.vibratoSin.find(rate);
		if (added) {
			*known = append(2 * n);
			float* out = job.hostValues.data() + *known;
			m_value_type phase = 0.0;
			for (std::int64_t s = 0; s < n; s++) {
				const double sine = sin(2.0 * M_PI * phase);
				std::memcpy(out + 2 * s, &sine, sizeof sine);
				phase = pmod(phase + (rate.at(s) / samplingRate));
			}
		}
		info.vibratoSin = *known;
	}
	return info;
}

} // namespace

//----------------------------------------------------------------------------//
void verifyAgainstCpu(Sound& sound, MultiTrack& gpuMix, int numChannels,
                      m_sample_count_type sampleCount, m_time_type duration,
                      m_rate_type samplingRate)
{
	static const bool verify = [] {
		const char* env = std::getenv("LASS_GPUFAST_VERIFY");
		return env && std::strcmp(env, "1") == 0;
	}();
	if (!verify || sound.size() == 0)
		return;
	std::unique_ptr<MultiTrack> cpu(
	    sound.get(0).render(numChannels, sampleCount, duration, samplingRate));
	for (int i = 1; i < sound.size(); i++) {
		std::unique_ptr<MultiTrack> track(
		    sound.get(i).render(numChannels, sampleCount, duration, samplingRate));
		cpu->composite(*track);
	}
	std::int64_t differing = 0, first = -1;
	double maxDiff = 0, peak = 0;
	for (int c = 0; c < cpu->size() && c < gpuMix.size(); c++) {
		SoundSample& a = cpu->get(c)->getWave();
		SoundSample& b = gpuMix.get(c)->getWave();
		for (m_sample_count_type s = 0; s < sampleCount; s++) {
			if (std::bit_cast<std::uint32_t>(a[s]) != std::bit_cast<std::uint32_t>(b[s])) {
				differing++;
				if (first < 0) first = s;
				maxDiff = std::max(maxDiff, (double) std::fabs(a[s] - b[s]));
			}
			peak = std::max(peak, (double) std::fabs(a[s]));
		}
	}
	std::cout << "\t GPU verify: " << differing << " of " << sampleCount * cpu->size()
	          << " samples differ, max |diff| " << maxDiff << " (peak " << peak
	          << "), first at " << first << std::endl;
}

//----------------------------------------------------------------------------//
bool gpuFastRequested()
{
	// In a CUDA build the GPU is used whenever one works; LASS_PIPELINE=cpu
	// opts out. The choice is printed once.
	static const bool use = [] {
		const char* env = std::getenv("LASS_PIPELINE");
		if (env && std::strcmp(env, "cpu") == 0) {
			std::cout << "Partials render on the CPU (LASS_PIPELINE=cpu)" << std::endl;
			return false;
		}
		if (!deviceAvailable()) {
			std::cout << "Partials render on the CPU: " << deviceDescription() << std::endl;
			return false;
		}
		std::cout << "Partials render on the GPU: " << deviceDescription()
		          << " (LASS_PIPELINE=cpu to use the CPU)" << std::endl;
		return true;
	}();
	return use;
}

//----------------------------------------------------------------------------//
static MultiTrack* tryRenderPartials(Sound& sound, int numChannels,
                                     m_sample_count_type sampleCount,
                                     m_time_type duration, m_rate_type samplingRate);

static thread_local bool t_usedGpu = true;

bool lastRenderUsedGpu()
{
	return t_usedGpu;
}

MultiTrack* renderPartials(Sound& sound, int numChannels,
                           m_sample_count_type sampleCount,
                           m_time_type duration, m_rate_type samplingRate)
{
	MultiTrack* mix = tryRenderPartials(sound, numChannels, sampleCount, duration, samplingRate);
	t_usedGpu = mix != nullptr;
	return mix;
}

static MultiTrack* tryRenderPartials(Sound& sound, int numChannels,
                                     m_sample_count_type sampleCount,
                                     m_time_type duration, m_rate_type samplingRate)
{
	const int partials = sound.size();
	// Partial::render's sample count; it writes them into sampleCount slots.
	const m_sample_count_type n =
	    (m_sample_count_type) (duration * (m_time_type) samplingRate);
	if (partials < 1 || numChannels < 1 || n < 1 || n > sampleCount)
		return nullptr;
	for (int p = 0; p < partials; p++) {
		if (const char* reason = ineligibility(sound.get(p))) {
			if (profileEnabled())
				std::cerr << "gpu-fast: CPU render (" << reason << ")" << std::endl;
			return nullptr;
		}
	}
	if (!deviceAvailable())
		return nullptr;
	// The device needs at least each partial's carrier phases and the mix:
	// a sound over the budget goes to the CPU before any work is done here.
	if ((long long) sizeof(float) * ((long long) partials * n + 2LL * sampleCount) > jobBudget()) {
		if (profileEnabled())
			std::cerr << "gpu-fast: CPU render (over the GPU memory budget)" << std::endl;
		return nullptr;
	}

	SoundJob job;
	job.partials = partials;
	job.samplesToRender = n;
	job.sampleCount = sampleCount;
	job.samplingRate = samplingRate;
	job.channelScale = static_cast<m_value_type>(1.0 / float(numChannels));
	job.trackAmplitude = Track::amplitudeTrackingEnabled();
	job.streams.resize((size_t) partials * STREAM_COUNT);

	std::vector<float> scratch;
	std::map<PowTableKey, std::int64_t> tables;
	SharedPhases shared;
	StreamCache streamCache;
	// Room for the few phases and sines the partials usually share, so that
	// hostValues is rarely moved.
	job.hostValues.reserve((size_t) 6 * n);
	for (int p = 0; p < partials; p++) {
		Partial& part = sound.get(p);

		// The same duration and sampling-rate setup as Partial::render.
		for (PartialDynamicParam param :
		     {FREQUENCY, WAVE_SHAPE, TREMOLO_AMP, TREMOLO_RATE, VIBRATO_AMP, VIBRATO_RATE,
		      PHASE, PHASE_AMP_ENV, PHASE_RATE_ENV, RING_MOD_AMP, RING_MOD_RATE,
		      LOUDNESS_SCALAR, FREQ_ENV, DETUNING_ENV, AMPTRANS_WIDTH, FREQTRANS_WIDTH}) {
			part.getParam(param).setDuration(duration);
			part.getParam(param).setSamplingRate(samplingRate);
		}
		// As Partial::render: the transient envelopes are clones whose
		// duration (not sampling rate) is set.
		std::unique_ptr<DynamicVariable> amptransAmp(part.getParam(AMPTRANS_AMP_ENV).clone());
		std::unique_ptr<DynamicVariable> amptransRate(part.getParam(AMPTRANS_RATE_ENV).clone());
		std::unique_ptr<DynamicVariable> freqtransAmp(part.getParam(FREQTRANS_AMP_ENV).clone());
		std::unique_ptr<DynamicVariable> freqtransRate(part.getParam(FREQTRANS_RATE_ENV).clone());
		amptransAmp->setDuration(duration);
		amptransRate->setDuration(duration);
		freqtransAmp->setDuration(duration);
		freqtransRate->setDuration(duration);
		std::unique_ptr<DynamicVariable> frequency(part.getParam(FREQUENCY).clone());
		std::unique_ptr<DynamicVariable> freqEnv(part.getParam(FREQ_ENV).clone());
		std::unique_ptr<DynamicVariable> detuning(part.getParam(DETUNING_ENV).clone());
		frequency->setDuration(duration);
		freqEnv->setDuration(duration);
		detuning->setDuration(duration);

		StreamRef* refs = &job.streams[(size_t) p * STREAM_COUNT];
		refs[STREAM_LOUDNESS] = addStream(part.getParam(LOUDNESS_SCALAR), n, job, scratch, tables, streamCache);
		refs[STREAM_WAVE_SHAPE] = addStream(part.getParam(WAVE_SHAPE), n, job, scratch, tables, streamCache);
		refs[STREAM_TREMOLO_AMP] = addStream(part.getParam(TREMOLO_AMP), n, job, scratch, tables, streamCache);
		refs[STREAM_TREMOLO_RATE] = addStream(part.getParam(TREMOLO_RATE), n, job, scratch, tables, streamCache);
		refs[STREAM_RING_MOD_AMP] = addStream(part.getParam(RING_MOD_AMP), n, job, scratch, tables, streamCache);
		refs[STREAM_RING_MOD_RATE] = addStream(part.getParam(RING_MOD_RATE), n, job, scratch, tables, streamCache);
		refs[STREAM_VIBRATO_AMP] = addStream(part.getParam(VIBRATO_AMP), n, job, scratch, tables, streamCache);
		refs[STREAM_VIBRATO_RATE] = addStream(part.getParam(VIBRATO_RATE), n, job, scratch, tables, streamCache);
		refs[STREAM_FREQUENCY] = addStream(*frequency, n, job, scratch, tables, streamCache);
		refs[STREAM_FREQ_ENV] = addStream(*freqEnv, n, job, scratch, tables, streamCache);
		refs[STREAM_DETUNING] = addStream(*detuning, n, job, scratch, tables, streamCache);
		refs[STREAM_PHASE] = addStream(part.getParam(PHASE), n, job, scratch, tables, streamCache);
		refs[STREAM_PHASE_MOD_AMP] = addStream(part.getParam(PHASE_AMP_ENV), n, job, scratch, tables, streamCache);
		refs[STREAM_PHASE_MOD_RATE] = addStream(part.getParam(PHASE_RATE_ENV), n, job, scratch, tables, streamCache);
		refs[STREAM_AMPTRANS_WIDTH] = addStream(part.getParam(AMPTRANS_WIDTH), n, job, scratch, tables, streamCache);
		refs[STREAM_AMPTRANS_AMP] = addStream(*amptransAmp, n, job, scratch, tables, streamCache);
		refs[STREAM_AMPTRANS_RATE] = addStream(*amptransRate, n, job, scratch, tables, streamCache);
		refs[STREAM_FREQTRANS_WIDTH] = addStream(part.getParam(FREQTRANS_WIDTH), n, job, scratch, tables, streamCache);
		refs[STREAM_FREQTRANS_AMP] = addStream(*freqtransAmp, n, job, scratch, tables, streamCache);
		refs[STREAM_FREQTRANS_RATE] = addStream(*freqtransRate, n, job, scratch, tables, streamCache);

		// A transient of amplitude 0 adds 0 * value: it changes nothing.
		const bool silentTransients =
		    isConstantZero(*amptransAmp) && isConstantZero(*freqtransAmp) &&
		    isConstantPositive(part.getParam(AMPTRANS_WIDTH)) &&
		    isConstantPositive(part.getParam(FREQTRANS_WIDTH));
		job.partialInfo.push_back(hostRecurrences(job, p, part, n, samplingRate, silentTransients, shared));
	}

	// The device only reads the streams its synthesis needs.
	for (DenseStream& stream : job.dense)
		stream.used = 0;
	for (int p = 0; p < partials; p++)
		for (int id : {STREAM_LOUDNESS, STREAM_WAVE_SHAPE, STREAM_TREMOLO_AMP, STREAM_RING_MOD_AMP,
		               STREAM_PHASE, STREAM_PHASE_MOD_AMP, STREAM_FREQUENCY, STREAM_FREQ_ENV,
		               STREAM_DETUNING, STREAM_VIBRATO_AMP}) {
			const StreamRef& ref = job.streams[(size_t) p * STREAM_COUNT + id];
			if (ref.dense >= 0)
				job.dense[ref.dense].used = 1;
		}

	// LASS_GPUFAST_PROFILE=1 also lists, for the first partial, how each
	// parameter reached the device: c(onstant), s(egments), d(ense).
	if (profileEnabled()) {
		std::string kinds;
		for (int k = 0; k < STREAM_COUNT; k++) {
			const StreamRef& ref = job.streams[k];
			kinds += ref.dense < 0 ? 'c' : job.dense[ref.dense].hostOffset >= 0 ? 'd' : 's';
		}
		std::cerr << "gpu-fast streams (partial 0): " << kinds << " loudness="
		          << typeid(sound.get(0).getParam(LOUDNESS_SCALAR)).name() << " waveShape="
		          << typeid(sound.get(0).getParam(WAVE_SHAPE)).name() << " freq="
		          << typeid(sound.get(0).getParam(FREQUENCY)).name() << " detune="
		          << typeid(sound.get(0).getParam(DETUNING_ENV)).name() << std::endl;
	}

	if (deviceBytes(job) > jobBudget()) {
		if (profileEnabled())
			std::cerr << "gpu-fast: CPU render (over the GPU memory budget)" << std::endl;
		return nullptr;
	}

	PinnedFloats wave, amp;
	if (!renderJob(job, wave, amp))
		return nullptr;

	// One track per channel, all the same, as the default spatializer and
	// MultiTrack::composite produce.
	MultiTrack* mix = new MultiTrack();
	for (int c = 0; c < numChannels; c++) {
		SoundSample* waveSample = new SoundSample(sampleCount, samplingRate);
		std::memcpy(&(*waveSample)[0], wave.data(), sampleCount * sizeof(float));
		SoundSample* ampSample = nullptr;
		if (job.trackAmplitude) {
			ampSample = new SoundSample(sampleCount, samplingRate);
			std::memcpy(&(*ampSample)[0], amp.data(), sampleCount * sizeof(float));
		}
		mix->add(new Track(waveSample, ampSample));
	}
	return mix;
}

} // namespace lass_gpu
