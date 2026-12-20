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

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <tuple>
#include <typeinfo>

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
// A linear interpolator whose step count is not positive returns its first
// value forever (its iterator's hasNext() never turns false), so the
// envelope never moves past it; an exponential one with 0 steps returns its
// first value once; with fewer, it too returns it forever.
//
// An exponential segment's powf values go into job.hostValues, once per
// distinct (steps, times, alpha): the partials of a sound mostly share them.
using PowTableKey = std::tuple<long, std::uint32_t, std::uint32_t, std::uint32_t>;

long powTable(const Envelope::IteratorSegment& in, float alpha, SoundJob& job,
              std::map<PowTableKey, long>& tables)
{
	PowTableKey key{in.steps, std::bit_cast<std::uint32_t>(in.tFrom),
	                std::bit_cast<std::uint32_t>(in.tTo), std::bit_cast<std::uint32_t>(alpha)};
	auto found = tables.find(key);
	if (found != tables.end())
		return found->second;
	long offset = (long) job.hostValues.size();
	// As ExponentialInterpolatorIterator::next() computes them.
	m_time_type t1 = in.tFrom;
	m_time_type t2 = in.tTo;
	m_value_type base = 2.718282f;
	m_sample_count_type steps = in.steps;
	for (m_sample_count_type j = 1; j <= steps; j++) {
		m_time_type t = (((t2 - t1) / steps) * j) + t1;
		m_value_type I = (t - t1) / (t2 - t1);
		job.hostValues.push_back(pow(base, (I * alpha)));
	}
	tables.emplace(key, offset);
	return offset;
}

bool segmentsFromEnvelope(Envelope& envelope, std::vector<StreamSegment>& out, long& total,
                          SoundJob& job, std::map<PowTableKey, long>& tables)
{
	std::vector<Envelope::IteratorSegment> list;
	if (!envelope.iteratorSegments(list))
		return false;
	out.clear();
	long start = 0;
	for (const Envelope::IteratorSegment& in : list) {
		StreamSegment seg{};
		seg.start = start;
		seg.steps = in.steps;
		seg.vFrom = in.vFrom;
		seg.vTo = in.vTo;
		bool forever = false;
		if (in.steps > 0) {
			seg.count = in.steps;
			if (in.type == EXPONENTIAL) {
				seg.kind = SEG_EXPONENTIAL;
				float alpha = exponentialAlpha(in.vFrom, in.vTo);
				m_value_type base = 2.718282f;
				seg.powAlpha = pow(base, alpha);
				seg.table = powTable(in, alpha, job, tables);
			} else {
				seg.kind = SEG_LINEAR;
			}
		} else if (in.type == EXPONENTIAL && in.steps == 0) {
			seg.kind = SEG_FILL;
			seg.count = 1;
		} else {
			seg.kind = SEG_FILL;
			seg.count = kForever;
			forever = true;
		}
		out.push_back(seg);
		if (forever) {
			total = kForever;
			return true;
		}
		start += seg.count;
	}
	total = start;
	return total > 0;
}

// Adds one parameter stream to the job.
StreamRef addStream(DynamicVariable& dv, long n, SoundJob& job, std::vector<float>& scratch,
                    std::map<PowTableKey, long>& tables)
{
	if (Constant* c = dynamic_cast<Constant*>(&dv))
		return StreamRef{-1, c->getValue()};

	if (Envelope* envelope = dynamic_cast<Envelope*>(&dv)) {
		std::vector<StreamSegment> segments;
		long total = 0;
		const size_t hostValuesBefore = job.hostValues.size();
		std::map<PowTableKey, long> tablesBefore = tables;
		if (segmentsFromEnvelope(*envelope, segments, total, job, tables)) {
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
	for (long s = 0; s < n; s++)
		scratch[s] = it.next();

	// Count runs of identical bits; a single run is a constant.
	std::vector<StreamSegment> runs;
	long runStart = 0;
	for (long s = 1; s <= n; s++) {
		if (s == n || std::bit_cast<std::uint32_t>(scratch[s]) !=
		                  std::bit_cast<std::uint32_t>(scratch[runStart])) {
			StreamSegment seg{};
			seg.start = runStart;
			seg.count = s - runStart;
			seg.kind = SEG_FILL;
			seg.vFrom = scratch[runStart];
			runs.push_back(seg);
			runStart = s;
			if ((long) runs.size() > n / 8)
				break; // not worth compressing
		}
	}
	if (runs.size() == 1 && runs[0].count == n)
		return StreamRef{-1, runs[0].vFrom};

	DenseStream stream{};
	int index = (int) job.dense.size();
	if ((long) runs.size() <= n / 8) {
		stream.segmentBegin = (int) job.segments.size();
		for (const StreamSegment& seg : runs) {
			job.segments.push_back(seg);
			job.segmentStream.push_back(index);
		}
		stream.segmentEnd = (int) job.segments.size();
		stream.total = n;
		stream.hostOffset = -1;
	} else {
		stream.segmentBegin = stream.segmentEnd = 0;
		stream.total = n;
		stream.hostOffset = (long) job.hostValues.size();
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

// A parameter stream on the host, as the device kernels would produce it.
class HostStream
{
public:
	HostStream(const SoundJob& job, const StreamRef& ref, long n) : constant_(ref.constant)
	{
		if (ref.dense < 0)
			return;
		const DenseStream& stream = job.dense[ref.dense];
		if (stream.hostOffset >= 0) {
			// A copy: job.hostValues grows (and may move) while this is in use.
			values_.assign(job.hostValues.begin() + stream.hostOffset,
			               job.hostValues.begin() + stream.hostOffset + n);
			data_ = values_.data();
			return;
		}
		values_.resize(n);
		for (int k = stream.segmentBegin; k < stream.segmentEnd; k++) {
			const StreamSegment& seg = job.segments[k];
			long end = seg.count >= n - seg.start ? n : seg.start + seg.count;
			if (seg.kind == SEG_FILL) {
				for (long s = seg.start; s < end; s++) values_[s] = seg.vFrom;
			} else if (seg.kind == SEG_LINEAR) {
				float value = seg.vFrom;
				float delta = (seg.vTo - seg.vFrom) / ((float) seg.steps);
				for (long s = seg.start; s < end; s++) {
					values_[s] = value;
					value += delta;
				}
			} else {
				for (long s = seg.start; s < end; s++)
					values_[s] = exponentialValue(seg.vFrom, seg.vTo,
					                              job.hostValues[seg.table + (s - seg.start)],
					                              seg.powAlpha);
			}
		}
		for (long s = stream.total; s < n; s++)
			values_[s] = values_[stream.total - 1];
		data_ = values_.data();
	}
	float at(long s) const { return data_ ? data_[s] : constant_; }
	bool isConstant() const { return data_ == nullptr; }
	float constant() const { return constant_; }

private:
	const float* data_ = nullptr;
	float constant_;
	std::vector<float> values_;
};

// Partial::render's serial recurrences for one partial, into job.hostValues
// (see PartialInfo). Each mirrors the CPU loop's float arithmetic.
PartialInfo hostRecurrences(SoundJob& job, int p, Partial& part, long n,
                            m_rate_type samplingRate, bool silentTransients)
{
	const StreamRef* refs = &job.streams[(size_t) p * STREAM_COUNT];
	auto stream = [&](int id) { return HostStream(job, refs[id], n); };
	auto append = [&](long count) {
		long offset = (long) job.hostValues.size();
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
		long offset = append(n);
		float* out = job.hostValues.data() + offset;
		m_value_type phase = 0.0;
		for (long s = 0; s < n; s++) {
			out[s] = phase;
			phase = pmod(phase + (rate.at(s) / samplingRate));
		}
		return offset;
	};

	PartialInfo info;
	info.tremoloPhase = info.ringModPhase = info.phaseModPhase = -1;
	info.ampTransient = info.randomDraw = -1;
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
	std::vector<float> freqTransient;
	if (randomWave || !silentTransients) {
		HostStream ampWidth = stream(STREAM_AMPTRANS_WIDTH), ampAmp = stream(STREAM_AMPTRANS_AMP),
		           ampRate = stream(STREAM_AMPTRANS_RATE), freqWidth = stream(STREAM_FREQTRANS_WIDTH),
		           freqAmp = stream(STREAM_FREQTRANS_AMP), freqRate = stream(STREAM_FREQTRANS_RATE);
		info.ampTransient = append(n);
		if (randomWave)
			info.randomDraw = append(n);
		freqTransient.resize(n);
		// Each effect has its own stream, shared by the sound's partials or
		// this partial's own, as in Partial::render. -- Tony Chai, 2026
		RenderRandom ampRandom(*part.randomSeedFor(Partial::RandomEffect::AmplitudeTransients));
		RenderRandom freqRandom(*part.randomSeedFor(Partial::RandomEffect::FrequencyTransients));
		RenderRandom noiseRandom(*part.randomSeedFor(Partial::RandomEffect::Noise));
		const float randMax = (float) RenderRandom::maxValue;
		TransientGenerator amp, freq;
		for (long s = 0; s < n; s++) {
			job.hostValues[info.ampTransient + s] =
			    amp.step(s, n, ampWidth.at(s), ampAmp.at(s), ampRate.at(s), ampRandom, randMax);
			freqTransient[s] =
			    freq.step(s, n, freqWidth.at(s), freqAmp.at(s), freqRate.at(s), freqRandom, randMax);
			if (randomWave)
				job.hostValues[info.randomDraw + s] = std::bit_cast<float>(noiseRandom.next());
		}
	}

	// Vibrato, frequency, and the carrier phase after each sample's step.
	{
		HostStream frequency = stream(STREAM_FREQUENCY), freqEnv = stream(STREAM_FREQ_ENV),
		           detuning = stream(STREAM_DETUNING), vibAmp = stream(STREAM_VIBRATO_AMP),
		           vibRate = stream(STREAM_VIBRATO_RATE);
		const bool vibrato = !unused(STREAM_VIBRATO_AMP, STREAM_VIBRATO_RATE);
		info.carrierPhase = append(n);
		float* out = job.hostValues.data() + info.carrierPhase;
		m_value_type vibratoPhase = 0.0;
		m_value_type carrier = 0.0;
		for (long s = 0; s < n; s++) {
			float f = sampleFrequency(frequency.at(s), freqEnv.at(s), detuning.at(s),
			                          vibrato ? vibAmp.at(s) : 0.0f, vibrato ? vibratoPhase : 0.0f,
			                          freqTransient.empty() ? 0.0f : freqTransient[s]);
			carrier = pmod(carrier + (f / samplingRate));
			out[s] = carrier;
			if (vibrato)
				vibratoPhase = pmod(vibratoPhase + (vibRate.at(s) / samplingRate));
		}
	}
	return info;
}

long long memoryBudget()
{
	long long mb = 1024;
	if (const char* env = std::getenv("LASS_GPUFAST_MAX_MB")) {
		long long v = std::atoll(env);
		if (v > 0) mb = v;
	}
	return mb * 1024 * 1024;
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
	long differing = 0, first = -1;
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
MultiTrack* renderPartials(Sound& sound, int numChannels,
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

	SoundJob job;
	job.partials = partials;
	job.samplesToRender = n;
	job.sampleCount = sampleCount;
	job.samplingRate = samplingRate;
	job.channelScale = static_cast<m_value_type>(1.0 / float(numChannels));
	job.trackAmplitude = Track::amplitudeTrackingEnabled();
	job.streams.resize((size_t) partials * STREAM_COUNT);

	std::vector<float> scratch;
	std::map<PowTableKey, long> tables;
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
		refs[STREAM_LOUDNESS] = addStream(part.getParam(LOUDNESS_SCALAR), n, job, scratch, tables);
		refs[STREAM_WAVE_SHAPE] = addStream(part.getParam(WAVE_SHAPE), n, job, scratch, tables);
		refs[STREAM_TREMOLO_AMP] = addStream(part.getParam(TREMOLO_AMP), n, job, scratch, tables);
		refs[STREAM_TREMOLO_RATE] = addStream(part.getParam(TREMOLO_RATE), n, job, scratch, tables);
		refs[STREAM_RING_MOD_AMP] = addStream(part.getParam(RING_MOD_AMP), n, job, scratch, tables);
		refs[STREAM_RING_MOD_RATE] = addStream(part.getParam(RING_MOD_RATE), n, job, scratch, tables);
		refs[STREAM_VIBRATO_AMP] = addStream(part.getParam(VIBRATO_AMP), n, job, scratch, tables);
		refs[STREAM_VIBRATO_RATE] = addStream(part.getParam(VIBRATO_RATE), n, job, scratch, tables);
		refs[STREAM_FREQUENCY] = addStream(*frequency, n, job, scratch, tables);
		refs[STREAM_FREQ_ENV] = addStream(*freqEnv, n, job, scratch, tables);
		refs[STREAM_DETUNING] = addStream(*detuning, n, job, scratch, tables);
		refs[STREAM_PHASE] = addStream(part.getParam(PHASE), n, job, scratch, tables);
		refs[STREAM_PHASE_MOD_AMP] = addStream(part.getParam(PHASE_AMP_ENV), n, job, scratch, tables);
		refs[STREAM_PHASE_MOD_RATE] = addStream(part.getParam(PHASE_RATE_ENV), n, job, scratch, tables);
		refs[STREAM_AMPTRANS_WIDTH] = addStream(part.getParam(AMPTRANS_WIDTH), n, job, scratch, tables);
		refs[STREAM_AMPTRANS_AMP] = addStream(*amptransAmp, n, job, scratch, tables);
		refs[STREAM_AMPTRANS_RATE] = addStream(*amptransRate, n, job, scratch, tables);
		refs[STREAM_FREQTRANS_WIDTH] = addStream(part.getParam(FREQTRANS_WIDTH), n, job, scratch, tables);
		refs[STREAM_FREQTRANS_AMP] = addStream(*freqtransAmp, n, job, scratch, tables);
		refs[STREAM_FREQTRANS_RATE] = addStream(*freqtransRate, n, job, scratch, tables);

		// A transient of amplitude 0 adds 0 * value: it changes nothing.
		const bool silentTransients =
		    isConstantZero(*amptransAmp) && isConstantZero(*freqtransAmp) &&
		    isConstantPositive(part.getParam(AMPTRANS_WIDTH)) &&
		    isConstantPositive(part.getParam(FREQTRANS_WIDTH));
		job.partialInfo.push_back(hostRecurrences(job, p, part, n, samplingRate, silentTransients));
	}

	// The device only reads the streams its synthesis needs.
	for (DenseStream& stream : job.dense)
		stream.used = 0;
	for (int p = 0; p < partials; p++)
		for (int id : {STREAM_LOUDNESS, STREAM_WAVE_SHAPE, STREAM_TREMOLO_AMP, STREAM_RING_MOD_AMP,
		               STREAM_PHASE, STREAM_PHASE_MOD_AMP}) {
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

	if (deviceBytes(job) > memoryBudget()) {
		if (profileEnabled())
			std::cerr << "gpu-fast: CPU render (over LASS_GPUFAST_MAX_MB)" << std::endl;
		return nullptr;
	}

	std::vector<float> wave, amp;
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
