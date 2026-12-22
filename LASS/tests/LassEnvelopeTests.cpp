// Tests for LASS envelopes: the shapes that drive loudness, frequency,
// spatialization and most other sound parameters over time. Each test checks
// what an envelope *produces* (its values at given times, sample by sample,
// after copying or saving), not how it computes them. Run through ctest
// (LASS.Envelopes). -- Tony Chai, 2026
#include "StandardHeaders.h"
#include "Envelope.h"
#include "EnvelopeLibrary.h"
#include "InterpolatorIterator.h"
#include "GpuSynth.h"
#include "SampledVariable.h"
#include "StreamModel.h"
#include "Types.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <random>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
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

// Envelope values are floats, and getValue() reads from a table with 100
// steps per segment, so most checks allow a small difference.
void expectNear(double actual, double expected, const std::string& message,
                double tolerance = 1.0e-4)
{
    if (std::abs(actual - expected) > tolerance) {
        std::cerr << "FAILED [" << currentTest << "]: " << message
                  << ": expected " << expected << ", got " << actual << '\n';
        ++currentTestFailures;
    }
}

// Thrown to stop just the current test when the following checks can't run.
struct RequirementFailed {
    std::string message;
};

void require(bool condition, const std::string& message)
{
    if (!condition)
        throw RequirementFailed{message};
}

// Builds an envelope through the given (x, y) points. Every segment uses
// `interp`; `stretch` gives each segment's length type (all FLEXIBLE if empty).
Envelope makeEnvelope(const std::vector<xy_point>& points,
                      interpolation_type interp = LINEAR,
                      std::vector<stretch_type> stretch = {})
{
    std::vector<envelope_segment> segments;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        envelope_segment segment{};
        segment.interType = interp;
        segment.lengthType = i < stretch.size() ? stretch[i] : FLEXIBLE;
        segments.push_back(segment);
    }
    return Envelope(points, segments);
}

// Plays an envelope the way a partial does (duration and sampling rate set,
// then read through valueIterator) and returns the first `count` samples.
std::vector<double> playSamples(Envelope& envelope, double duration, int rate, int count)
{
    envelope.setDuration(static_cast<m_time_type>(duration));
    envelope.setSamplingRate(rate);
    Iterator<m_value_type> iterator = envelope.valueIterator();
    std::vector<double> samples;
    while (static_cast<int>(samples.size()) < count && iterator.hasNext())
        samples.push_back(iterator.next());
    return samples;
}

std::string text(double value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

// A unique path in the system temp folder, removed when the test ends.
struct TempFile {
    std::filesystem::path path;
    explicit TempFile(const std::string& name)
        : path(std::filesystem::temp_directory_path()
               / ("lass-envelope-test-" + name + "-"
                  + std::to_string(reinterpret_cast<std::uintptr_t>(this))))
    {}
    ~TempFile() { std::error_code ignored; std::filesystem::remove(path, ignored); }
    char* c_str() { pathString = path.string(); return pathString.data(); }
private:
    std::string pathString;
};

// ---------------------------------------------------------------------------
// Reading values

// A straight ramp reads back the value on the line at any time, and the times
// scale with the total length it's played over.
void testLinearRampFollowsItsPoints()
{
    Envelope ramp = makeEnvelope({{0, 0}, {1, 1}});
    expectNear(ramp.getValue(0, 1), 0.0, "ramp at its start");
    expectNear(ramp.getValue(0.25f, 1), 0.25, "ramp a quarter of the way");
    expectNear(ramp.getValue(0.5f, 1), 0.5, "ramp halfway");
    expectNear(ramp.getValue(1, 1), 1.0, "ramp at its end");
    expectNear(ramp.getValue(1, 4), 0.25, "ramp played over 4 s, at 1 s");
    expectNear(ramp.getValue(2, 4), 0.5, "ramp played over 4 s, at 2 s");
}

// An up-then-down shape reaches its peak exactly at the middle point.
void testMultiSegmentShapePeaksAtItsBreakpoint()
{
    Envelope triangle = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0}});
    expectNear(triangle.getValue(0.25f, 1), 0.5, "halfway up the first segment");
    expectNear(triangle.getValue(0.5f, 1), 1.0, "at the peak point");
    expectNear(triangle.getValue(0.75f, 1), 0.5, "halfway down the second segment");
    expectNear(triangle.getValue(1, 1), 0.0, "at the end point");
}

// FLEXIBLE segments keep their share of the total length: a point at x=0.25
// lands at 25% of whatever duration the envelope is played over.
void testFlexibleSegmentsStretchToTheDuration()
{
    Envelope envelope = makeEnvelope({{0, 0}, {0.25f, 1}, {1, 0}});
    expectNear(envelope.getValue(1, 4), 1.0, "peak at 1 s of a 4 s sound (25%)");
    expectNear(envelope.getValue(2.5f, 10), 1.0, "peak at 2.5 s of a 10 s sound (25%)");
    expectNear(envelope.getValue(7, 10), 0.4, "partway down the flexible release of a 10 s sound");
}

// A FIXED segment keeps its length in seconds whatever the duration, and the
// FLEXIBLE segments share what's left (e.g. a 0.2 s attack on any note).
void testFixedSegmentKeepsItsLengthInSeconds()
{
    Envelope envelope = makeEnvelope({{0, 0}, {0.2f, 1}, {1, 0}}, LINEAR, {FIXED, FLEXIBLE});
    expectNear(envelope.getValue(0.2f, 2), 1.0, "2 s sound: peak right after the 0.2 s attack");
    expectNear(envelope.getValue(1.1f, 2), 0.5, "2 s sound: halfway through the 1.8 s release");
    expectNear(envelope.getValue(0.2f, 4), 1.0, "4 s sound: peak still at 0.2 s");
    expectNear(envelope.getValue(2.1f, 4), 0.5, "4 s sound: halfway through the 3.8 s release");
}

// Playing an envelope over a duration shorter than its FIXED part must not
// change how it plays at other durations afterwards.
void testShortDurationDoesNotChangeTheEnvelope()
{
    Envelope envelope = makeEnvelope({{0, 0}, {0.2f, 1}, {1, 0}}, LINEAR, {FIXED, FLEXIBLE});
    expectNear(envelope.getValue(0.2f, 2), 1.0, "2 s sound before any short use: peak at 0.2 s");
    envelope.getValue(0.05f, 0.1f);  // a 0.1 s sound, shorter than the 0.2 s attack
    expectNear(envelope.getValue(0.2f, 2), 1.0, "2 s sound after a 0.1 s use: peak still at 0.2 s");
    expectNear(envelope.getValue(1.1f, 2), 0.5, "2 s sound after a 0.1 s use: release still 1.8 s long");
}

// When every segment is FIXED but they don't add up to the duration, the
// whole shape is scaled to fit, keeping the points in proportion.
void testAllFixedSegmentsScaleToFit()
{
    Envelope envelope = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0}}, LINEAR, {FIXED, FIXED});
    expectNear(envelope.getValue(1, 2), 1.0, "2 s sound: peak moves to 1 s");
    expectNear(envelope.getValue(0.5f, 2), 0.5, "2 s sound: halfway up at 0.5 s");
    expectNear(envelope.getValue(1.5f, 2), 0.5, "2 s sound: halfway down at 1.5 s");
}

// The exponential curve LASS draws from y1 to y2, at fraction i of the
// segment: y1 + (y2 - y1) * (1 - e^(a*i)) / (1 - e^a), with a = 3 for a rise
// and -3 for a fall.
double exponentialCurve(double y1, double y2, double i)
{
    const double a = y1 > y2 ? -3.0 : 3.0;
    return y1 + (y2 - y1) * (1 - std::exp(a * i)) / (1 - std::exp(a));
}

// Exponential segments curve: a rise stays low for most of its length and
// shoots up at the end; a fall drops quickly and then flattens out. Each
// segment starts exactly at its first point (it used to start one table
// step, 1%, late, so a rise from 0 began at 0.0017 and a fall from 1 at 0.969).
void testExponentialCurvesBendTheRightWay()
{
    auto expectOnCurve = [](Envelope& envelope, double y1, double y2, double i,
                            const std::string& message) {
        expectNear(envelope.getValue(static_cast<m_value_type>(i), 1),
                   exponentialCurve(y1, y2, i), message);
    };

    Envelope rise = makeEnvelope({{0, 0}, {1, 1}}, EXPONENTIAL);
    expectNear(rise.getValue(0, 1), 0.0, "exponential rise from 0 starts at exactly 0", 0.0);
    expectOnCurve(rise, 0, 1, 0.5, "exponential rise halfway (well below a straight line's 0.5)");
    expectOnCurve(rise, 0, 1, 0.9, "exponential rise at 90%");
    expectNear(rise.getValue(1, 1), 1.0, "exponential rise at its end");

    Envelope fall = makeEnvelope({{0, 1}, {1, 0}}, EXPONENTIAL);
    expectNear(fall.getValue(0, 1), 1.0, "exponential fall from 1 starts at exactly 1", 0.0);
    expectOnCurve(fall, 1, 0, 0.5, "exponential fall halfway (well below a straight line's 0.5)");
    expectOnCurve(fall, 1, 0, 0.9, "exponential fall at 90%");
    expectNear(fall.getValue(1, 1), 0.0, "exponential fall at its end", 1.0e-3);
}

// Played sample by sample, every exponential segment starts exactly at its
// first point and follows the curve from there, like a linear segment
// does. Two segments: a rise from 0 to 1, then a fall back to 0.2.
void testExponentialSegmentsPlayFromTheirStart()
{
    Envelope shape = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0.2f}}, EXPONENTIAL);
    std::vector<double> samples = playSamples(shape, 1, 100, 100);
    require(samples.size() == 100,
            "the iterator should give at least 100 samples for 1 s at 100 Hz, got "
                + std::to_string(samples.size()));
    expectNear(samples[0], 0.0, "the rise's first sample is its start, 0", 0.0);
    for (int k : {10, 25, 40})
        expectNear(samples[k], exponentialCurve(0, 1, k / 50.0),
                   "rise sample " + std::to_string(k) + " is on the curve");
    expectNear(samples[50], 1.0, "the fall's first sample is its start, 1", 0.0);
    for (int k : {60, 75, 90})
        expectNear(samples[k], exponentialCurve(1, 0.2, (k - 50) / 50.0),
                   "fall sample " + std::to_string(k) + " is on the curve");
}

// A segment shorter than one sample still gives one value: its start. It used
// to give a value that nothing had set.
void testExponentialSegmentShorterThanASampleGivesItsStart()
{
    // Memory that isn't zero, so an unset value shows.
    alignas(ExponentialInterpolatorIterator)
        unsigned char memory[sizeof(ExponentialInterpolatorIterator)];
    std::fill(std::begin(memory), std::end(memory), static_cast<unsigned char>(0x42));
    auto* iterator = new (memory) ExponentialInterpolatorIterator();
    iterator->append(0, 0.001f, 0.75f, 0.25f, 0);
    expectNear(iterator->next(), 0.75, "a 0-step segment from 0.75 to 0.25", 0.0);
    iterator->~ExponentialInterpolatorIterator();
}

// A linear segment shorter than one sample also gives one value and lets the
// envelope go on. It used to freeze the envelope at that value: an attack of
// 0.9 samples kept a 0, 1, 0.2 envelope at 0 for the whole sound.
void testLinearSegmentShorterThanASampleLetsTheEnvelopeGoOn()
{
    for (interpolation_type type : {LINEAR, EXPONENTIAL}) {
        const std::string name = type == LINEAR ? "linear" : "exponential";
        Envelope shape = makeEnvelope({{0, 0}, {0.0005f, 1}, {1, 0.2f}}, type);
        std::vector<double> samples = playSamples(shape, 0.04, 44100, 1764);
        require(samples.size() == 1764, name + ": the iterator stopped after "
                                            + std::to_string(samples.size()) + " samples");
        expectNear(samples[0], 0.0, name + ": the short attack gives its start, 0", 0.0);
        expectNear(samples[1], 1.0, name + ": the next segment starts at 1", 0.0);
        expectNear(samples[1763], 0.2, name + ": the envelope ends near 0.2", 1.0e-3);
    }

    // The same through the linear iterator alone, in the middle of a list.
    LinearInterpolatorIterator iterator;
    iterator.append(0, 0.001f, 0.75f, 0.25f, 0);
    iterator.append(0.001f, 1, 0.25f, 0.5f, 2);
    expectNear(iterator.next(), 0.75, "a 0-step linear segment gives its start", 0.0);
    expectNear(iterator.next(), 0.25, "then the next segment starts", 0.0);
    expectNear(iterator.next(), 0.375, "and goes on", 1.0e-6);
    expect(!iterator.hasNext(), "the iterator ends after the last segment");
}

// The CUDA renderer has its own copy of the exponential curve (gpu/StreamModel.h)
// that must follow the one the CPU plays. Most machines can't run the renderer,
// so this compares the two formulas, step by step, without a GPU.
void testGpuExponentialCurveMatchesPlayback()
{
    const struct { float from, to; int steps; } segments[] = {
        {0, 1, 100}, {1, 0, 100}, {0.25f, 4, 7}, {-2, 3, 50}, {5, 5, 10}, {1, 0.5f, 1}};
    for (const auto& segment : segments) {
        ExponentialInterpolatorIterator iterator;
        iterator.append(0, 1, segment.from, segment.to, segment.steps);
        const float alpha = lass_gpu::exponentialAlpha(segment.from, segment.to);
        const float powAlpha = lass_gpu::exponentialPower(1, 1, alpha);
        double largest = 0;
        for (int step = 0; step < segment.steps; ++step) {
            const float gpu = lass_gpu::exponentialValue(
                segment.from, segment.to,
                lass_gpu::exponentialPower(step, segment.steps, alpha), powAlpha);
            largest = std::max(largest, std::abs(double(gpu) - double(iterator.next())));
        }
        std::ostringstream what;
        what << "largest difference between the GPU's and the CPU's curve from "
             << segment.from << " to " << segment.to << " in " << segment.steps << " steps";
        expectNear(largest, 0, what.str(), 1.0e-6);
    }
}

// The CUDA renderer computes a vibrato's sines once for all partials of a
// sound that share its rate, then uses sampleFrequencyWithSin. That must give
// exactly what sampleFrequency gives with the sine computed inside.
void testGpuSharedVibratoSineGivesTheSameFrequency()
{
    const float phases[] = {0, 0.1f, 0.25f, 0.3333333f, 0.5f, 0.75f, 0.999f};
    const float amps[] = {0, 0.01f, 0.2f, 1.5f};
    const float transients[] = {0, 0.05f, -0.3f};
    int differing = 0;
    for (float phase : phases)
        for (float amp : amps)
            for (float transient : transients) {
                const float inside =
                    lass_gpu::sampleFrequency(440, 1.25f, 0.99f, amp, phase, transient);
                const float shared = lass_gpu::sampleFrequencyWithSin(
                    440, 1.25f, 0.99f, amp, sin(2.0 * M_PI * phase), transient);
                if (std::bit_cast<std::uint32_t>(inside) != std::bit_cast<std::uint32_t>(shared))
                    ++differing;
            }
    expect(differing == 0, std::to_string(differing) + " of 84 frequencies differ when the "
                                                       "vibrato's sine is shared");
}

// The CUDA renderer fills a linear segment's samples in parallel, from
// pieces linearPieces() works out, instead of adding the step one sample
// after another. Every value must be the same float the additions give.
// Returns how many samples differ (and reports the first).
long long linearPiecesDiffer(float vFrom, float delta, long long steps, long long& pieces)
{
    std::vector<lass_gpu::StreamSegment> out;
    if (!lass_gpu::linearPieces(0, steps, vFrom, delta, out, 1 << 20)) {
        pieces = -1; // kept serial: nothing to compare
        return 0;
    }
    pieces = (long long) out.size();
    std::vector<float> filled(steps, std::nanf(""));
    long long covered = 0;
    for (const lass_gpu::StreamSegment& seg : out) {
        for (std::int64_t s = seg.start; s < seg.start + seg.count; ++s)
            filled[s] = seg.kind == lass_gpu::SEG_KEYS ? lass_gpu::keysValue(seg, s) : seg.vFrom;
        covered += seg.count;
    }
    long long differing = covered == steps ? 0 : 1;
    float value = vFrom;
    for (long long k = 0; k < steps; ++k) {
        if (std::bit_cast<std::uint32_t>(filled[k]) != std::bit_cast<std::uint32_t>(value)) {
            if (differing == 0)
                std::cerr << "    from " << vFrom << " by " << delta << ": sample " << k << " is "
                          << filled[k] << ", the additions give " << value << '\n';
            ++differing;
        }
        value += delta;
    }
    return differing;
}

void testGpuLinearPiecesGiveTheAdditionsValues()
{
    long long differing = 0, cases = 0, pieces = 0, kept = 0;
    auto check = [&](float from, float delta, long long steps) {
        long long count = 0;
        differing += linearPiecesDiffer(from, delta, steps, count) ? 1 : 0;
        ++cases;
        if (count < 0) ++kept; else pieces += count;
    };
    const float u1 = std::ldexp(1.0f, -23); // spacing of floats in [1, 2)
    // Rounding exactly halfway goes to the even key, from an even and an odd one.
    check(1.0f, 1.5f * u1, 5000);
    check(1.0f + u1, 1.5f * u1, 5000);
    check(1.0f, 2.5f * u1, 5000);
    check(1.0f, 0.5f * u1, 100);   // halfway to the next float: held at 1
    check(1.0f + u1, 0.5f * u1, 100);
    check(1.0f, 0.4f * u1, 100);   // lost in the rounding
    check(1.0f, -0.3f * u1, 100);  // at the bottom of [1, 2): the floats below are finer
    check(2.0f - u1, 0.3f * u1, 100);
    // Through zero and the subnormal floats, both ways.
    check(1.0e-3f, -1.0e-7f, 30000);
    check(-1.0e-3f, 1.0e-7f, 30000);
    check(3.0e-38f, -1.0e-42f, 50000);
    check(0.0f, 1.0e-45f, 1000);
    check(-0.0f, 1.0e-6f, 1000);   // -0 first
    check(-0.0f, -0.0f, 10);       // a delta of 0
    check(0.75f, 0.0f, 10);
    check(5.0f, 1.0e30f, 10);      // each addition leaves the spacing
    check(1.0e30f, 1.0f, 1000);    // lost in the rounding
    // Random segments as envelopes make them: from, to and steps.
    std::mt19937 random(2026);
    std::uniform_real_distribution<double> exponent(-44.0, 6.0), unit(0.0, 1.0);
    auto anyValue = [&]() {
        const double r = unit(random);
        if (r < 0.08) return 0.0f;
        if (r < 0.12) return 1.0f;
        const float magnitude = (float) std::pow(10.0, exponent(random));
        return unit(random) < 0.5 ? magnitude : -magnitude;
    };
    for (int i = 0; i < 2000; ++i) {
        const float from = anyValue();
        const float to = unit(random) < 0.3 ? from + (float) (unit(random) - 0.5) * std::fabs(from) : anyValue();
        const long long steps = 1 + (long long) std::pow(10.0, unit(random) * 5.0);
        check(from, (to - from) / ((float) steps), steps);
    }
    expect(differing == 0, std::to_string(differing) + " of " + std::to_string(cases)
                               + " linear segments have a sample that differs from the additions");
    std::cerr << "    " << cases << " segments, " << kept << " kept serial, "
              << (double) pieces / std::max(1LL, cases - kept) << " pieces each on average\n";

    // The additions are the iterator's own.
    for (const auto& seg : {std::tuple{0.0f, 1.0f, 1000}, std::tuple{1.0f, 0.0f, 777},
                            std::tuple{-2.0f, 3.0f, 50000}}) {
        const auto [from, to, steps] = seg;
        LinearInterpolatorIterator iterator;
        iterator.append(0, 1, from, to, steps);
        std::vector<lass_gpu::StreamSegment> out;
        lass_gpu::linearPieces(0, steps, from, (to - from) / ((float) steps), out, 1 << 20);
        int wrong = 0;
        for (const lass_gpu::StreamSegment& piece : out)
            for (std::int64_t s = piece.start; s < piece.start + piece.count; ++s) {
                const float expected = iterator.next();
                const float got = piece.kind == lass_gpu::SEG_KEYS ? lass_gpu::keysValue(piece, s) : piece.vFrom;
                if (std::bit_cast<std::uint32_t>(expected) != std::bit_cast<std::uint32_t>(got))
                    ++wrong;
            }
        expect(wrong == 0, std::to_string(wrong) + " samples of a linear segment from "
                               + std::to_string(from) + " to " + std::to_string(to)
                               + " differ from LinearInterpolatorIterator");
    }
}

// The CUDA renderer's carrier phases use carrierStep() for Partial::render's
// pmod(carrier + step) while the steps are at most 1, as they are up to a
// frequency of the sampling rate: every result must have the same bits.
void testGpuCarrierStepIsPmod()
{
    std::mt19937 random(2026);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::uniform_real_distribution<double> exponent(-30.0, 0.0);
    long long differing = 0, cases = 0;
    auto check = [&](float carrier, float step) {
        const float expected = lass_gpu::pmod(carrier + step);
        const float got = lass_gpu::carrierStep(carrier, step);
        ++cases;
        if (std::bit_cast<std::uint32_t>(expected) != std::bit_cast<std::uint32_t>(got)) {
            if (differing == 0)
                std::cerr << "    carrier " << carrier << " + step " << step << ": " << got
                          << ", pmod gives " << expected << '\n';
            ++differing;
        }
    };
    for (int i = 0; i < 2000000; ++i) {
        const float carrier = unit(random) < 0.01f ? 1.0f : unit(random);
        const float step = (float) std::pow(10.0, exponent(random)) * (unit(random) < 0.05f ? -1.0f : 1.0f);
        check(carrier, step);
    }
    // At the edges: a whole turn, just under one, a result of exactly 1.
    for (float carrier : {0.0f, 1.0f, std::nextafter(1.0f, 0.0f), 0.5f, 1.0e-30f})
        for (float step : {0.0f, 1.0f, 0.5f, std::nextafter(1.0f, 0.0f), 1.0e-7f, 0.999999f, -0.25f,
                           std::nanf("")})
            check(carrier, step);
    expect(differing == 0, std::to_string(differing) + " of " + std::to_string(cases)
                               + " carrier steps differ from pmod(carrier + step)");
}

// On the GPU, the sines (float) (a * sin(2.0 * M_PI * x)) come from float
// arithmetic when scaledSinFloat() is sure that gives the same float. Every
// float it gives must be the doubles' one, and it should be sure nearly always.
void testGpuFloatSineGivesTheDoublesFloat()
{
    static const float table[65][4] = LASS_SIN_TABLE;
    std::mt19937 random(2026);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::uniform_real_distribution<double> exponent(-12.0, 1.0);
    long long differing = 0, cases = 0, unsure = 0;
    long long realistic = 0, realisticUnsure = 0;
    auto check = [&](float a, float x) {
        const float expected = (float) (a * sin(2.0 * M_PI * x));
        float got;
        ++cases;
        if (!lass_gpu::scaledSinFloat(a, x, table, got)) {
            ++unsure;
            return;
        }
        if (std::bit_cast<std::uint32_t>(expected) != std::bit_cast<std::uint32_t>(got)) {
            if (differing == 0)
                std::cerr << "    a " << a << ", x " << x << ": " << got << ", the doubles give "
                          << expected << '\n';
            ++differing;
        }
    };
    // Phases as the renderer has them (0 to 1, and up to 2 with a phase
    // offset), amplitudes of every size and sign.
    for (int i = 0; i < 3000000; ++i) {
        const float x = unit(random) * (i % 4 == 0 ? 2.0f : 1.0f);
        const float a = (float) std::pow(10.0, exponent(random)) * (unit(random) < 0.5f ? -1.0f : 1.0f);
        const long long before = unsure;
        check(a, x);
        ++realistic;
        realisticUnsure += unsure - before;
    }
    // Every 4099th float in [0, 1), at a = 1 and a = 0.3.
    for (std::uint32_t bits = 0; bits < 0x3f800000u; bits += 4099) {
        const float x = std::bit_cast<float>(bits);
        check(1.0f, x);
        check(0.3f, x);
    }
    // Where it is hardest: multiples of 1/8 (the table's edges and the
    // sine's zeros) and their neighbours, zero amplitudes, and out of range.
    for (int k = -32; k <= 32; ++k) {
        const float x = (float) k / 8.0f;
        for (float y : {x, std::nextafter(x, -10.0f), std::nextafter(x, 10.0f)})
            for (float a : {1.0f, -1.0f, 0.0f, -0.0f, 0.7f, 3.0e-5f})
                check(a, y);
    }
    for (float x : {-0.0f, 5.0f, -7.25f, 1.0e9f, std::nanf(""), INFINITY})
        check(1.0f, x);
    expect(differing == 0, std::to_string(differing) + " of " + std::to_string(cases)
                               + " float sines differ from the doubles' float");
    expect(realisticUnsure * 1000 < realistic,
           std::to_string(realisticUnsure) + " of " + std::to_string(realistic)
               + " sines of phases from 0 to 2 fell back to doubles (more than 1 in 1000)");
    std::cerr << "    " << cases << " sines, " << unsure << " left to the doubles ("
              << realisticUnsure << " of the " << realistic << " phases from 0 to 2)\n";
}

// The CUDA renderer gives each of its streams' jobs a share of the GPU's free
// memory, so a laptop GPU with little memory gets small jobs (the others
// render on the CPU) instead of failing or swapping.
void testGpuMemoryBudgetFitsTheCard()
{
    const long long mb = 1LL << 20, gb = 1LL << 30;
    expect(lass_gpu::jobBudgetBytes(11 * gb, 4, 1 * gb) == 1 * gb,
           "a 12 GB card with 11 GB free keeps the 1 GB cap");
    const long long laptop = lass_gpu::jobBudgetBytes(3584 * mb, 4, 1 * gb);
    expect(laptop > 350 * mb && laptop < 450 * mb,
           "a 4 GB laptop GPU with 3.5 GB free gets about 400 MB a job, got "
               + std::to_string(laptop / mb) + " MB");
    expect(4 * 2 * laptop <= 3584 * mb, "4 jobs, each up to twice its size, fit in the free memory");
    expect(lass_gpu::jobBudgetBytes(200 * mb, 4, 1 * gb) == 0,
           "under 256 MB free, nothing is rendered on the GPU");
    expect(lass_gpu::jobBudgetBytes(2 * gb, 0, 1 * gb) == lass_gpu::jobBudgetBytes(2 * gb, 1, 1 * gb),
           "0 jobs counts as 1");
}

// The CUDA renderer treats a sampled variable whose entries all hold one
// value as that constant, without playing it. Played, it must give that
// value at every sample...
void testSampledVariableOfOneValueGivesThatValue()
{
    for (float value : {0.0f, 0.75f, -3.5f, 1.0e-30f}) {
        SampledVariable sampled;
        sampled.appendRepeated(value, 1000);
        sampled.setDuration(0.5);
        sampled.setSamplingRate(44100);
        Iterator<m_value_type> it = sampled.valueIterator();
        int differing = 0;
        for (int s = 0; s < 30000; ++s) // past the end too
            if (std::bit_cast<std::uint32_t>(it.next()) != std::bit_cast<std::uint32_t>(value))
                ++differing;
        expect(differing == 0, std::to_string(differing) + " samples of a sampled variable of "
                                   + std::to_string(value) + " differ from it");
    }
}

// ... except -0, which its additions turn into +0: so -0 is played instead.
void testSampledVariableOfMinusZeroBecomesPlusZero()
{
    SampledVariable sampled;
    sampled.appendRepeated(-0.0f, 1000);
    sampled.setDuration(0.5);
    sampled.setSamplingRate(44100);
    Iterator<m_value_type> it = sampled.valueIterator();
    expect(std::signbit(it.next()), "the first sample of a sampled -0 is -0");
    bool plus = false;
    for (int s = 0; s < 100; ++s)
        plus = plus || !std::signbit(it.next());
    expect(plus, "later samples of a sampled -0 are +0 (why the CUDA renderer plays -0)");
}

// ---------------------------------------------------------------------------
// Playing sample by sample (what a partial actually hears)

// Played at 100 samples per second for 1 s, a ramp gives one value per
// sample along the line, starting from its first point.
void testValueIteratorPlaysTheShapeSampleBySample()
{
    Envelope ramp = makeEnvelope({{0, 0}, {1, 1}});
    std::vector<double> samples = playSamples(ramp, 1, 100, 100);
    require(samples.size() == 100,
            "the iterator should give at least 100 samples for 1 s at 100 Hz, got "
                + std::to_string(samples.size()));
    for (int k : {0, 1, 25, 50, 75, 99})
        expectNear(samples[k], k / 100.0, "sample " + std::to_string(k) + " of the ramp", 1.0e-3);
}

// Sample-by-sample playback and getValue() describe the same shape, including
// across a FIXED attack and over a duration that isn't 1 s. (Playback starts
// each segment on a whole sample, so the rate is high enough for that
// rounding not to matter here.)
void testValueIteratorMatchesGetValue()
{
    const double duration = 2;
    const int rate = 1000;
    Envelope played = makeEnvelope({{0, 0}, {0.25f, 1}, {0.5f, 0.6f}, {1, 0}}, LINEAR,
                                   {FIXED, FLEXIBLE, FLEXIBLE});
    Envelope looked = makeEnvelope({{0, 0}, {0.25f, 1}, {0.5f, 0.6f}, {1, 0}}, LINEAR,
                                   {FIXED, FLEXIBLE, FLEXIBLE});
    std::vector<double> samples = playSamples(played, duration, rate, rate * 2);
    require(samples.size() == static_cast<std::size_t>(rate * 2),
            "the iterator should give " + std::to_string(rate * 2) + " samples, got "
                + std::to_string(samples.size()));
    int mismatches = 0;
    for (int k = 0; k < rate * 2; k += 50) {
        const double t = static_cast<double>(k) / rate;
        const double expected = looked.getValue(static_cast<m_value_type>(t),
                                                static_cast<m_value_type>(duration));
        if (std::abs(samples[k] - expected) > 0.021 && mismatches++ < 5)
            expect(false, "at " + text(t) + " s the iterator gives " + text(samples[k])
                              + " but getValue gives " + text(expected));
    }
}

// Iterator::fill(out, n) must give the values of n next() calls, bit for bit:
// over segment ends, past the envelope's end, in pieces of any size, and with
// next() calls in between. -- Tony Chai, 2026
void testIteratorFillMatchesNext()
{
    const std::vector<xy_point> points = {{0, 0.2f}, {0.1f, 1}, {0.1001f, 0.3f}, {0.6f, 0.3f}, {1, 0}};
    for (interpolation_type type : {LINEAR, EXPONENTIAL}) {
        Envelope shape = makeEnvelope(points, type);
        shape.setDuration(0.5f);
        shape.setSamplingRate(44100);
        const long n = 25000; // the envelope has 22050 samples
        std::vector<float> expected, actual;
        Iterator<m_value_type> one = shape.valueIterator();
        for (long i = 0; i < n; ++i) expected.push_back(one.next());
        Iterator<m_value_type> many = shape.valueIterator();
        for (long piece = 1; (long) actual.size() < n; piece = piece * 3 % 1021 + 1) {
            const size_t at = actual.size();
            const long m = std::min(piece, n - (long) at);
            actual.resize(at + m);
            many.fill(&actual[at], m);
            if ((long) actual.size() < n) actual.push_back(many.next());
        }
        long differing = 0;
        for (long i = 0; i < n; ++i)
            differing += std::bit_cast<std::uint32_t>(expected[i]) != std::bit_cast<std::uint32_t>(actual[i]);
        expect(differing == 0, std::to_string(differing) + " of " + std::to_string(n) + " values of "
                                   + (type == LINEAR ? "a linear" : "an exponential")
                                   + " envelope differ from next()'s");
    }
}

// The reverb reads its envelope in runs of equal values (getValueRun). Every
// sample of a run must have getValue's bits, and the runs must be long, or
// they save nothing. -- Tony Chai, 2026
void testValueRunsMatchGetValue()
{
    const std::vector<std::vector<xy_point>> shapes = {
        {{0, 0.4f}, {1, 0.4f}},                                  // flat
        {{0, 0}, {1, 1}},                                        // a ramp
        {{0, 0.9f}, {0.1f, 0.2f}, {0.103f, 1}, {0.7f, 0}, {1, 0.83f}},
    };
    for (size_t k = 0; k < shapes.size(); ++k)
        for (long n : {1L, 2L, 77L, 44100L, 300001L}) {
            Envelope expected = makeEnvelope(shapes[k]), actual = makeEnvelope(shapes[k]);
            const float divisor = (float) n;
            long differing = 0, runs = 0;
            for (long s = 0; s < n; ++runs) {
                float value = 0;
                const long end = actual.getValueRun(s, n, divisor, 1.0f, value);
                if (end <= s || end > n) {
                    expect(false, "a run from sample " + std::to_string(s) + " ends at " + std::to_string(end));
                    return;
                }
                for (; s < end; ++s)
                    differing += std::bit_cast<std::uint32_t>(value)
                                 != std::bit_cast<std::uint32_t>(expected.getValue((float) s / divisor, 1.0f));
            }
            const std::string what = "shape " + std::to_string(k) + ", " + std::to_string(n) + " samples: ";
            expect(differing == 0, what + std::to_string(differing) + " differ from getValue");
            expect(runs <= 102 * (long) (shapes[k].size() - 1), what + std::to_string(runs) + " runs");
        }
}

// The next tests are about 3.0's Spline segments, which are real curves (in 2.x
// they play as straight lines). -- Tony Chai, 2026

// 0 -> 1 -> 0 with a Spline on both sides: halfway up, a straight line would be
// at 0.5 and the curve is at 0.625, because it bends towards the flat top.
void testSplineIsACurveNotALine()
{
    const int rate = 10000;
    Envelope hill = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0}}, CUBIC_SPLINE);
    const std::vector<double> samples = playSamples(hill, 1, rate, rate);
    require(samples.size() == static_cast<std::size_t>(rate), "too few samples");
    const double expected[][2] = {{0, 0}, {0.125, 0.296875}, {0.25, 0.625}, {0.375, 0.890625},
                                  {0.5, 1}, {0.625, 0.890625}, {0.75, 0.625}};
    for (const auto& [time, value] : expected) {
        expectNear(samples[static_cast<std::size_t>(time * rate)], value,
                   "played value at " + text(time) + " s", 0.002);
        expectNear(hill.getValue(static_cast<m_value_type>(time), 1), value,
                   "getValue at " + text(time) + " s", 0.02);
    }
}

// Neighboring Spline segments share their slope where they meet, so there is no
// corner, whatever the lengths of the segments.
void testSplineSegmentsMeetWithoutACorner()
{
    const int rate = 100000;
    const std::vector<xy_point> points = {{0, 0.2f}, {0.1f, 0.9f}, {0.4f, 0.5f}, {0.55f, 0.7f}, {1, 0.4f}};
    Envelope curve = makeEnvelope(points, CUBIC_SPLINE);
    const std::vector<double> samples = playSamples(curve, 1, rate, rate);
    require(samples.size() == static_cast<std::size_t>(rate), "too few samples");
    for (std::size_t p = 1; p + 1 < points.size(); ++p) {
        const int at = static_cast<int>(std::lround(points[p].x * rate)), step = 200;
        const double before = (samples[at - 10] - samples[at - 10 - step]) * rate / step;
        const double after = (samples[at + 10 + step] - samples[at + 10]) * rate / step;
        expect(std::abs(before - after) < 0.5, "corner at " + text(points[p].x) + " s: slope "
                                                   + text(before) + " before and " + text(after) + " after");
    }
}

// The curve may rise above its points, but between points that are 0 or higher
// it never goes below 0: a negative loudness or probability makes no sense.
void testSplineNeverGoesBelowZero()
{
    const std::vector<std::vector<xy_point>> envelopes = {
        {{0, 1}, {0.3f, 0}, {1, 0}},               // falls, then stays silent
        {{0, 0}, {0.6f, 0}, {1, 1}},               // silent, then rises
        {{0, 1}, {0.45f, 0.02f}, {0.5f, 0}, {1, 0.5f}},
        {{0, 1}, {0.1f, 0.01f}, {0.9f, 0.01f}, {1, 1}},
    };
    for (std::size_t e = 0; e < envelopes.size(); ++e) {
        Envelope curve = makeEnvelope(envelopes[e], CUBIC_SPLINE);
        const std::vector<double> samples = playSamples(curve, 1, 10000, 10000);
        require(!samples.empty(), "nothing was played");
        const double lowest = *std::min_element(samples.begin(), samples.end());
        expect(lowest >= 0, "envelope " + std::to_string(e + 1) + " goes down to " + text(lowest));
    }
}

// The curve follows the real distances between the points. With a FIXED first
// segment they change with the duration, and so does the curve, also when the
// same envelope was used at another duration before.
void testSplineFollowsTheRealLengths()
{
    const std::vector<xy_point> points = {{0, 0}, {0.5f, 1}, {1, 0}};
    std::vector<envelope_segment> segments(2);
    segments[0].interType = segments[1].interType = CUBIC_SPLINE;
    segments[0].lengthType = FIXED;
    segments[1].lengthType = FLEXIBLE;
    Envelope curve(points, segments);
    for (const float duration : {1.0f, 2.5f, 1.0f}) {
        // From 0 to 1 in 0.5 s, then back to 0 in the rest of the time.
        const double slopeAtTop = 0;    // (0 - 0) / duration
        const double first = 0.5 * (1 + 0.5 * (3 - 2 - slopeAtTop + 0.5 * (1 + slopeAtTop - 2)));
        expectNear(curve.getValue(0.25f, duration), first,
                   "getValue halfway up, duration " + text(duration), 0.02);
        const std::vector<double> samples = playSamples(curve, duration, 1000, static_cast<int>(duration * 1000));
        require(samples.size() > 500, "too few samples");
        expectNear(samples[250], first, "played halfway up, duration " + text(duration), 0.005);
    }
    // Uneven heights, so the slope at the top depends on the second length.
    Envelope uneven({{0, 0}, {0.5f, 1}, {1, 2}}, segments);
    double before = -1;
    for (const float duration : {1.0f, 3.0f}) {
        const double topSlope = 2.0 / duration * 0.5;   // over the first segment
        const double halfway = 0.5 * (1 + 0.5 * (3 - 2 - topSlope + 0.5 * (1 + topSlope - 2)));
        expectNear(uneven.getValue(0.25f, duration), halfway,
                   "uneven heights, duration " + text(duration), 0.02);
        expect(std::abs(before - halfway) > 0.05, "the two durations should give different curves");
        before = halfway;
    }
}

// A Spline segment starts and ends exactly at its points, never jumps, and
// plays the same shape that getValue() reads. (These hold whatever curve is
// drawn between the points.)
void testSplineSegmentsGoThroughTheirPoints()
{
    const int rate = 10000;
    const std::vector<xy_point> points = {{0, 0}, {0.2f, 1}, {0.5f, 0.2f}, {0.6f, 0.2f}, {1, 0.8f}};
    Envelope played = makeEnvelope(points, CUBIC_SPLINE);
    Envelope looked = makeEnvelope(points, CUBIC_SPLINE);
    const std::vector<double> samples = playSamples(played, 1, rate, rate);
    require(samples.size() == static_cast<std::size_t>(rate),
            "1 s at " + std::to_string(rate) + " Hz should give that many samples, got "
                + std::to_string(samples.size()));
    for (const xy_point& point : points) {
        const std::size_t sample = std::min<std::size_t>(samples.size() - 1,
                                                         static_cast<std::size_t>(point.x * rate));
        expectNear(samples[sample], point.y, "played value at " + text(point.x) + " s", 0.005);
        expectNear(looked.getValue(point.x, 1), point.y, "getValue at " + text(point.x) + " s", 0.005);
    }
    double largestStep = 0.0, largestMismatch = 0.0;
    for (std::size_t k = 1; k < samples.size(); ++k) {
        largestStep = std::max(largestStep, std::abs(samples[k] - samples[k - 1]));
        const double read = looked.getValue(static_cast<m_value_type>(static_cast<double>(k) / rate), 1);
        largestMismatch = std::max(largestMismatch, std::abs(samples[k] - read));
    }
    expect(largestStep < 0.005, "the curve should be smooth, but jumps by " + text(largestStep));
    expect(largestMismatch < 0.02, "playback and getValue should agree, but differ by up to "
                                       + text(largestMismatch));
}

// Linear, Exponential and Spline segments can follow each other in any order:
// each starts where the one before it ended.
void testMixedSegmentTypesJoinUp()
{
    const std::vector<xy_point> points = {{0, 0.1f}, {0.25f, 1}, {0.5f, 0.3f}, {0.75f, 0.9f}, {1, 0.2f}};
    const interpolation_type types[] = {LINEAR, EXPONENTIAL, CUBIC_SPLINE};
    const int rate = 10000;
    for (int first = 0; first < 3; ++first)
        for (int step = 1; step < 3; ++step) {
            std::vector<envelope_segment> segments(4);
            std::string order;
            for (int i = 0; i < 4; ++i) {
                const int type = (first + i * step) % 3;
                segments[i].interType = types[type];
                segments[i].lengthType = FLEXIBLE;
                order += type == 0 ? "linear " : type == 1 ? "exponential " : "spline ";
            }
            Envelope mixed(points, segments);
            const std::vector<double> samples = playSamples(mixed, 1, rate, rate);
            require(samples.size() == static_cast<std::size_t>(rate), order + ": too few samples");
            for (const xy_point& point : points) {
                const std::size_t sample = std::min<std::size_t>(samples.size() - 1,
                                                                 static_cast<std::size_t>(point.x * rate));
                expectNear(samples[sample], point.y, order + "at " + text(point.x) + " s", 0.01);
            }
        }
}

// A Spline segment shorter than one sample gives its start value once and lets
// the envelope go on, like the other types. (The rest is linear, because a
// Spline there would swing above 1 after the steep start.)
void testSplineShorterThanASampleLetsTheEnvelopeGoOn()
{
    std::vector<envelope_segment> segments(2);
    segments[0].interType = CUBIC_SPLINE;
    segments[1].interType = LINEAR;
    segments[0].lengthType = segments[1].lengthType = FLEXIBLE;
    Envelope shortStart({{0, 0}, {0.001f, 1}, {1, 1}}, segments);
    const std::vector<double> samples = playSamples(shortStart, 1, 100, 100);
    require(samples.size() == 100, "expected 100 samples, got " + std::to_string(samples.size()));
    for (int k : {2, 50, 99})
        expectNear(samples[k], 1.0, "sample " + std::to_string(k) + ", after the short segment");
}

// A copy of a playback iterator continues from the same place as the
// original, and the two then play independently (and both can be destroyed).
void testCopiedIteratorContinuesIndependently()
{
    Envelope ramp = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0}});
    ramp.setDuration(1);
    ramp.setSamplingRate(100);
    Iterator<m_value_type> original = ramp.valueIterator();
    for (int k = 0; k < 30; ++k)
        original.next();
    {
        Iterator<m_value_type> copy(original);
        for (int k = 30; k < 70; ++k) {
            const double fromCopy = copy.next();
            if (std::abs(fromCopy - (k <= 50 ? k / 50.0 : (100 - k) / 50.0)) > 1.0e-3) {
                expect(false, "copy at sample " + std::to_string(k) + " gives " + text(fromCopy));
                break;
            }
        }
    }
    expectNear(original.next(), 0.6, "original at sample 30, after the copy played on and was destroyed", 1.0e-3);
}

// ---------------------------------------------------------------------------
// Changing and copying envelopes

// scale() multiplies every point, and getMaxValue() reports the new peak.
void testScaleMultipliesEveryPoint()
{
    Envelope triangle = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0.4f}});
    expectNear(triangle.getMaxValue(), 1.0, "peak before scaling");
    triangle.scale(2.5f);
    expectNear(triangle.getValue(0.5f, 1), 2.5, "peak value after scale(2.5)");
    expectNear(triangle.getValue(1, 1), 1.0, "end value after scale(2.5)");
    expectNear(triangle.getMaxValue(), 2.5, "getMaxValue after scale(2.5)");
}

// getMaxValue() reports the highest point, even when every point is negative.
void testMaxValueOfANegativeEnvelope()
{
    Envelope negative = makeEnvelope({{0, -3}, {0.5f, -1}, {1, -2}});
    expectNear(negative.getMaxValue(), -1.0, "highest point of an envelope from -3 to -1 to -2");
}

// getScaledValueNew(t, k) reads the value at t times k. Asking twice must give
// the same answer (the envelope itself must not keep getting scaled).
void testScaledValueDoesNotAccumulate()
{
    Envelope flat = makeEnvelope({{0, 1}, {1, 1}});
    expectNear(flat.getScaledValueNew(0.5, 2), 2.0, "first getScaledValueNew(0.5, 2)");
    expectNear(flat.getScaledValueNew(0.5, 2), 2.0, "second getScaledValueNew(0.5, 2)");
    expectNear(flat.getValue(0.5f, 1), 1.0, "the envelope itself after getScaledValueNew");
}

// clone() and the copy constructor give independent envelopes with the same
// shape; changing one leaves the other alone.
void testCopiesAreIndependent()
{
    Envelope original = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0}}, LINEAR, {FIXED, FLEXIBLE});
    std::unique_ptr<Envelope> cloned(original.clone());
    Envelope copied(original);

    expectNear(cloned->getValue(0.5f, 2), 1.0, "clone keeps the FIXED attack (peak at 0.5 s of 2 s)");
    expectNear(copied.getValue(0.5f, 2), 1.0, "copy keeps the FIXED attack (peak at 0.5 s of 2 s)");

    cloned->scale(3);
    copied.setPoint(1, xy_point(0.5f, 0.2f));
    expectNear(original.getValue(0.5f, 1), 1.0, "original peak after changing the clone and the copy");
    expectNear(cloned->getValue(0.5f, 1), 3.0, "clone peak after scale(3)");
    expectNear(copied.getValue(0.5f, 1), 0.2, "copy peak after setPoint");
}

// A copy of an envelope that has already been played plays the same shape
// when it's played at the same duration and rate.
void testCopyOfAPlayedEnvelopePlays()
{
    Envelope ramp = makeEnvelope({{0, 0}, {1, 1}});
    playSamples(ramp, 1, 100, 100);
    Envelope copy(ramp);
    const std::vector<double> samples = playSamples(copy, 1, 100, 100);
    require(samples.size() == 100, "the copy should give 100 samples, got "
                                       + std::to_string(samples.size()));
    expectNear(samples[50], 0.5, "the copy's sample 50", 1.0e-3);
    expectNear(samples[99], 0.99, "the copy's sample 99", 1.0e-3);
}

// addToShape() appends another envelope after the end of this one.
void testAddToShapeAppendsAfterTheEnd()
{
    Envelope attack = makeEnvelope({{0, 0}, {1, 1}});
    Envelope release = makeEnvelope({{0, 1}, {1, 0}});
    attack.addToShape(&release);
    expectNear(attack.getPoint(2).x, 2.0, "appended end point moves to x=2");
    expectNear(attack.getValue(1, 2), 1.0, "joined shape peaks where the two meet");
    expectNear(attack.getValue(1.5f, 2), 0.5, "halfway down the appended part");
    expectNear(attack.getValue(2, 2), 0.0, "joined shape ends at the appended end value");
}

// multiply() gives an envelope whose value at each point of either input is
// the product of the two inputs there.
void testMultiplyGivesTheProductAtEachPoint()
{
    Envelope triangle = makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0.5f}});
    Envelope ramp = makeEnvelope({{0, 0.5f}, {0.25f, 1}, {1, 2}});
    std::unique_ptr<Envelope> product(triangle.multiply(triangle, ramp));
    require(product != nullptr, "multiply returned nullptr");
    const std::vector<xy_point> points = product->getPoints();
    require(points.size() == 4,
            "the product should have a point at x = 0, 0.25, 0.5 and 1, got "
                + std::to_string(points.size()) + " points");
    const double expectedX[] = {0, 0.25, 0.5, 1};
    // triangle * ramp at each x: 0*0.5, 0.5*1, 1*(1+1/3), 0.5*2
    const double expectedY[] = {0, 0.5, 4.0 / 3.0, 1};
    for (int i = 0; i < 4; ++i) {
        expectNear(points.at(i).x, expectedX[i], "product point " + std::to_string(i) + " x", 1.0e-3);
        expectNear(points.at(i).y, expectedY[i], "product point " + std::to_string(i) + " y", 0.02);
    }
}

// ---------------------------------------------------------------------------
// The envelope library (how projects store their envelopes)

// Every envelope in the library text is loaded, whether or not the text ends
// with a line break (a hand-edited project may not have one).
void testLibraryLoadsEveryEnvelope()
{
    const std::string twoEnvelopes =
        "Envelope 1\n0 0 LINEAR FLEXIBLE\n1 1\n"
        "Envelope 2\n0 1 EXPONENTIAL FIXED\n1 0";
    for (const bool trailingNewline : {true, false}) {
        const std::string label = trailingNewline ? "with a final line break"
                                                  : "without a final line break";
        TempFile file("load");
        {
            std::ofstream out(file.path);
            out << twoEnvelopes << (trailingNewline ? "\n" : "");
        }
        EnvelopeLibrary library;
        const int loaded = library.loadLibraryNewFormat(file.c_str());
        expect(loaded == 2, label + ": expected 2 envelopes, got " + std::to_string(loaded));
        if (loaded != 2)
            continue;
        std::unique_ptr<Envelope> second(library.getEnvelope(2));
        expectNear(second->getValue(0, 1), 1.0, label + ": envelope 2 starts at 1", 0.035);
        expect(second->getSegmentInterpolationType(0) == EXPONENTIAL,
               label + ": envelope 2 keeps its EXPONENTIAL segment");
        expect(second->getSegmentLengthType(0) == FIXED,
               label + ": envelope 2 keeps its FIXED segment");
    }
}

// Saving a library and loading the file back gives the same envelopes.
void testLibrarySaveThenLoadKeepsEnvelopes()
{
    EnvelopeLibrary saved;
    saved.addEnvelope(new Envelope(makeEnvelope({{0, 0}, {0.3f, 1}, {1, 0.25f}}, LINEAR,
                                                {FIXED, FLEXIBLE})));
    saved.addEnvelope(new Envelope(makeEnvelope({{0, 1}, {1, 0}}, CUBIC_SPLINE)));

    TempFile file("save");
    require(saved.saveLibrary(file.c_str()), "saveLibrary reported failure");
    EnvelopeLibrary loaded;
    require(loaded.loadLibrary(file.c_str()) == 2, "the saved file should load 2 envelopes");

    for (int number = 1; number <= 2; ++number) {
        std::unique_ptr<Envelope> before(saved.getEnvelope(number));
        std::unique_ptr<Envelope> after(loaded.getEnvelope(number));
        const std::vector<xy_point> beforePoints = before->getPoints();
        const std::vector<xy_point> afterPoints = after->getPoints();
        const std::string label = "envelope " + std::to_string(number);
        if (beforePoints.size() != afterPoints.size()) {
            expect(false, label + ": point count changed from "
                              + std::to_string(beforePoints.size()) + " to "
                              + std::to_string(afterPoints.size()));
            continue;
        }
        for (std::size_t i = 0; i < beforePoints.size(); ++i) {
            const std::string point = label + " point " + std::to_string(i);
            expectNear(afterPoints.at(i).x, beforePoints.at(i).x, point + " x", 1.0e-3);
            expectNear(afterPoints.at(i).y, beforePoints.at(i).y, point + " y", 1.0e-3);
        }
        for (int s = 0; s + 1 < static_cast<int>(beforePoints.size()); ++s) {
            const std::string segment = label + " segment " + std::to_string(s);
            expect(after->getSegmentInterpolationType(s) == before->getSegmentInterpolationType(s),
                   segment + " interpolation type changed");
            expect(after->getSegmentLengthType(s) == before->getSegmentLengthType(s),
                   segment + " FIXED/FLEXIBLE changed");
        }
    }
}

// getEnvelope() hands out a copy, so changing it can't change the library;
// asking for a number past the end gives nullptr instead of crashing.
void testLibraryHandsOutIndependentCopies()
{
    EnvelopeLibrary library;
    library.addEnvelope(new Envelope(makeEnvelope({{0, 0}, {1, 1}})));
    {
        std::unique_ptr<Envelope> borrowed(library.getEnvelope(1));
        borrowed->scale(5);
    }
    std::unique_ptr<Envelope> again(library.getEnvelope(1));
    expectNear(again->getValue(1, 1), 1.0, "library envelope after a copy of it was scaled");
    expect(library.getEnvelope(2) == nullptr, "getEnvelope past the end should give nullptr");
}

// Assigning one library to another copies its envelopes, so the copy still
// works after the original is gone.
void testLibraryAssignmentCopiesEnvelopes()
{
    EnvelopeLibrary copy;
    {
        EnvelopeLibrary original;
        original.addEnvelope(new Envelope(makeEnvelope({{0, 0}, {0.5f, 1}, {1, 0}})));
        copy = original;
    }
    expect(copy.size() == 1, "the assigned library should hold 1 envelope, got "
                                 + std::to_string(copy.size()));
    if (copy.size() == 1) {
        std::unique_ptr<Envelope> envelope(copy.getEnvelope(1));
        expectNear(envelope->getValue(0.5f, 1), 1.0, "assigned envelope's peak after the original is gone");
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
    } catch (const RequirementFailed& e) {
        std::cerr << "FAILED [" << name << "]: " << e.message
                  << " (stopped this test; later checks depend on it)\n";
        ++currentTestFailures;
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

    runTest("testLinearRampFollowsItsPoints", testLinearRampFollowsItsPoints, failedTests);
    runTest("testMultiSegmentShapePeaksAtItsBreakpoint", testMultiSegmentShapePeaksAtItsBreakpoint, failedTests);
    runTest("testFlexibleSegmentsStretchToTheDuration", testFlexibleSegmentsStretchToTheDuration, failedTests);
    runTest("testFixedSegmentKeepsItsLengthInSeconds", testFixedSegmentKeepsItsLengthInSeconds, failedTests);
    runTest("testShortDurationDoesNotChangeTheEnvelope", testShortDurationDoesNotChangeTheEnvelope, failedTests);
    runTest("testAllFixedSegmentsScaleToFit", testAllFixedSegmentsScaleToFit, failedTests);
    runTest("testExponentialCurvesBendTheRightWay", testExponentialCurvesBendTheRightWay, failedTests);
    runTest("testExponentialSegmentsPlayFromTheirStart", testExponentialSegmentsPlayFromTheirStart, failedTests);
    runTest("testExponentialSegmentShorterThanASampleGivesItsStart",
            testExponentialSegmentShorterThanASampleGivesItsStart, failedTests);
    runTest("testLinearSegmentShorterThanASampleLetsTheEnvelopeGoOn",
            testLinearSegmentShorterThanASampleLetsTheEnvelopeGoOn, failedTests);
    runTest("testGpuExponentialCurveMatchesPlayback", testGpuExponentialCurveMatchesPlayback, failedTests);
    runTest("testGpuSharedVibratoSineGivesTheSameFrequency",
            testGpuSharedVibratoSineGivesTheSameFrequency, failedTests);
    runTest("testGpuMemoryBudgetFitsTheCard", testGpuMemoryBudgetFitsTheCard, failedTests);
    runTest("testGpuCarrierStepIsPmod", testGpuCarrierStepIsPmod, failedTests);
    runTest("testGpuFloatSineGivesTheDoublesFloat", testGpuFloatSineGivesTheDoublesFloat, failedTests);
    runTest("testGpuLinearPiecesGiveTheAdditionsValues",
            testGpuLinearPiecesGiveTheAdditionsValues, failedTests);
    runTest("testSampledVariableOfOneValueGivesThatValue",
            testSampledVariableOfOneValueGivesThatValue, failedTests);
    runTest("testSampledVariableOfMinusZeroBecomesPlusZero",
            testSampledVariableOfMinusZeroBecomesPlusZero, failedTests);
    runTest("testValueIteratorPlaysTheShapeSampleBySample", testValueIteratorPlaysTheShapeSampleBySample, failedTests);
    runTest("testValueIteratorMatchesGetValue", testValueIteratorMatchesGetValue, failedTests);
    runTest("testIteratorFillMatchesNext", testIteratorFillMatchesNext, failedTests);
    runTest("testValueRunsMatchGetValue", testValueRunsMatchGetValue, failedTests);
    runTest("testSplineIsACurveNotALine", testSplineIsACurveNotALine, failedTests);
    runTest("testSplineSegmentsMeetWithoutACorner", testSplineSegmentsMeetWithoutACorner, failedTests);
    runTest("testSplineNeverGoesBelowZero", testSplineNeverGoesBelowZero, failedTests);
    runTest("testSplineFollowsTheRealLengths", testSplineFollowsTheRealLengths, failedTests);
    runTest("testSplineSegmentsGoThroughTheirPoints", testSplineSegmentsGoThroughTheirPoints, failedTests);
    runTest("testMixedSegmentTypesJoinUp", testMixedSegmentTypesJoinUp, failedTests);
    runTest("testSplineShorterThanASampleLetsTheEnvelopeGoOn", testSplineShorterThanASampleLetsTheEnvelopeGoOn, failedTests);
    runTest("testCopiedIteratorContinuesIndependently", testCopiedIteratorContinuesIndependently, failedTests);
    runTest("testScaleMultipliesEveryPoint", testScaleMultipliesEveryPoint, failedTests);
    runTest("testMaxValueOfANegativeEnvelope", testMaxValueOfANegativeEnvelope, failedTests);
    runTest("testScaledValueDoesNotAccumulate", testScaledValueDoesNotAccumulate, failedTests);
    runTest("testCopiesAreIndependent", testCopiesAreIndependent, failedTests);
    runTest("testCopyOfAPlayedEnvelopePlays", testCopyOfAPlayedEnvelopePlays, failedTests);
    runTest("testAddToShapeAppendsAfterTheEnd", testAddToShapeAppendsAfterTheEnd, failedTests);
    runTest("testMultiplyGivesTheProductAtEachPoint", testMultiplyGivesTheProductAtEachPoint, failedTests);
    runTest("testLibraryLoadsEveryEnvelope", testLibraryLoadsEveryEnvelope, failedTests);
    runTest("testLibrarySaveThenLoadKeepsEnvelopes", testLibrarySaveThenLoadKeepsEnvelopes, failedTests);
    runTest("testLibraryHandsOutIndependentCopies", testLibraryHandsOutIndependentCopies, failedTests);
    runTest("testLibraryAssignmentCopiesEnvelopes", testLibraryAssignmentCopiesEnvelopes, failedTests);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " LASS envelope test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }

    std::cerr << "\nAll LASS envelope tests passed\n";
    return 0;
}
