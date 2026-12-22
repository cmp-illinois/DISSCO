// Basic unit tests for LASS: each test checks one common or crash-prone
// behavior (bad input, ownership/copies, NaN-producing math). Run with
// `ctest --test-dir build`. -- Tony Chai, 2026
#include "StandardHeaders.h"
#include "Constant.h"
#include "AllPassFilter.h"
#include "Envelope.h"
#include "LPCombFilter.h"
#include "MarkovModel.h"
#include "MultiPan.h"
#include "MultiTrack.h"
#include "Pan.h"
#include "Reverb.h"
#include "Sound.h"
#include "Partial.h"
#include "Score.h"
#include "RenderMemory.h"
#include "RenderRandom.h"
#include "DynamicVariable.h"
#include "SoundSample.h"
#include "Spatializer.h"
#include "Track.h"
#include "Types.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <cstdint>
#include <deque>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>
#include <chrono>
#include <thread>
#include <string>
#include <vector>

namespace {

// Name of the test currently running, so every failure message says which
// test it came from.
std::string currentTest;
int currentTestFailures = 0;

void expect(bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAILED [" << currentTest << "]: " << message << '\n';
        ++currentTestFailures;
    }
}

void expectNear(double actual, double expected, const std::string& message)
{
    // m_value_type (the storage behind getParam/setParam) is float, so a
    // round trip through it loses more precision than a double-only
    // tolerance would allow.
    constexpr double tolerance = 1.0e-6;
    if (std::abs(actual - expected) > tolerance) {
        std::cerr << "FAILED [" << currentTest << "]: " << message
                  << ": expected " << expected << ", got " << actual << '\n';
        ++currentTestFailures;
    }
}

// Expects n floats to have the same bits; reports how many don't, and the first.
void expectSameBits(const float* actual, const float* expected, long n, const std::string& what)
{
    long differing = 0, first = 0;
    for (long i = 0; i < n; i++)
        if (std::bit_cast<std::uint32_t>(actual[i]) != std::bit_cast<std::uint32_t>(expected[i])
            && differing++ == 0)
            first = i;
    expect(differing == 0, what + ": " + std::to_string(differing) + " of " + std::to_string(n)
                               + " samples differ, first " + std::to_string(first) + ": "
                               + std::to_string(actual[first]) + " instead of "
                               + std::to_string(expected[first]));
}

// Noise with a silent stretch in it, as a sound with rests.
std::vector<float> testSignal(long n, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> level(-1.0f, 1.0f);
    std::vector<float> signal((size_t) n);
    for (long i = 0; i < n; i++)
        signal[(size_t) i] = i > n / 3 && i < n / 2 ? 0.0f : level(random);
    return signal;
}

// Expects two multi-channel results to hold the same samples.
void expectSameChannels(MultiTrack& actual, MultiTrack& expected, const std::string& what)
{
    if (actual.size() != expected.size()) {
        expect(false, what + ": " + std::to_string(actual.size()) + " channels instead of "
                          + std::to_string(expected.size()));
        return;
    }
    for (int c = 0; c < expected.size(); c++) {
        SoundSample& a = actual.get(c)->getWave();
        SoundSample& e = expected.get(c)->getWave();
        if (a.getSampleCount() != e.getSampleCount()) {
            expect(false, what + ": channel " + std::to_string(c) + " has "
                              + std::to_string(a.getSampleCount()) + " samples instead of "
                              + std::to_string(e.getSampleCount()));
            continue;
        }
        for (m_sample_count_type i = 0; i < e.getSampleCount(); i++)
            expectNear(a[i], e[i], what + ": channel " + std::to_string(c) + " sample "
                                       + std::to_string(i));
    }
}

// MultiPan::clone() must deep-copy: once the original is deleted, the clone
// still spreads a track over the channels exactly as the original did.
// (This used to only check that nothing crashed.) -- Tony Chai, 2026
void testMultiPanCloneIsIndependent()
{
    constexpr int channels = 4;
    Track track(8, 44100, true);
    for (m_sample_count_type i = 0; i < 8; i++)
        track.getWave()[i] = static_cast<float>(i + 1);

    MultiPan* original = new MultiPan(channels);
    original->addEntryLocation(0.0f, 0.0f, 1.0f);
    original->addEntryLocation(1.0f, static_cast<float>(M_PI / 2.0), 0.5f);
    original->doneAddEntryLocation();
    MultiPan* clone = original->clone();

    std::unique_ptr<MultiTrack> expected(original->spatialize_Track(track, channels));
    delete original;
    std::unique_ptr<MultiTrack> actual(clone->spatialize_Track(track, channels));
    delete clone;

    double loudest = 0.0;
    for (int c = 0; c < expected->size(); c++)
        for (m_sample_count_type i = 0; i < 8; i++)
            loudest = std::max(loudest, std::abs(static_cast<double>(expected->get(c)->getWave()[i])));
    expect(loudest > 0.0, "the original MultiPan produced silence, so the comparison proves nothing");
    expectSameChannels(*actual, *expected, "clone used after the original was deleted");
}

// The next tests check MultiPan with a track that is 1 at every sample, so each
// channel's samples are its loudness: 0.25 means a quarter of the sound.
// -- Tony Chai, 2026
std::vector<std::vector<double>> multiPanLevels(MultiPan& pan, int channels, int samples = 1000)
{
    Track track(samples, 1000, true);
    for (int i = 0; i < samples; i++) {
        track.getWave()[i] = 1.0f;
        if (track.hasAmp())
            track.getAmp()[i] = 0.5f;
    }
    const std::unique_ptr<MultiTrack> spread(pan.spatialize_Track(track, channels));
    std::vector<std::vector<double>> levels;
    for (int c = 0; c < spread->size(); c++) {
        levels.emplace_back();
        for (int i = 0; i < samples; i++)
            levels.back().push_back(spread->get(c)->getWave()[i]);
        // The amplitude track, when there is one, moves with the sound.
        if (track.hasAmp())
            for (int i : {0, samples / 2, samples - 1})
                expectNear(spread->get(c)->getAmp()[i], 0.5 * levels.back()[i],
                           "amplitude track of channel " + std::to_string(c + 1) + " at sample "
                               + std::to_string(i));
    }
    return levels;
}

// Speakers stand in a circle, the first one straight ahead (theta 0) and the
// others counterclockwise. A sound at a speaker is loudest there, quietest at
// the opposite one, equal in its two neighbors, and always 1 in total.
void testMultiPanLocationFavorsTheNearestSpeaker()
{
    for (int channels : {4, 8})
        for (int speaker = 0; speaker < channels; speaker++) {
            const float theta = static_cast<float>(2.0 * M_PI * speaker / channels);
            MultiPan pan(channels);
            pan.addEntryLocation(0.0f, theta, 1.0f);
            pan.addEntryLocation(1.0f, theta, 1.0f);
            pan.doneAddEntryLocation();
            const auto levels = multiPanLevels(pan, channels, 10);
            const std::string what = std::to_string(channels) + " speakers, sound at speaker "
                + std::to_string(speaker + 1);
            double total = 0.0;
            for (int c = 0; c < channels; c++) {
                total += levels[c][5];
                if (c != speaker)
                    expect(levels[c][5] < levels[speaker][5] - 0.01,
                           what + ": speaker " + std::to_string(c + 1) + " is as loud as the nearest one");
                if (c != (speaker + channels / 2) % channels)
                    expect(levels[c][5] > levels[(speaker + channels / 2) % channels][5] + 0.001,
                           what + ": speaker " + std::to_string(c + 1) + " is as quiet as the opposite one");
            }
            expectNear(total, 1.0, what + ": all speakers together");
            expectNear(levels[(speaker + 1) % channels][5], levels[(speaker + channels - 1) % channels][5],
                       what + ": its two neighbors");
        }
}

// Radius 0 is the middle of the circle: every speaker is equally loud.
void testMultiPanRadiusZeroIsTheSameEverywhere()
{
    MultiPan pan(5);
    pan.addEntryLocation(0.0f, 1.0f, 0.0f);
    pan.addEntryLocation(1.0f, -2.0f, 0.0f);
    pan.doneAddEntryLocation();
    const auto levels = multiPanLevels(pan, 5, 10);
    for (int c = 0; c < 5; c++)
        expectNear(levels[c][5], 0.2, "channel " + std::to_string(c + 1) + " of 5");
}

// Entries at different times move the sound evenly from one to the next.
void testMultiPanMovesBetweenItsEntries()
{
    MultiPan pan(2);
    pan.addEntry(0.0, 1.0, 0.0);
    pan.addEntry(0.5, 0.0, 1.0);
    pan.addEntry(1.0, 0.5, 0.5);
    pan.doneAddEntryLocation();
    const auto levels = multiPanLevels(pan, 2);
    const double expected[][3] = {{0, 1.0, 0.0}, {250, 0.5, 0.5}, {500, 0.0, 1.0}, {750, 0.25, 0.75}, {999, 0.5, 0.5}};
    for (const auto& e : expected)
        for (int c = 0; c < 2; c++)
            expect(std::abs(levels[c][static_cast<size_t>(e[0])] - e[c + 1]) < 0.005,
                   "channel " + std::to_string(c + 1) + " at sample " + std::to_string(static_cast<int>(e[0]))
                       + ": expected " + std::to_string(e[c + 1]) + ", got "
                       + std::to_string(levels[c][static_cast<size_t>(e[0])]));
}

// Given one envelope per channel, each channel follows its own, also after the
// caller's envelopes are gone.
void testMultiPanFollowsTheEnvelopesItIsGiven()
{
    auto line = [](float from, float to) {
        std::vector<xy_point> points{{0.0f, from}, {1.0f, to}};
        std::vector<envelope_segment> segments(1);
        segments[0].interType = LINEAR;
        segments[0].lengthType = FLEXIBLE;
        return new Envelope(points, segments);
    };
    std::vector<Envelope*> envelopes{line(0, 1), line(1, 0), line(0.3f, 0.3f)};
    MultiPan pan(3, envelopes);
    for (Envelope* envelope : envelopes)
        delete envelope;
    const auto levels = multiPanLevels(pan, 3);
    for (int i : {0, 250, 500, 999}) {
        const double t = i / 1000.0;
        const double expected[] = {t, 1.0 - t, 0.3};
        for (int c = 0; c < 3; c++)
            expect(std::abs(levels[c][i] - expected[c]) < 0.005,
                   "channel " + std::to_string(c + 1) + " at sample " + std::to_string(i) + ": expected "
                       + std::to_string(expected[c]) + ", got " + std::to_string(levels[c][i]));
    }
}

// Sound::setDetune must reject invalid values and canonicalize direction to +/-1.
void testSoundSetDetuneValidation()
{
    {
        Sound sound;
        sound.setDetune(/*direction=*/0.5, /*spread=*/0.3, /*velocity=*/-0.2);
        expectNear(sound.getParam(DETUNE_DIRECTION), 1.0,
                   "positive direction should canonicalize to +1.0");
        expectNear(sound.getParam(DETUNE_SPREAD), 0.3,
                   "valid spread should be stored as-is");
        expectNear(sound.getParam(DETUNE_VELOCITY), -0.2,
                   "valid velocity should be stored as-is");
    }
    {
        Sound sound;
        sound.setDetune(/*direction=*/-0.7, /*spread=*/0.1, /*velocity=*/0.1);
        expectNear(sound.getParam(DETUNE_DIRECTION), -1.0,
                   "negative direction should canonicalize to -1.0");
    }
    // Rejection cases compare against the value just before the call, since
    // Sound's constructor pre-seeds non-zero DETUNE defaults (not 0.0).
    {
        Sound sound;
        const double before = sound.getParam(DETUNE_SPREAD);
        sound.setDetune(/*direction=*/0.5, /*spread=*/1.5, /*velocity=*/0.2);
        expectNear(sound.getParam(DETUNE_SPREAD), before,
                   "out-of-range spread must be rejected, leaving the param untouched");
    }
    {
        Sound sound;
        const double before = sound.getParam(DETUNE_DIRECTION);
        sound.setDetune(/*direction=*/0.0, /*spread=*/0.5, /*velocity=*/0.2);
        expectNear(sound.getParam(DETUNE_DIRECTION), before,
                   "zero direction is not a valid sign and must be rejected");
    }
    {
        Sound sound;
        const double before = sound.getParam(DETUNE_DIRECTION);
        sound.setDetune(/*direction=*/std::numeric_limits<double>::quiet_NaN(),
                         /*spread=*/0.5, /*velocity=*/0.2);
        expectNear(sound.getParam(DETUNE_DIRECTION), before,
                   "non-finite direction must be rejected, leaving the param untouched");
    }
    {
        Sound sound;
        const double before = sound.getParam(DETUNE_VELOCITY);
        sound.setDetune(/*direction=*/0.5, /*spread=*/0.2, /*velocity=*/-2.0);
        expectNear(sound.getParam(DETUNE_VELOCITY), before,
                   "out-of-range velocity must be rejected, leaving the param untouched");
    }
    {
        // All-zero is a silent no-op sentinel.
        Sound sound;
        const double before = sound.getParam(DETUNE_SPREAD);
        sound.setDetune(0.0, 0.0, 0.0);
        expectNear(sound.getParam(DETUNE_SPREAD), before,
                   "all-zero sentinel should not error, crash, or change existing params");
    }
}

// spatialize_MultiTrack: output channels should equal the average of all input tracks.
void testSpatializerMultiTrackComposite()
{
    constexpr m_sample_count_type sampleCount = 4;
    constexpr m_rate_type samplingRate = 44100;
    constexpr int numOutputTracks = 2;
    const float samplesA[sampleCount] = {1.0f, 2.0f, -1.0f, 0.5f};
    const float samplesB[sampleCount] = {0.0f, -2.0f, 3.0f, 1.0f};

    MultiTrack input;
    Track* trackA = new Track(sampleCount, samplingRate, true);
    Track* trackB = new Track(sampleCount, samplingRate, true);
    for (m_sample_count_type i = 0; i < sampleCount; i++) {
        trackA->getWave()[i] = samplesA[i];
        trackB->getWave()[i] = samplesB[i];
    }
    input.add(trackA);
    input.add(trackB);

    Spatializer spatializer;
    MultiTrack* result = spatializer.spatialize_MultiTrack(
        input, numOutputTracks, sampleCount, samplingRate);

    expect(result->size() == numOutputTracks,
           "spatialize_MultiTrack output channel count should match numTracks");
    for (int c = 0; c < numOutputTracks && c < result->size(); c++) {
        SoundSample& outWave = result->get(c)->getWave();
        for (m_sample_count_type i = 0; i < sampleCount; i++) {
            const double expected =
                (samplesA[i] + samplesB[i]) / numOutputTracks;
            expectNear(outWave[i], expected,
                       "channel " + std::to_string(c) + " sample " + std::to_string(i)
                           + " should be the average of the input tracks");
        }
    }
    delete result;
}

// The basic spatializer spreads one track evenly over every channel, and each
// channel is its own copy (changing one leaves the others alone).
void testSpatializerSpreadsTrackOverIndependentChannels()
{
    constexpr m_sample_count_type sampleCount = 4;
    const float samples[sampleCount] = {1.0f, -2.0f, 3.0f, 0.5f};
    Track input(sampleCount, 44100, true);
    for (m_sample_count_type i = 0; i < sampleCount; i++)
        input.getWave()[i] = samples[i];

    for (int channels : {1, 2, 3}) {
        Spatializer spatializer;
        std::unique_ptr<MultiTrack> result(spatializer.spatialize_Track(input, channels));
        const std::string label = std::to_string(channels) + " channel(s)";
        expect(result->size() == channels, label + ": wrong channel count");
        if (result->size() != channels)
            continue;
        for (int c = 0; c < channels; c++)
            for (m_sample_count_type i = 0; i < sampleCount; i++)
                expectNear(result->get(c)->getWave()[i], samples[i] / channels,
                           label + ": channel " + std::to_string(c) + " sample "
                               + std::to_string(i));
        result->get(channels - 1)->getWave()[0] = 99.0f;
        for (int c = 0; c + 1 < channels; c++)
            expectNear(result->get(c)->getWave()[0], samples[0] / channels,
                       label + ": channel " + std::to_string(c)
                           + " changed when the last channel was changed");
    }
    expectNear(input.getWave()[0], samples[0], "the input track must not change");
}

// Reverb keeps its own copy of the reverb-amount envelope: deleting the
// caller's envelope right after making the Reverb must not change what it
// produces. It's compared with the same Reverb whose envelope stays alive.
// (This used to only check that nothing crashed.) -- Tony Chai, 2026
void testReverbOwnsItsOwnEnvelopeCopy()
{
    auto makeAmount = [] {
        vector<xy_point> points = {xy_point(0.0f, 0.5f), xy_point(1.0f, 0.5f)};
        envelope_segment seg{};
        seg.interType = LINEAR;
        seg.lengthType = FLEXIBLE;
        seg.timeValue = 1.0f;
        vector<envelope_segment> segs = {seg};
        return new Envelope(points, segs);
    };
    // A click followed by silence, so the reverb tail is easy to see.
    Track click(4410, 44100, true);
    click.getWave()[0] = 1.0f;

    Envelope* keptAmount = makeAmount();
    Reverb reference(keptAmount, 0.5f, 0.7f, 0.03f, 44100);
    Envelope* deletedAmount = makeAmount();
    Reverb reverb(deletedAmount, 0.5f, 0.7f, 0.03f, 44100);
    delete deletedAmount;

    std::unique_ptr<Track> expected(&reference.do_reverb_Track(click));
    std::unique_ptr<Track> actual(&reverb.do_reverb_Track(click));
    delete keptAmount;

    SoundSample& e = expected->getWave();
    SoundSample& a = actual->getWave();
    double tail = 0.0;
    for (m_sample_count_type i = 1; i < e.getSampleCount(); i++)
        tail = std::max(tail, std::abs(static_cast<double>(e[i])));
    expect(tail > 1e-4, "the reverb added no tail after the click");
    if (a.getSampleCount() != e.getSampleCount()) {
        expect(false, "output has " + std::to_string(a.getSampleCount())
                          + " samples instead of " + std::to_string(e.getSampleCount()));
        return;
    }
    for (m_sample_count_type i = 0; i < e.getSampleCount(); i++)
        expectNear(a[i], e[i], "sample " + std::to_string(i)
                                   + " changed when the caller's envelope was deleted");
}

// The reverb's six comb filters run over whole blocks (do_filter_sum). Each
// sample must have the same bits as calling every filter's do_filter in turn
// and averaging, also when the input comes in pieces, for delays shorter than
// a block, and for another number of filters. -- Tony Chai, 2026
void testCombFilterBlocksMatchSampleBySample()
{
    const std::vector<std::vector<long>> delays = {
        {2205, 2469, 2690, 2998, 3175, 3439}, // Reverb's at 44.1 kHz
        {1, 2, 3, 5, 7, 11},                  // shorter than any block
        {512, 511, 513, 1024, 100, 2000},     // around the block's length
        {300, 700, 90},                       // three filters
    };
    const std::vector<float> in = testSignal(20000, 1);
    for (size_t set = 0; set < delays.size(); set++) {
        const int count = (int) delays[set].size();
        std::vector<std::unique_ptr<LPCombFilter>> single, block;
        std::vector<LPCombFilter*> filters;
        for (int f = 0; f < count; f++) {
            const float gain = 0.46f + 0.02f * f, lowPass = 0.2f - 0.01f * f;
            single.push_back(std::make_unique<LPCombFilter>(gain, delays[set][f], lowPass));
            block.push_back(std::make_unique<LPCombFilter>(gain, delays[set][f], lowPass));
            filters.push_back(block.back().get());
        }
        const std::string what = "delay set " + std::to_string(set);
        // Twice: the second time after reset(), which must empty the filters.
        for (int pass = 0; pass < 2; pass++) {
            std::vector<float> expected(in.size()), actual(in.size());
            for (size_t i = 0; i < in.size(); i++) {
                float y = single[0]->do_filter(in[i]);
                for (int f = 1; f < count; f++) y += single[f]->do_filter(in[i]);
                expected[i] = y / (float) count;
            }
            long at = 0;
            for (long piece : {1L, 700L, 4096L, 15203L}) {
                LPCombFilter::do_filter_sum(filters.data(), count, &in[at], &actual[at], piece);
                at += piece;
            }
            expectSameBits(actual.data(), expected.data(), (long) in.size(),
                           what + (pass == 0 ? "" : " after reset()"));
            for (int f = 0; f < count; f++) {
                single[f] = std::make_unique<LPCombFilter>(0.46f + 0.02f * f, delays[set][f],
                                                           0.2f - 0.01f * f);
                block[f]->reset();
            }
        }
    }
}

// The same for the reverb's all-pass filter (do_filter_block).
void testAllPassFilterBlocksMatchSampleBySample()
{
    const std::vector<float> in = testSignal(20000, 2);
    for (long delay : {1L, 3L, 512L, 7761L, 30000L}) {
        AllPassFilter block(0.7f, delay);
        for (int pass = 0; pass < 2; pass++) {
            AllPassFilter single(0.7f, delay);
            std::vector<float> expected(in.size()), actual(in.size());
            for (size_t i = 0; i < in.size(); i++) expected[i] = single.do_filter(in[i]);
            long at = 0;
            for (long piece : {1L, 700L, 4096L, 15203L}) {
                block.do_filter_block(&in[at], &actual[at], piece);
                at += piece;
            }
            expectSameBits(actual.data(), expected.data(), (long) in.size(),
                           "delay " + std::to_string(delay) + (pass == 0 ? "" : " after reset()"));
            block.reset();
        }
    }
}

// Sound(numPartials, freq) should handle numPartials <= 0 safely, not crash.
void testSoundInvalidPartialCountIsSafe()
{
    Sound zero(0, 440.0);
    expect(zero.size() == 0, "Sound(0, freq) should safely produce zero partials, not crash");

    Sound negative(-3, 440.0);
    expect(negative.size() == 0, "Sound(negative, freq) should safely produce zero partials, not crash");

    Sound valid(4, 440.0);
    expect(valid.size() == 4, "Sound(4, freq) should produce exactly 4 partials");
}

// A flat two-point envelope should read back the same constant value everywhere.
void testEnvelopeConstantValueInterpolation()
{
    vector<xy_point> points = {xy_point(0.0f, 0.3f), xy_point(1.0f, 0.3f)};
    envelope_segment seg{};
    seg.interType = LINEAR;
    seg.lengthType = FLEXIBLE;
    seg.timeValue = 1.0f;
    vector<envelope_segment> segs = {seg};

    Envelope envelope(points, segs);

    const double totalLength = 1.0;
    expectNear(envelope.getValue(0.0, totalLength), 0.3,
               "flat envelope should read its constant value at the start");
    expectNear(envelope.getValue(0.5, totalLength), 0.3,
               "flat envelope should read its constant value at the midpoint");
    expectNear(envelope.getValue(1.0, totalLength), 0.3,
               "flat envelope should read its constant value at the end (the exact-endpoint fast path)");
}

// normalize() should turn rows into proper distributions; nextSample() should be stateful.
void testMarkovModelNormalizeAndSample()
{
    // Distinct int payloads so a returned value identifies the sampled state.
    MarkovModel<int> model;
    model.from_str(
        "3 "
        "10 20 30 "  // stateValues
        "2 2 0 "     // initialDistribution (unnormalized, sums to 4)
        "1 1 0 "     // row 0 (unnormalized, sums to 2)
        "0 0 0 "     // row 1 (all zero -> must become uniform)
        "0 0 1 "     // row 2 (already normalized)
    );
    model.normalize();

    expect(model.getStateSize() == 3, "state size should be preserved by from_str");

    expectNear(model.getInitialProbability(0), 0.5, "initial[0] should normalize to 0.5");
    expectNear(model.getInitialProbability(1), 0.5, "initial[1] should normalize to 0.5");
    expectNear(model.getInitialProbability(2), 0.0, "initial[2] should stay 0.0");

    expectNear(model.getTransitionProbability(0, 0), 0.5, "row 0 should normalize to sum 1");
    expectNear(model.getTransitionProbability(0, 1), 0.5, "row 0 should normalize to sum 1");
    expectNear(model.getTransitionProbability(1, 0), 1.0 / 3.0, "all-zero row should become uniform");
    expectNear(model.getTransitionProbability(1, 1), 1.0 / 3.0, "all-zero row should become uniform");
    expectNear(model.getTransitionProbability(1, 2), 1.0 / 3.0, "all-zero row should become uniform");
    expectNear(model.getTransitionProbability(2, 2), 1.0, "already-normalized row should be unchanged");

    expect(model.nextSample(0.1) == 10, "first sample should draw from the initial distribution");
    expect(model.nextSample(0.9) == 20, "second sample should draw from the transition row instead");
}

// Pan should split a signal across channels by each channel's distance from
// the (constant) pan position. Tony Chai, 2026
void testPanCenteredAcrossThreeChannels()
{
    Constant panValue(0.5f);
    Pan pan(panValue);

    Track track(4, 44100, true);
    for (m_sample_count_type i = 0; i < 4; i++) track.getWave()[i] = 2.0f;

    MultiTrack* result = pan.spatialize_Track(track, 3);
    expect(result->size() == 3, "Pan should produce exactly numTracks channels");

    const double expectedScale[3] = {0.5, 1.0, 0.5};
    for (int c = 0; c < 3; c++) {
        SoundSample& wave = result->get(c)->getWave();
        for (m_sample_count_type i = 0; i < 4; i++) {
            expectNear(wave[i], expectedScale[c] * 2.0,
                       "channel " + std::to_string(c) + " sample " + std::to_string(i)
                           + ": centered pan should scale each channel by its distance from center");
        }
    }
    delete result;
}

// Pan spatializes a sound of several channels in one pass over blocks. The
// result must have the same bits as going sample by sample: each channel's
// scale from the next pan value, then every input added on in turn. For
// moving and fixed pans. (The sums here are written as in Pan.cpp: compilers
// for ARM do such a multiply and add in one step, with one rounding.)
// -- Tony Chai, 2026
void testPanOfSeveralTracksMatchesSampleBySample()
{
    const bool tracking = Track::amplitudeTrackingEnabled();
    Track::setAmplitudeTracking(false); // the single pass is for wave-only tracks
    vector<xy_point> points = {xy_point(0.0f, 0.1f), xy_point(0.3f, 1.0f), xy_point(1.0f, 0.0f)};
    envelope_segment seg{};
    seg.interType = LINEAR;
    seg.lengthType = FLEXIBLE;
    seg.timeValue = 1.0f;
    vector<envelope_segment> linear = {seg, seg};
    seg.interType = EXPONENTIAL;
    vector<envelope_segment> mixed = {linear[0], seg};
    Envelope ramp(points, linear), curve(points, mixed);
    Constant fixed(0.25f);
    const long n = 5000; // not a whole number of blocks
    MultiTrack input;
    for (unsigned t = 0; t < 2; t++) {
        Track* track = new Track(n, 44100, true);
        const std::vector<float> signal = testSignal(n, 3 + t);
        std::copy(signal.begin(), signal.end(), &track->getWave()[0]);
        input.add(track);
    }
    struct Case { DynamicVariable* pan; const char* name; };
    for (const Case& c : {Case{&ramp, "linear pan"}, Case{&curve, "exponential pan"},
                          Case{&fixed, "fixed pan"}})
        for (int channels : {2, 3}) {
            Pan pan(*c.pan);
            std::unique_ptr<MultiTrack> actual(pan.spatialize_MultiTrack(input, channels, n, 44100));
            std::unique_ptr<DynamicVariable> values(c.pan->clone());
            values->setSamplingRate(44100);
            values->setDuration(float(n) / 44100.0f);
            for (int k = 0; k < channels; k++) {
                Iterator<m_value_type> value = values->valueIterator();
                const float position = float(k) / float(channels - 1);
                std::vector<float> expected((size_t) n);
                for (long i = 0; i < n; i++) {
                    float scale = (float) (1.0 - std::fabs(position - value.next()));
                    if (scale > 1.0) scale = 1.0;
                    if (scale < 0.0) scale = 0.0;
                    float sample = 0;
                    for (int t = 0; t < input.size(); t++)
                        sample += scale * input.get(t)->getWave()[i];
                    expected[(size_t) i] = sample;
                }
                expectSameBits(&actual->get(k)->getWave()[0], expected.data(), n,
                               std::string(c.name) + ", channel " + std::to_string(k) + " of "
                                   + std::to_string(channels));
            }
        }
    Track::setAmplitudeTracking(tracking);
}

// Regression test: panning to a single output channel divided by
// numTracks-1 (== 0), silently filling the channel with NaN. Tony Chai, 2026
void testPanSingleChannelIsUnscaled()
{
    Constant panValue(0.5f);
    Pan pan(panValue);

    Track track(4, 44100, true);
    for (m_sample_count_type i = 0; i < 4; i++) track.getWave()[i] = 2.0f;

    MultiTrack* result = pan.spatialize_Track(track, 1);
    expect(result->size() == 1, "Pan with numTracks=1 should still produce one channel");
    SoundSample& wave = result->get(0)->getWave();
    for (m_sample_count_type i = 0; i < 4; i++) {
        expect(!std::isnan(wave[i]), "sample " + std::to_string(i)
                                         + ": single-channel pan must not produce NaN");
        expectNear(wave[i], 2.0, "sample " + std::to_string(i)
                                     + ": single-channel pan should pass the signal through unscaled");
    }
    delete result;
}

// An out-of-range state should throw a catchable exception, not abort the process.
void testMarkovModelInvalidStateThrows()
{
    MarkovModel<int> model(2);
    model.normalize();

    bool threw = false;
    try {
        model.getTransitionProbabilities(5); // out of range for a 2-state model
    } catch (const std::out_of_range&) {
        threw = true;
    }
    expect(threw,
           "querying an out-of-range state must throw a catchable exception, not abort the process");
}

// Renders a one-partial 440 Hz sound lasting 1 second into 2 channels and
// checks the audio itself: each channel holds exactly 1 second of samples,
// none of them NaN or infinite, the sound isn't silent, and its pitch is
// 440 Hz (counted as upward zero crossings). -- Tony Chai, 2026
void testSoundRendersItsPitchAndLength()
{
    constexpr m_rate_type rate = 44100;
    constexpr double frequency = 440.0;
    Sound sound(1, frequency);
    sound.setParam(DURATION, 1.0);
    std::unique_ptr<MultiTrack> rendered(sound.render(2, rate));
    expect(rendered->size() == 2, "expected 2 channels, got "
                                      + std::to_string(rendered->size()));
    for (int c = 0; c < rendered->size(); c++) {
        const std::string channel = "channel " + std::to_string(c);
        SoundSample& wave = rendered->get(c)->getWave();
        expect(wave.getSampleCount() == rate,
               channel + ": expected " + std::to_string(rate) + " samples (1 second), got "
                   + std::to_string(wave.getSampleCount()));
        long long badSamples = 0;
        int upwardCrossings = 0;
        double peak = 0.0;
        for (m_sample_count_type i = 0; i < wave.getSampleCount(); i++) {
            const double value = wave[i];
            if (!std::isfinite(value)) {
                ++badSamples;
                continue;
            }
            peak = std::max(peak, std::abs(value));
            if (i > 0 && wave[i - 1] < 0 && value >= 0)
                ++upwardCrossings;
        }
        expect(badSamples == 0, channel + ": " + std::to_string(badSamples)
                                    + " NaN/infinite samples");
        expect(peak > 1e-4, channel + ": the sound is silent (peak "
                                + std::to_string(peak) + ")");
        // A 440 Hz wave crosses zero upward 440 times a second; allow one
        // either way for where the wave starts and ends.
        expect(std::abs(upwardCrossings - 440) <= 1,
               channel + ": pitch should be 440 Hz, but the wave crossed zero upward "
                   + std::to_string(upwardCrossings) + " times in 1 second");
    }
}

// The Score settings the Score tests mix with.
constexpr m_rate_type scoreRate = 44100;
constexpr int scoreChannels = 2;

// A long piece of many short sounds, like Prof. Tipei's pieces of thousands of
// tiny sounds: 160 sounds of 0.03 s, one every 1/16 s, so about 10 s long. The
// Score's buffer has to grow many times while it mixes (it starts at 1 s), and
// the result must still be exactly the piece: as long as the last sound's end
// (within one sample), with every sound added in at its start time. Each sound
// has its own pitch, so one landing in the wrong place shows up. (The
// buffer used to be remade and the whole piece copied for almost every sound;
// it now grows in big steps and is cut to the piece's length at the end.)
// -- Tony Chai, 2026
void testALongPieceOfShortSoundsMixesExactly()
{
    constexpr int count = 160;
    constexpr double duration = 0.03;
    const bool amplitudeTrackingBefore = Track::amplitudeTrackingEnabled();
    auto makeSound = [&](int k) {
        Sound* sound = new Sound(1, static_cast<m_value_type>(220 + 7 * k));
        sound->setParam(DURATION, static_cast<m_value_type>(duration));
        sound->setParam(START_TIME, static_cast<m_value_type>(k / 16.0));
        return sound;
    };

    // Where the piece ends, and the reference: each sound rendered on its own
    // and added up in double precision at its start sample.
    double pieceEnd = 0.0;
    std::vector<std::vector<double>> reference(scoreChannels);
    for (int k = 0; k < count; k++) {
        std::unique_ptr<Sound> sound(makeSound(k));
        pieceEnd = std::max(pieceEnd, k / 16.0 + static_cast<double>(sound->getTotalDuration()));
        std::unique_ptr<MultiTrack> alone(sound->render(scoreChannels, scoreRate));
        const m_sample_count_type start = static_cast<m_sample_count_type>(k / 16.0 * scoreRate);
        for (int c = 0; c < scoreChannels; c++) {
            SoundSample& wave = alone->get(c)->getWave();
            if (reference[c].size() < static_cast<size_t>(start + wave.getSampleCount()))
                reference[c].resize(start + wave.getSampleCount(), 0.0);
            for (m_sample_count_type i = 0; i < wave.getSampleCount(); i++)
                reference[c][start + i] += wave[i];
        }
    }
    const double pieceSamples = pieceEnd * scoreRate;

    std::unique_ptr<MultiTrack> mix;
    {
        Score score(1, scoreChannels, scoreRate);
        for (int k = 0; k < count; k++)
            score.add(makeSound(k));  // the Score deletes each sound once rendered
        mix.reset(score.doneAddingSounds());
    }
    Track::setAmplitudeTracking(amplitudeTrackingBefore);

    expect(mix->size() == scoreChannels, "expected " + std::to_string(scoreChannels)
                                             + " channels, got " + std::to_string(mix->size()));
    for (int c = 0; c < mix->size() && c < scoreChannels; c++) {
        SoundSample& wave = mix->get(c)->getWave();
        const std::string channel = "channel " + std::to_string(c);
        expect(std::abs(wave.getSampleCount() - pieceSamples) <= 1.0,
               channel + ": the mix has " + std::to_string(wave.getSampleCount())
                   + " samples, but the piece is " + std::to_string(pieceSamples)
                   + " samples long (it should end where the last sound ends)");
        double peak = 0.0, worst = 0.0;
        m_sample_count_type worstAt = 0;
        for (m_sample_count_type i = 0; i < wave.getSampleCount(); i++) {
            const double expected =
                i < static_cast<m_sample_count_type>(reference[c].size()) ? reference[c][i] : 0.0;
            peak = std::max(peak, std::abs(expected));
            if (std::abs(wave[i] - expected) > worst) {
                worst = std::abs(wave[i] - expected);
                worstAt = i;
            }
        }
        expect(peak > 1e-4, channel + ": the reference is silent, so the comparison proves nothing");
        // Same limit as testScoreMixesTheSameWayEveryTime: far above float
        // rounding, far below one misplaced or missing sound.
        expect(worst <= 1e-5 * peak, channel + ": the mix isn't the sounds added at their "
                                         "start times (off by " + std::to_string(worst)
                                         + " at sample " + std::to_string(worstAt)
                                         + ", peak " + std::to_string(peak) + ")");
    }
}

// Expects two mixes to be identical down to the last bit, and says how many
// samples differ (and the first few) if they aren't.
void expectIdenticalMix(MultiTrack& actual, MultiTrack& expected, const std::string& what)
{
    if (actual.size() != expected.size()) {
        expect(false, what + ": " + std::to_string(actual.size()) + " channels instead of "
                          + std::to_string(expected.size()));
        return;
    }
    for (int c = 0; c < expected.size(); c++) {
        SoundSample& a = actual.get(c)->getWave();
        SoundSample& e = expected.get(c)->getWave();
        const std::string channel = what + ": channel " + std::to_string(c);
        if (a.getSampleCount() != e.getSampleCount()) {
            expect(false, channel + " has " + std::to_string(a.getSampleCount())
                              + " samples instead of " + std::to_string(e.getSampleCount()));
            continue;
        }
        long long differing = 0;
        std::string firstFew;
        for (m_sample_count_type i = 0; i < e.getSampleCount(); i++) {
            if (a[i] != e[i] && differing++ < 3)
                firstFew += " sample " + std::to_string(i) + " (" + std::to_string(a[i])
                            + " vs " + std::to_string(e[i]) + ")";
        }
        expect(differing == 0, channel + ": " + std::to_string(differing)
                                   + " samples differ, e.g." + firstFew);
    }
}

// The overlapping sounds the Score tests mix: sound k has 3 partials at
// 220 + 31k Hz, lasts 0.25 s, and starts at k/16 s, so about four sound at
// once. k/16 s is a whole number of quarter-samples at 44100 Hz, so where
// each sound lands is exact (no rounding to argue about).
constexpr int scoreSoundCount = 16;

Sound* makeScoreSound(int k)
{
    Sound* sound = new Sound(3, static_cast<m_value_type>(220 + 31 * k));
    sound->setParam(DURATION, 0.25);
    sound->setParam(START_TIME, static_cast<m_value_type>(k / 16.0));
    return sound;
}

// Mixes all the score sounds with a Score using `threads` render threads.
std::unique_ptr<MultiTrack> mixScore(int threads)
{
    Score score(threads, scoreChannels, scoreRate);
    for (int k = 0; k < scoreSoundCount; k++)
        score.add(makeScoreSound(k));  // the Score deletes each sound once rendered
    return std::unique_ptr<MultiTrack>(score.doneAddingSounds());
}

// A Score must give the same mix every time, whatever the number of render
// threads, and that mix must be every sound added in at its start time.
// Floating-point sums depend on the order they're added in, and the Score
// used to mix sounds in whatever order the threads finished them, so
// the same piece could come out a few bits different from run to run.
// This test runs the Score's real threads (1 and 4 of them, 3 runs each),
// which no other test does: the CMOD example projects use 1 thread.
// -- Tony Chai, 2026
void testScoreMixesTheSameWayEveryTime()
{
    // Building a Score switches Track's amplitude tracking for its clipping
    // mode; put it back afterwards so later tests aren't affected.
    const bool amplitudeTrackingBefore = Track::amplitudeTrackingEnabled();

    // The reference: each sound rendered on its own, added up in double
    // precision at its start sample.
    const m_sample_count_type lastEnd = static_cast<m_sample_count_type>(
        ((scoreSoundCount - 1) / 16.0 + 0.25) * scoreRate);
    std::vector<std::vector<double>> reference(scoreChannels, std::vector<double>(lastEnd, 0.0));
    for (int k = 0; k < scoreSoundCount; k++) {
        std::unique_ptr<Sound> sound(makeScoreSound(k));
        std::unique_ptr<MultiTrack> alone(sound->render(scoreChannels, scoreRate));
        const m_sample_count_type start =
            static_cast<m_sample_count_type>(k / 16.0 * scoreRate);
        for (int c = 0; c < scoreChannels; c++) {
            SoundSample& wave = alone->get(c)->getWave();
            for (m_sample_count_type i = 0;
                 i < wave.getSampleCount() && start + i < lastEnd; i++)
                reference[c][start + i] += wave[i];
        }
    }

    std::unique_ptr<MultiTrack> first = mixScore(1);
    Track::setAmplitudeTracking(amplitudeTrackingBefore);

    // The first mix holds every sound, each at its start time.
    expect(first->size() == scoreChannels, "expected " + std::to_string(scoreChannels)
                                               + " channels, got "
                                               + std::to_string(first->size()));
    for (int c = 0; c < first->size() && c < scoreChannels; c++) {
        SoundSample& wave = first->get(c)->getWave();
        const std::string channel = "1 thread, channel " + std::to_string(c);
        expect(wave.getSampleCount() >= lastEnd,
               channel + ": the mix has " + std::to_string(wave.getSampleCount())
                   + " samples, too short for the last sound (ends at sample "
                   + std::to_string(lastEnd) + ")");
        double peak = 0.0, worst = 0.0;
        m_sample_count_type worstAt = 0;
        for (m_sample_count_type i = 0; i < wave.getSampleCount(); i++) {
            const double expected = i < lastEnd ? reference[c][i] : 0.0;
            peak = std::max(peak, std::abs(expected));
            if (std::abs(wave[i] - expected) > worst) {
                worst = std::abs(wave[i] - expected);
                worstAt = i;
            }
        }
        expect(peak > 1e-4, channel + ": the reference is silent, so the comparison proves nothing");
        // The Score adds in float, the reference in double. A sound with no
        // loudness set peaks in the hundreds, where float rounding is about
        // 1e-4, so the limit scales with the peak: 1e-5 of it is well above
        // that rounding and far below one misplaced or missing sound.
        expect(worst <= 1e-5 * peak, channel + ": the mix isn't the sounds added at their "
                                         "start times (off by " + std::to_string(worst)
                                         + " at sample " + std::to_string(worstAt)
                                         + ", peak " + std::to_string(peak) + ")");
    }

    // Every later mix, with 1 or 4 threads, is bit-for-bit the same.
    for (int threads : {1, 4}) {
        for (int run = 1; run <= 3; run++) {
            if (threads == 1 && run == 1)
                continue;  // that's `first`
            std::unique_ptr<MultiTrack> again = mixScore(threads);
            Track::setAmplitudeTracking(amplitudeTrackingBefore);
            expectIdenticalMix(*again, *first,
                               std::to_string(threads) + " thread(s), run "
                                   + std::to_string(run) + " vs the first 1-thread run");
        }
    }
}

// A piece must not depend on how fast it is composed compared with how fast
// it renders, which changes with the number of threads and the computer. The
// same 60 sounds are given to the Score all at once, and then one at a time
// with each one mixed before the next arrives. The sounds start 300 s
// into the piece and are whole numbers of samples long, so rounding puts 21 of
// the sounds' last samples just past the length the Score works out for them; that
// sample used to be cut unless a later sound had already made the piece
// longer. -- Tony Chai, 2026
void testMixDoesNotDependOnHowFastSoundsArrive()
{
    const bool amplitudeTrackingBefore = Track::amplitudeTrackingEnabled();
    constexpr int soundCount = 60;
    constexpr m_rate_type rate = 22050;
    auto mixPiece = [](bool oneAtATime) {
        Score score(1, 1, rate);
        for (int k = 0; k < soundCount; k++) {
            auto sound = std::make_unique<Sound>(1, static_cast<m_value_type>(220.0));
            sound->setParam(START_TIME, static_cast<m_value_type>(300.0 + k * 605.0 / rate));
            sound->setParam(DURATION, static_cast<m_value_type>(441.0 / rate));
            sound->setParam(LOUDNESS, -1.0);
            score.add(sound.release());  // the Score deletes each sound once rendered
            if (oneAtATime)  // far longer than rendering and mixing 0.02 s takes
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return std::unique_ptr<MultiTrack>(score.doneAddingSounds());
    };
    const std::unique_ptr<MultiTrack> together = mixPiece(false);
    const std::unique_ptr<MultiTrack> separately = mixPiece(true);
    expectIdenticalMix(*separately, *together, "sounds arriving one at a time vs all at once");
    Track::setAmplitudeTracking(amplitudeTrackingBefore);
}

// ---------------------------------------------------------------------------
// How many sounds are in memory at once, and the warning when there may be too
// little memory for them (RenderMemory.h). -- Tony Chai, 2026

// Every thread must have a place for its sound, or it has nothing to do. With
// few threads the number stays 20, so those pieces need no more memory.
void testEveryThreadHasAPlaceForItsSound()
{
    for (int threads : {1, 4, 10})
        expect(render_memory::places(threads) == 20,
               std::to_string(threads) + " threads: expected 20 places, got "
                   + std::to_string(render_memory::places(threads)));
    for (int threads : {11, 20, 21, 32, 64, 256})
        expect(render_memory::places(threads) > threads,
               std::to_string(threads) + " threads: expected more places than threads, got "
                   + std::to_string(render_memory::places(threads)));
}

// 100 sounds of a million samples, 2 channels, 4 bytes per sample. A finished
// sound takes 8 MB (2 tracks), and one being rendered 24 MB (6 tracks).
void testMemoryNeededGrowsWithTheThreads()
{
    const std::deque<std::uint64_t> sounds(100, 1000000);
    auto expectBytes = [](std::uint64_t actual, std::uint64_t expected, const std::string& what) {
        expect(actual == expected, what + ": expected " + std::to_string(expected)
                                       + " bytes, got " + std::to_string(actual));
    };
    // 20 places: 4 rendering and 16 finished; 64 places: 32 of each.
    expectBytes(render_memory::bytesNeeded(sounds, 4, 2, false), 224000000, "4 threads");
    expectBytes(render_memory::bytesNeeded(sounds, 32, 2, false), 1024000000, "32 threads");
    expectBytes(render_memory::bytesNeeded(sounds, 4, 2, true), 448000000,
                "4 threads, with amplitude tracks");
    // Only the latest sounds can be in memory together, and a piece of 3
    // sounds never needs more than those 3.
    std::deque<std::uint64_t> longOneFirst(20, 1000000);
    longOneFirst.push_front(500000000);
    expectBytes(render_memory::bytesNeeded(longOneFirst, 4, 2, false), 224000000,
                "a long sound that is already done");
    expectBytes(render_memory::bytesNeeded({1000000, 1000000, 1000000}, 32, 2, false),
                72000000, "3 sounds with 32 threads");
}

// The warning names a thread count that fits, and that is the largest one.
void testMemoryWarningSuggestsThreadsThatFit()
{
    const std::deque<std::uint64_t> sounds(100, 1000000);
    auto warningFor = [&](int threads, std::uint64_t piece, std::uint64_t available) {
        return render_memory::warning(sounds, threads, 2, false, piece, available);
    };
    // 32 threads need 1024 MB for these sounds (see the test above).
    expect(warningFor(32, 0, 1024000000).empty(), "enough memory: expected no warning, got \""
               + warningFor(32, 0, 1024000000) + "\"");
    expect(warningFor(32, 0, 0).empty(), "unknown memory: expected no warning, got \""
               + warningFor(32, 0, 0) + "\"");
    expect(!warningFor(32, 1, 1024000000).empty(),
           "the piece itself also needs memory: expected a warning, got none");

    // n threads (over 10) need n * 32 MB here: 15 fit in 500 MB, 16 don't.
    const std::string tooMany = warningFor(32, 0, 500000000);
    expect(tooMany.find("32 threads") != std::string::npos
               && tooMany.find("Number of Threads to 15 or less") != std::string::npos,
           "32 threads with 500 MB: expected a suggestion of 15 threads, got \"" + tooMany + "\"");

    // While sounds render on a GPU there are twice as many threads: 7 become 14
    // and fit in 500 MB, 8 become 16 and don't. The text names the project's
    // own number. One thread stays one.
    auto gpuWarningFor = [&](int threads, std::uint64_t available) {
        return render_memory::warning(sounds, threads, 2, false, 0, available, true);
    };
    const std::string withGpu = gpuWarningFor(32, 500000000);
    expect(withGpu.find("32 threads") != std::string::npos
               && withGpu.find("Number of Threads to 7 or less") != std::string::npos,
           "32 threads and a GPU with 500 MB: expected a suggestion of 7 threads, got \""
               + withGpu + "\"");
    expect(gpuWarningFor(7, 500000000).empty(), "7 threads and a GPU with 500 MB: expected no "
               "warning, got \"" + gpuWarningFor(7, 500000000) + "\"");
    expect(gpuWarningFor(1, 176000000).empty(), "1 thread and a GPU with 176 MB: expected no "
               "warning, got \"" + gpuWarningFor(1, 176000000) + "\"");

    // One thread needs 176 MB, so no thread count helps with 100 MB.
    for (int threads : {1, 8}) {
        const std::string noneFit = warningFor(threads, 0, 100000000);
        expect(noneFit.find("Sample Rate") != std::string::npos
                   && noneFit.find("Number of Threads") == std::string::npos,
               std::to_string(threads) + " thread(s) with 100 MB: expected advice other than "
                   "fewer threads, got \"" + noneFit + "\"");
    }
}

// A real Score warns once when memory is short, not at all when there is
// plenty, and mixes the same audio either way.
void testScoreWarnsOnceWhenMemoryIsShort()
{
    const bool amplitudeTrackingBefore = Track::amplitudeTrackingEnabled();
    std::string printed;
    auto mixWith = [&printed](std::uint64_t available) {
        std::ostringstream captured;
        std::streambuf* const cerrBefore = std::cerr.rdbuf(captured.rdbuf());
        Score score(4, 2, 22050);
        score.setMemoryAvailable(available);
        for (int k = 0; k < 40; k++) {
            auto sound = std::make_unique<Sound>(1, static_cast<m_value_type>(220.0));
            sound->setParam(START_TIME, static_cast<m_value_type>(k * 0.1));
            sound->setParam(DURATION, static_cast<m_value_type>(0.1));
            sound->setParam(LOUDNESS, -1.0);
            score.add(sound.release());  // the Score deletes each sound once rendered
        }
        std::unique_ptr<MultiTrack> mixed(score.doneAddingSounds());
        std::cerr.rdbuf(cerrBefore);
        printed = captured.str();
        return mixed;
    };
    auto warnings = [&printed] {
        int count = 0;
        for (size_t at = printed.find("enough free memory"); at != std::string::npos;
             at = printed.find("enough free memory", at + 1))
            count++;
        return count;
    };
    const std::unique_ptr<MultiTrack> plenty = mixWith(1000000000000);
    expect(warnings() == 0, "plenty of memory: expected no warning, got \"" + printed + "\"");
    const std::unique_ptr<MultiTrack> little = mixWith(1000);
    expect(warnings() == 1, "1000 bytes free: expected 1 warning, got "
                                + std::to_string(warnings()));
    expectIdenticalMix(*little, *plenty, "little memory vs plenty");
    Track::setAmplitudeTracking(amplitudeTrackingBefore);
}

// macOS, Windows and Linux all report their free memory. Anything between
// 10 MB and 100 TB is believable; a wrong unit would fall outside it.
void testFreeMemoryIsKnownOnThisSystem()
{
    const std::uint64_t available = render_memory::bytesAvailable();
    expect(available > 10000000 && available < 100000000000000,
           "expected between 10 MB and 100 TB of free memory, got "
               + std::to_string(available) + " bytes");
}

// ---------------------------------------------------------------------------
// Ring modulation (RING_MOD_AMP = depth, RING_MOD_RATE = Hz), added in #236.
// At depth m, a partial's amplitude is multiplied by (1 - m) + m*sin(2*pi*rate*t).
// So a 440 Hz partial ring-modulated at 100 Hz keeps (1 - m) of its 440 Hz
// tone and gains two sidebands, at 440 - 100 = 340 Hz and 440 + 100 = 540 Hz,
// each m/2 as loud as the original tone. These tests check that in the audio.
// -- Tony Chai, 2026

constexpr m_rate_type ringRate = 44100;
constexpr double ringCarrier = 440.0;
constexpr double ringModulator = 100.0;

// Renders one second of a one-partial 440 Hz sound into one channel, ring
// modulated at 100 Hz with the given depth (no ring modulation if depth < 0).
std::unique_ptr<MultiTrack> renderRingModulated(double depth)
{
    Sound sound(1, ringCarrier);
    sound.setParam(DURATION, 1.0);
    if (depth >= 0) {
        sound.setPartialParam(RING_MOD_AMP, static_cast<m_value_type>(depth));
        sound.setPartialParam(RING_MOD_RATE, static_cast<m_value_type>(ringModulator));
    }
    return std::unique_ptr<MultiTrack>(sound.render(1, ringRate));
}

// How loud the wave is at one frequency: the size of the sine at `frequency`
// Hz in its first second. Every frequency used here is a whole number of Hz,
// so the tones don't leak into each other over exactly one second.
double loudnessAt(SoundSample& wave, double frequency)
{
    const m_sample_count_type count = std::min<m_sample_count_type>(wave.getSampleCount(), ringRate);
    double re = 0.0, im = 0.0;
    for (m_sample_count_type i = 0; i < count; i++) {
        const double angle = 2.0 * M_PI * frequency * static_cast<double>(i) / ringRate;
        re += wave[i] * std::cos(angle);
        im += wave[i] * std::sin(angle);
    }
    return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(count);
}

// Checks the 340, 440 and 540 Hz content of a ring-modulated sound against
// the plain sound's 440 Hz loudness (each given as a fraction of it, +/- 0.02).
void expectRingModulationSpectrum(double depth, double expectedCarrier, double expectedSideband)
{
    std::unique_ptr<MultiTrack> plain = renderRingModulated(-1);
    std::unique_ptr<MultiTrack> modulated = renderRingModulated(depth);
    const double original = loudnessAt(plain->get(0)->getWave(), ringCarrier);
    expect(original > 1e-4, "the plain 440 Hz sound is silent, so nothing can be compared");
    if (original <= 1e-4)
        return;

    SoundSample& wave = modulated->get(0)->getWave();
    expect(wave.getSampleCount() == plain->get(0)->getWave().getSampleCount(),
           "ring modulation changed the sound's length: " + std::to_string(wave.getSampleCount())
               + " samples instead of "
               + std::to_string(plain->get(0)->getWave().getSampleCount()));
    const std::string at = "at depth " + std::to_string(depth) + ", ";
    const struct {
        double frequency;
        double expected;
        const char* what;
    } tones[] = {
        {ringCarrier, expectedCarrier, "the original 440 Hz tone"},
        {ringCarrier - ringModulator, expectedSideband, "the lower sideband (340 Hz)"},
        {ringCarrier + ringModulator, expectedSideband, "the upper sideband (540 Hz)"},
    };
    for (const auto& tone : tones) {
        const double fraction = loudnessAt(wave, tone.frequency) / original;
        expect(std::abs(fraction - tone.expected) <= 0.02,
               at + tone.what + " should be " + std::to_string(tone.expected)
                   + " as loud as the unmodulated tone, but is " + std::to_string(fraction));
    }
}

// Depth 0 must leave the sound exactly as it was, whatever the rate (every
// sound has depth 0 unless a RING_MOD modifier is used, so this guards all
// existing projects' audio).
void testRingModulationAtDepthZeroChangesNothing()
{
    std::unique_ptr<MultiTrack> plain = renderRingModulated(-1);
    std::unique_ptr<MultiTrack> depthZero = renderRingModulated(0.0);
    expectIdenticalMix(*depthZero, *plain, "depth 0 at 100 Hz vs no ring modulation");
}

// Depth 1 is classic ring modulation: the 440 Hz tone is gone, replaced by
// 340 and 540 Hz, each half as loud.
void testRingModulationAtFullDepthReplacesThePitchWithSidebands()
{
    expectRingModulationSpectrum(1.0, 0.0, 0.5);
}

// Depth 0.5 is half-and-half: half of the 440 Hz tone stays, and each
// sideband is a quarter as loud as the original tone.
void testRingModulationAtHalfDepthKeepsHalfThePitch()
{
    expectRingModulationSpectrum(0.5, 0.5, 0.25);
}

// ---------------------------------------------------------------------------
// Clipping management. ANTICLIP, SCALE and CHANNEL_SCALE must bring a mix whose
// sounds peak in the hundreds down to full scale (a peak of at most 1).
// cmod uses CHANNEL_ANTICLIP; these modes are for programs that use LASS
// directly. -- Tony Chai, 2026

// Mixes the given sounds with one Score in `mode` (1 channel) and returns the
// mix's peak. Puts Track's amplitude tracking back afterwards.
double peakOfMix(Score::ClippingManagementMode mode, const std::vector<Sound*>& sounds)
{
    const bool amplitudeTrackingBefore = Track::amplitudeTrackingEnabled();
    Score score(1, 1, 44100);
    score.setClippingManagementMode(mode);
    for (Sound* sound : sounds)
        score.add(sound);  // the Score deletes each sound once rendered
    std::unique_ptr<MultiTrack> mix(score.doneAddingSounds());
    Track::setAmplitudeTracking(amplitudeTrackingBefore);
    double peak = 0.0;
    SoundSample& wave = mix->get(0)->getWave();
    for (m_sample_count_type i = 0; i < wave.getSampleCount(); i++)
        peak = std::max(peak, static_cast<double>(std::abs(wave[i])));
    return peak;
}

Sound* clipTestSound(double frequency, double duration, double ringDepth)
{
    Sound* sound = new Sound(1, static_cast<m_value_type>(frequency));
    sound->setParam(DURATION, static_cast<m_value_type>(duration));
    sound->setParam(START_TIME, 0.0f);
    if (ringDepth > 0) {
        sound->setPartialParam(RING_MOD_AMP, static_cast<m_value_type>(ringDepth));
        sound->setPartialParam(RING_MOD_RATE, 2.0f);
    }
    return sound;
}

// Ring modulation makes a partial's amplitude negative half the time. ANTICLIP
// must still keep a ring-modulated mix at full scale (the peak was 2461
// for one sound and 4.75 for two).
void testAnticlipHandlesRingModulation()
{
    const double one = peakOfMix(Score::ANTICLIP, {clipTestSound(440, 2.0, 1.0)});
    expect(one > 1e-4 && one <= 1.0 + 1e-5,
           "one ring-modulated sound: ANTICLIP should give a peak of at most 1, got "
               + std::to_string(one));
    const double two = peakOfMix(Score::ANTICLIP,
                                 {clipTestSound(440, 2.0, 1.0), clipTestSound(660, 2.0, 0.0)});
    expect(two > 1e-4 && two <= 1.0 + 1e-5,
           "two sounds, one ring-modulated: ANTICLIP should give a peak of at most 1, got "
               + std::to_string(two));
}

// Every clipping mode must work for a piece of half a second, which never
// outgrows the Score's first buffer (SCALE, CHANNEL_SCALE and ANTICLIP
// crashed, because that buffer had no amplitude track). If this crashes, the
// last "RUN" line names this test.
void testClippingModesWorkForAShortPiece()
{
    const struct {
        Score::ClippingManagementMode mode;
        const char* name;
    } modes[] = {
        {Score::SCALE, "SCALE"},
        {Score::CHANNEL_SCALE, "CHANNEL_SCALE"},
        {Score::ANTICLIP, "ANTICLIP"},
        {Score::CHANNEL_ANTICLIP, "CHANNEL_ANTICLIP"},
    };
    for (const auto& m : modes) {
        const double peak = peakOfMix(m.mode, {clipTestSound(440, 0.5, 0.0)});
        expect(peak > 1e-4 && peak <= 1.0 + 1e-5,
               std::string(m.name) + ": a 0.5-second piece should come out at full scale "
                   "(peak above 0, at most 1), got " + std::to_string(peak));
    }
}

//----------------------------------------------------------------------------//
// LASS's random effects: amplitude and frequency transients, the noise wave
// (WAVE_TYPE 1) and DETUNE's random spread.

constexpr m_rate_type effectsRate = 44100;

// A one-second sound whose partials all play at amplitude 1: a LOUDNESS
// below 0 skips the loudness pass, so no partial is scaled. Partial i
// (counting from 1) plays at i * baseFrequency.
std::unique_ptr<Sound> equalPartials(int partialCount, double baseFrequency)
{
    auto sound = std::make_unique<Sound>(partialCount, static_cast<m_value_type>(baseFrequency));
    sound->setParam(DURATION, 1.0);
    sound->setParam(LOUDNESS, -1.0);
    return sound;
}

// Renders the sound in mono.
std::unique_ptr<MultiTrack> renderMono(Sound& sound)
{
    return std::unique_ptr<MultiTrack>(sound.render(1, effectsRate));
}

// Lets each partial of the sound have random numbers of its own for the
// effect, as applying it by PARTIAL in CMOD does.
void giveEachPartialItsOwn(Sound& sound, Partial::RandomEffect effect)
{
    for (int i = 0; i < sound.size(); i++)
        sound.get(i).setOwnRandomNumbers(effect, true);
}

// How loud the wave is at `frequency` Hz in the `width` samples from
// `start`: the size of that sine, measured through a Hann window.
double amplitudeNear(SoundSample& wave, m_sample_count_type start, int width, double frequency)
{
    double re = 0.0, im = 0.0, windowSum = 0.0;
    for (int n = 0; n < width; n++) {
        const double window = 0.5 - 0.5 * cos(2.0 * M_PI * n / (width - 1));
        const double angle = 2.0 * M_PI * frequency * n / effectsRate;
        const double x = wave[start + n];
        re += window * x * cos(angle);
        im += window * x * sin(angle);
        windowSum += window;
    }
    return 2.0 * std::sqrt(re * re + im * im) / windowSum;
}

// How loud the wave is at `frequency` Hz over time: one value every 10 ms,
// each measured over 20 ms (far shorter than a 50 ms transient).
std::vector<double> loudnessOverTime(SoundSample& wave, double frequency)
{
    constexpr int width = 882;
    constexpr int hop = 441;
    std::vector<double> values;
    for (m_sample_count_type start = 0; start + width <= wave.getSampleCount(); start += hop)
        values.push_back(amplitudeNear(wave, start, width, frequency));
    return values;
}

// How much two series rise and fall together: 1 = exactly together,
// 0 = unrelated.
double correlation(const std::vector<double>& a, const std::vector<double>& b)
{
    const size_t n = std::min(a.size(), b.size());
    double meanA = 0.0, meanB = 0.0;
    for (size_t i = 0; i < n; i++) {
        meanA += a[i];
        meanB += b[i];
    }
    meanA /= n;
    meanB /= n;
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (size_t i = 0; i < n; i++) {
        ab += (a[i] - meanA) * (b[i] - meanB);
        aa += (a[i] - meanA) * (a[i] - meanA);
        bb += (b[i] - meanB) * (b[i] - meanB);
    }
    return (aa > 0.0 && bb > 0.0) ? ab / std::sqrt(aa * bb) : 0.0;
}

double rms(SoundSample& wave)
{
    double sum = 0.0;
    for (m_sample_count_type i = 0; i < wave.getSampleCount(); i++)
        sum += static_cast<double>(wave[i]) * wave[i];
    return std::sqrt(sum / std::max<m_sample_count_type>(1, wave.getSampleCount()));
}

// How closely two partials (440 and 880 Hz) of one sound swell and dip
// together, with frequent, deep amplitude transients: the correlation of how
// loud each is over time (1 = together, near 0 = each on its own).
double transientsTogether(bool eachPartialItsOwn)
{
    auto sound = equalPartials(2, 440.0);
    sound->setRenderSeed(std::uint64_t(20261201));
    sound->setPartialParam(AMPTRANS_AMP_ENV, static_cast<m_value_type>(0.9));
    sound->setPartialParam(AMPTRANS_RATE_ENV, static_cast<m_value_type>(0.5));
    sound->setPartialParam(AMPTRANS_WIDTH, static_cast<m_value_type>(2205));
    if (eachPartialItsOwn)
        giveEachPartialItsOwn(*sound, Partial::RandomEffect::AmplitudeTransients);
    std::unique_ptr<MultiTrack> result = renderMono(*sound);
    SoundSample& wave = result->get(0)->getWave();

    const std::vector<double> low = loudnessOverTime(wave, 440.0);
    const std::vector<double> high = loudnessOverTime(wave, 880.0);
    double lowest = 1.0, highest = 0.0;
    for (double v : low) {
        lowest = std::min(lowest, v);
        highest = std::max(highest, v);
    }
    // Without any transients the 440 Hz partial stays at 1, so the test
    // would show nothing.
    expect(highest - lowest > 0.1,
           "the 440 Hz partial should swell and dip with its transients, but its loudness "
           "only ranged from " + std::to_string(lowest) + " to " + std::to_string(highest));
    return correlation(low, high);
}

// Transients applied to the whole sound (ApplyHow SOUND, the default) are
// shared by its partials: the sound swells and dips as a whole.
void testASoundsPartialsGetTheirTransientsTogether()
{
    const double together = transientsTogether(false);
    expect(together > 0.9,
           "the 440 and 880 Hz partials should swell and dip together (correlation above "
           "0.9), got " + std::to_string(together));
}

// Transients applied to each partial (ApplyHow PARTIAL) are each partial's
// own: the partials swell and dip on their own.
void testPartialsWithTheirOwnTransientsSwellOnTheirOwn()
{
    const double together = transientsTogether(true);
    expect(together < 0.5,
           "with transients of their own, the 440 and 880 Hz partials should swell and dip "
           "independently (correlation below 0.5), got " + std::to_string(together));
}

// How many times as loud three noise partials (WAVE_TYPE 1) are as one.
double threeNoisePartialsAgainstOne(bool eachPartialItsOwn)
{
    auto one = equalPartials(1, 440.0);
    one->setRenderSeed(std::uint64_t(1));
    one->setPartialParam(WAVE_TYPE, static_cast<m_value_type>(1));
    std::unique_ptr<MultiTrack> oneResult = renderMono(*one);

    auto three = equalPartials(3, 440.0);
    three->setRenderSeed(std::uint64_t(2));
    three->setPartialParam(WAVE_TYPE, static_cast<m_value_type>(1));
    if (eachPartialItsOwn)
        giveEachPartialItsOwn(*three, Partial::RandomEffect::Noise);
    std::unique_ptr<MultiTrack> threeResult = renderMono(*three);

    const double oneLevel = rms(oneResult->get(0)->getWave());
    expect(oneLevel > 0.1, "one noise partial should be audible, its level was "
                               + std::to_string(oneLevel));
    return rms(threeResult->get(0)->getWave()) / std::max(oneLevel, 1e-12);
}

// Noise applied to the whole sound is the same noise in every partial, so
// three noise partials are 3 times as loud as one, as they were with one
// render thread through v2.2.2.
void testNoisePartialsOfASoundKeepTheirLoudness()
{
    const double ratio = threeNoisePartialsAgainstOne(false);
    expect(ratio > 2.8 && ratio < 3.2,
           "three noise partials sharing the sound's noise should be 3 times as loud as one, "
           "got " + std::to_string(ratio) + " times");
}

// Noise applied to each partial is each partial's own, so three of them add
// up like independent noises: about sqrt(3) = 1.73 times as loud as one.
void testNoisePartialsWithTheirOwnNoiseAddUpIndependently()
{
    const double ratio = threeNoisePartialsAgainstOne(true);
    expect(ratio > 1.6 && ratio < 1.9,
           "three noise partials with noise of their own should be about 1.73 times as loud "
           "as one, got " + std::to_string(ratio) + " times");
}

// The random numbers behind transients, noise and DETUNE are the same on
// every platform (3.0); before, they depended on the C library's RAND_MAX,
// so Windows rendered other sounds than macOS and Linux. CI runs this on all
// three. The expected values are the published test sequence of the
// SplitMix64 generator for seed 1234567; LASS keeps the top 31 of 64 bits.
void testRandomNumbersAreTheSameOnEveryPlatform()
{
    const std::uint64_t published[] = {6457827717110365317ull, 3203168211198807973ull,
                                       9817491932198370423ull, 4593380528125082431ull,
                                       16408922859458223821ull};
    expect(RenderRandom::maxValue == 2147483647,
           "the largest number should be 2147483647, is " + std::to_string(RenderRandom::maxValue));
    RenderRandom random(1234567);
    int number = 0;
    for (const std::uint64_t bits : published) {
        const int expected = static_cast<int>(bits >> 33);
        const int got = random.next();
        ++number;
        expect(got == expected, "number " + std::to_string(number) + " from seed 1234567 should be "
                                    + std::to_string(expected) + ", got " + std::to_string(got));
    }
}

std::unique_ptr<Sound> soundWithEveryRandomEffect(double baseFrequency, double duration);

// A sound rendered without a seed (a LASS program that sets none, or
// DISSCO_DETERMINISTIC_RENDER=0) gets new random numbers on every render.
void testSoundsWithoutASeedAreNewEachTime()
{
    std::unique_ptr<MultiTrack> renders[2];
    for (auto& result : renders)
        result = renderMono(*soundWithEveryRandomEffect(440.0, 0.5));
    SoundSample& a = renders[0]->get(0)->getWave();
    SoundSample& b = renders[1]->get(0)->getWave();
    long long differing = 0;
    for (m_sample_count_type i = 0; i < std::min(a.getSampleCount(), b.getSampleCount()); i++)
        differing += (a[i] != b[i]) ? 1 : 0;
    expect(differing > a.getSampleCount() / 2,
           "two renders without a seed should differ, but only " + std::to_string(differing)
               + " of " + std::to_string(a.getSampleCount()) + " samples do");
}

// LASS renders on several threads, inside programs that may use the C
// library's rand() themselves, so rendering a sound must neither reset nor
// use it. (Through v2.2.2 it did, and CMOD composed with rand() too, so the
// same project and Seed could give a different piece on every run.) The sound
// uses every random effect LASS has: amplitude and frequency transients,
// noise, and DETUNE's random spread.
void testRenderingLeavesRandAlone()
{
    constexpr int count = 5;
    srand(20261201);
    std::vector<int> expected;
    for (int i = 0; i < count; i++)
        expected.push_back(rand());

    srand(20261201);
    auto sound = equalPartials(3, 440.0);
    sound->setPartialParam(AMPTRANS_AMP_ENV, static_cast<m_value_type>(0.5));
    sound->setPartialParam(AMPTRANS_RATE_ENV, static_cast<m_value_type>(0.5));
    sound->setPartialParam(FREQTRANS_AMP_ENV, static_cast<m_value_type>(0.5));
    sound->setPartialParam(FREQTRANS_RATE_ENV, static_cast<m_value_type>(0.5));
    sound->get(2).setParam(WAVE_TYPE, static_cast<m_value_type>(1));
    sound->setParam(DETUNE_SPREAD, static_cast<m_value_type>(0.05));
    sound->setRenderSeed(std::uint64_t(20261201));
    std::unique_ptr<MultiTrack> result(sound->render(1, effectsRate));

    for (int i = 0; i < count; i++) {
        const int after = rand();
        expect(after == expected[i],
               "rand() number " + std::to_string(i + 1) + " after rendering should be "
                   + std::to_string(expected[i]) + " as if nothing had rendered, got "
                   + std::to_string(after));
    }
}

// A sound using every random effect LASS has: amplitude and frequency
// transients, a noise partial (its third) and DETUNE's random spread.
std::unique_ptr<Sound> soundWithEveryRandomEffect(double baseFrequency, double duration)
{
    auto sound = equalPartials(3, baseFrequency);
    sound->setParam(DURATION, static_cast<m_value_type>(duration));
    sound->setPartialParam(AMPTRANS_AMP_ENV, static_cast<m_value_type>(0.5));
    sound->setPartialParam(AMPTRANS_RATE_ENV, static_cast<m_value_type>(0.5));
    sound->setPartialParam(FREQTRANS_AMP_ENV, static_cast<m_value_type>(0.5));
    sound->setPartialParam(FREQTRANS_RATE_ENV, static_cast<m_value_type>(0.5));
    sound->get(2).setParam(WAVE_TYPE, static_cast<m_value_type>(1));
    sound->setParam(DETUNE_SPREAD, static_cast<m_value_type>(0.05));
    return sound;
}

// A sound's random effects follow its render seed (#244). The
// same seed gives the same sound, down to the last bit, on every render;
// another seed gives another sound. Through v2.2.2 they followed the clock.
void testASoundsRandomEffectsFollowItsSeed()
{
    auto first = soundWithEveryRandomEffect(440.0, 0.5);
    first->setRenderSeed(std::uint64_t(42));
    std::unique_ptr<MultiTrack> firstResult = renderMono(*first);

    auto again = soundWithEveryRandomEffect(440.0, 0.5);
    again->setRenderSeed(std::uint64_t(42));
    std::unique_ptr<MultiTrack> againResult = renderMono(*again);
    expectIdenticalMix(*againResult, *firstResult, "the same seed rendered twice");

    auto other = soundWithEveryRandomEffect(440.0, 0.5);
    other->setRenderSeed(std::uint64_t(43));
    std::unique_ptr<MultiTrack> otherResult = renderMono(*other);
    SoundSample& a = firstResult->get(0)->getWave();
    SoundSample& b = otherResult->get(0)->getWave();
    long long differing = 0;
    for (m_sample_count_type i = 0; i < std::min(a.getSampleCount(), b.getSampleCount()); i++)
        differing += (a[i] != b[i]) ? 1 : 0;
    expect(differing > a.getSampleCount() / 2,
           "seeds 42 and 43 should give different sounds, but only "
           + std::to_string(differing) + " of " + std::to_string(a.getSampleCount())
           + " samples differ");
}

// Where DETUNE starts each partial's pitch, as a multiple of its true pitch.
std::vector<double> detuneStarts(std::uint32_t seed)
{
    auto sound = equalPartials(3, 440.0);
    sound->setRenderSeed(std::uint64_t(seed));
    sound->setParam(DETUNE_SPREAD, static_cast<m_value_type>(0.05));
    sound->setParam(DETUNE_DIRECTION, static_cast<m_value_type>(1.0));  // start detuned, then tune
    std::unique_ptr<MultiTrack> result = renderMono(*sound);
    std::vector<double> starts;
    for (int i = 0; i < sound->size(); i++) {
        DynamicVariable& detuning = sound->get(i).getParam(DETUNING_ENV);
        detuning.setDuration(1.0);
        detuning.setSamplingRate(100);
        starts.push_back(detuning.valueIterator().next());
    }
    return starts;
}

// DETUNE gives every partial its own random amount, so the partials start
// apart and then settle (as Prof. Tipei confirmed on 2026-12-01), and the
// amounts follow the sound's seed.
void testDetuneGivesEachPartialItsOwnAmountFromTheSeed()
{
    const std::vector<double> starts = detuneStarts(7);
    for (size_t i = 0; i < starts.size(); i++)
        expect(std::abs(starts[i] - 1.0) <= 0.05 + 1e-6,
               "partial " + std::to_string(i + 1) + " should start within 5% of its pitch, "
               "starts at " + std::to_string(starts[i]) + " times it");
    expect(starts.size() == 3 && starts[0] != starts[1] && starts[1] != starts[2]
               && starts[0] != starts[2],
           "each partial should start detuned by its own amount");
    expect(detuneStarts(7) == starts, "the same seed should detune the partials the same way");
    expect(detuneStarts(8) != starts, "another seed should detune the partials differently");
}

// Mixes 8 sounds that use every random effect, with a Score using `threads`
// render threads and the given project Seed and run.
std::unique_ptr<MultiTrack> mixRandomPiece(int threads, std::uint32_t seed, std::uint32_t run)
{
    Score score(threads, scoreChannels, scoreRate);
    score.setRenderSeed(RenderRandom::derive(seed, run));  // as cmod does
    for (int k = 0; k < 8; k++) {
        std::unique_ptr<Sound> sound = soundWithEveryRandomEffect(220.0 + 31.0 * k, 0.25);
        sound->setParam(START_TIME, static_cast<m_value_type>(k / 16.0));
        score.add(sound.release());  // the Score deletes each sound once rendered
    }
    return std::unique_ptr<MultiTrack>(score.doneAddingSounds());
}

// A piece's random effects follow the project's Seed: the Score
// gives every sound its own seed from the project's Seed, the run and the
// sound's number, so the piece comes out the same whatever the number of
// render threads, and another Seed or run gives another piece. Through
// v2.2.2 the clock decided, and with several threads the threads' timing too.
void testAPiecesRandomEffectsFollowTheSeedWithAnyThreadCount()
{
    // Building a Score switches Track's amplitude tracking for its clipping
    // mode; put it back afterwards so later tests aren't affected.
    const bool amplitudeTrackingBefore = Track::amplitudeTrackingEnabled();
    std::unique_ptr<MultiTrack> oneThread = mixRandomPiece(1, 7, 0);
    std::unique_ptr<MultiTrack> fourThreads = mixRandomPiece(4, 7, 0);
    std::unique_ptr<MultiTrack> otherSeed = mixRandomPiece(1, 8, 0);
    std::unique_ptr<MultiTrack> otherRun = mixRandomPiece(1, 7, 1);
    Track::setAmplitudeTracking(amplitudeTrackingBefore);

    expectIdenticalMix(*fourThreads, *oneThread, "Seed 7 with 4 threads against 1 thread");

    auto samplesThatDiffer = [](MultiTrack& x, MultiTrack& y) {
        SoundSample& a = x.get(0)->getWave();
        SoundSample& b = y.get(0)->getWave();
        long long differing = 0;
        for (m_sample_count_type i = 0; i < std::min(a.getSampleCount(), b.getSampleCount()); i++)
            differing += (a[i] != b[i]) ? 1 : 0;
        return differing;
    };
    const long long samples = oneThread->get(0)->getWave().getSampleCount();
    const long long bySeed = samplesThatDiffer(*oneThread, *otherSeed);
    const long long byRun = samplesThatDiffer(*oneThread, *otherRun);
    expect(bySeed > samples / 2, "Seeds 7 and 8 should give different pieces, but only "
                                     + std::to_string(bySeed) + " of "
                                     + std::to_string(samples) + " samples differ");
    expect(byRun > samples / 2, "runs 1 and 2 of Seed 7 should give different pieces, but only "
                                    + std::to_string(byRun) + " of "
                                    + std::to_string(samples) + " samples differ");
}

// LOUDNESS is in sones. By the sone's definition a 1000 Hz tone of S sones
// has a loudness level of 40 + 10 * log2(S) phons, and at 1 kHz phons are
// dB SPL, which LASS plays as an amplitude of 10^((phons - 120) / 20). So a
// sound with one 1000 Hz partial must come out at that amplitude, within
// 0.1 dB (the critical band around 1 kHz is very nearly, not exactly, the
// reference). The loudest-band search used to count that band twice, which
// made it 1.1 dB too quiet. -- Tony Chai, 2026
void testALone1kHzPartialHasTheLoudnessItAsksFor()
{
    constexpr m_rate_type rate = 44100;
    for (double sones : {1.0, 4.0}) {
        Sound sound(1, 1000.0);
        sound.setParam(DURATION, 1.0);
        sound.setParam(LOUDNESS, static_cast<m_value_type>(sones));
        std::unique_ptr<MultiTrack> result(sound.render(1, rate));
        // The size of the 1000 Hz sine over exactly one second.
        SoundSample& wave = result->get(0)->getWave();
        const m_sample_count_type count = std::min<m_sample_count_type>(wave.getSampleCount(), rate);
        double re = 0.0, im = 0.0;
        for (m_sample_count_type i = 0; i < count; i++) {
            const double angle = 2.0 * M_PI * 1000.0 * static_cast<double>(i) / rate;
            re += wave[i] * std::cos(angle);
            im += wave[i] * std::sin(angle);
        }
        const double amplitude = 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(count);
        const double phons = 40.0 + 10.0 * std::log2(sones);
        const double expected = std::pow(10.0, (phons - 120.0) / 20.0);
        const double offBy = 20.0 * std::log10(std::max(amplitude, 1e-12) / expected);
        expect(std::abs(offBy) < 0.1,
               std::to_string(sones) + " sones at 1000 Hz should play at amplitude "
                   + std::to_string(expected) + " (" + std::to_string(phons)
                   + " phons), got " + std::to_string(amplitude) + ", "
                   + std::to_string(offBy) + " dB off");
    }
}

// Runs one test and reports it by name. An unexpected exception counts as a
// failure of that test only, so the remaining tests still run. Everything goes
// to std::cerr (unbuffered), so if a test crashes outright, the last
// "RUN" line in the log names the test that crashed.
void runTest(const char* name, void (*test)(), std::vector<std::string>& failedTests)
{
    currentTest = name;
    currentTestFailures = 0;
    std::cerr << "RUN  " << name << '\n';

    try {
        test();
    } catch (const std::exception& e) {
        std::cerr << "FAILED [" << name << "]: unexpected exception: " << e.what() << '\n';
        ++currentTestFailures;
    } catch (...) {
        std::cerr << "FAILED [" << name << "]: unexpected non-standard exception\n";
        ++currentTestFailures;
    }

    if (currentTestFailures > 0) {
        failedTests.push_back(name);
    } else {
        std::cerr << "OK   " << name << '\n';
    }
}

} // namespace

int main()
{
    std::vector<std::string> failedTests;

    runTest("testMultiPanCloneIsIndependent", testMultiPanCloneIsIndependent, failedTests);
    runTest("testMultiPanLocationFavorsTheNearestSpeaker", testMultiPanLocationFavorsTheNearestSpeaker, failedTests);
    runTest("testMultiPanRadiusZeroIsTheSameEverywhere", testMultiPanRadiusZeroIsTheSameEverywhere, failedTests);
    runTest("testMultiPanMovesBetweenItsEntries", testMultiPanMovesBetweenItsEntries, failedTests);
    runTest("testMultiPanFollowsTheEnvelopesItIsGiven", testMultiPanFollowsTheEnvelopesItIsGiven, failedTests);
    runTest("testSoundSetDetuneValidation", testSoundSetDetuneValidation, failedTests);
    runTest("testSpatializerMultiTrackComposite", testSpatializerMultiTrackComposite, failedTests);
    runTest("testSpatializerSpreadsTrackOverIndependentChannels", testSpatializerSpreadsTrackOverIndependentChannels, failedTests);
    runTest("testReverbOwnsItsOwnEnvelopeCopy", testReverbOwnsItsOwnEnvelopeCopy, failedTests);
    runTest("testCombFilterBlocksMatchSampleBySample", testCombFilterBlocksMatchSampleBySample, failedTests);
    runTest("testAllPassFilterBlocksMatchSampleBySample", testAllPassFilterBlocksMatchSampleBySample, failedTests);
    runTest("testSoundInvalidPartialCountIsSafe", testSoundInvalidPartialCountIsSafe, failedTests);
    runTest("testEnvelopeConstantValueInterpolation", testEnvelopeConstantValueInterpolation, failedTests);
    runTest("testMarkovModelNormalizeAndSample", testMarkovModelNormalizeAndSample, failedTests);
    runTest("testMarkovModelInvalidStateThrows", testMarkovModelInvalidStateThrows, failedTests);
    runTest("testPanCenteredAcrossThreeChannels", testPanCenteredAcrossThreeChannels, failedTests);
    runTest("testPanOfSeveralTracksMatchesSampleBySample", testPanOfSeveralTracksMatchesSampleBySample, failedTests);
    runTest("testPanSingleChannelIsUnscaled", testPanSingleChannelIsUnscaled, failedTests);
    runTest("testSoundRendersItsPitchAndLength", testSoundRendersItsPitchAndLength, failedTests);
    runTest("testALongPieceOfShortSoundsMixesExactly", testALongPieceOfShortSoundsMixesExactly, failedTests);
    runTest("testScoreMixesTheSameWayEveryTime", testScoreMixesTheSameWayEveryTime, failedTests);
    runTest("testMixDoesNotDependOnHowFastSoundsArrive", testMixDoesNotDependOnHowFastSoundsArrive, failedTests);
    runTest("testEveryThreadHasAPlaceForItsSound", testEveryThreadHasAPlaceForItsSound, failedTests);
    runTest("testMemoryNeededGrowsWithTheThreads", testMemoryNeededGrowsWithTheThreads, failedTests);
    runTest("testMemoryWarningSuggestsThreadsThatFit", testMemoryWarningSuggestsThreadsThatFit, failedTests);
    runTest("testScoreWarnsOnceWhenMemoryIsShort", testScoreWarnsOnceWhenMemoryIsShort, failedTests);
    runTest("testFreeMemoryIsKnownOnThisSystem", testFreeMemoryIsKnownOnThisSystem, failedTests);
    runTest("testRingModulationAtDepthZeroChangesNothing", testRingModulationAtDepthZeroChangesNothing, failedTests);
    runTest("testRingModulationAtFullDepthReplacesThePitchWithSidebands", testRingModulationAtFullDepthReplacesThePitchWithSidebands, failedTests);
    runTest("testRingModulationAtHalfDepthKeepsHalfThePitch", testRingModulationAtHalfDepthKeepsHalfThePitch, failedTests);
    runTest("testAnticlipHandlesRingModulation", testAnticlipHandlesRingModulation, failedTests);
    runTest("testClippingModesWorkForAShortPiece", testClippingModesWorkForAShortPiece, failedTests);
    runTest("testASoundsPartialsGetTheirTransientsTogether", testASoundsPartialsGetTheirTransientsTogether, failedTests);
    runTest("testPartialsWithTheirOwnTransientsSwellOnTheirOwn", testPartialsWithTheirOwnTransientsSwellOnTheirOwn, failedTests);
    runTest("testNoisePartialsOfASoundKeepTheirLoudness", testNoisePartialsOfASoundKeepTheirLoudness, failedTests);
    runTest("testNoisePartialsWithTheirOwnNoiseAddUpIndependently", testNoisePartialsWithTheirOwnNoiseAddUpIndependently, failedTests);
    runTest("testRandomNumbersAreTheSameOnEveryPlatform", testRandomNumbersAreTheSameOnEveryPlatform, failedTests);
    runTest("testSoundsWithoutASeedAreNewEachTime", testSoundsWithoutASeedAreNewEachTime, failedTests);
    runTest("testRenderingLeavesRandAlone", testRenderingLeavesRandAlone, failedTests);
    runTest("testASoundsRandomEffectsFollowItsSeed", testASoundsRandomEffectsFollowItsSeed, failedTests);
    runTest("testDetuneGivesEachPartialItsOwnAmountFromTheSeed", testDetuneGivesEachPartialItsOwnAmountFromTheSeed, failedTests);
    runTest("testAPiecesRandomEffectsFollowTheSeedWithAnyThreadCount", testAPiecesRandomEffectsFollowTheSeedWithAnyThreadCount, failedTests);
    runTest("testALone1kHzPartialHasTheLoudnessItAsksFor", testALone1kHzPartialHasTheLoudnessItAsksFor, failedTests);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " LASS test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }

    std::cerr << "\nAll LASS tests passed\n";
    return 0;
}
