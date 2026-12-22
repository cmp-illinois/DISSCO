// Tests for BiQuadFilter, the filter behind LASSIE's Filter field (MakeFilter):
// low pass, high pass, band pass, notch, peaking, low shelf and high shelf.
// They play sine waves through a filter and measure how loud each comes out,
// and compare that with the published design the filter follows (the "Audio EQ
// Cookbook" named in BiQuadFilter.h). Run through ctest (LASS.Filters).
// -- Tony Chai, 2026
#include "StandardHeaders.h"
#include "BiQuadFilter.h"
#include "MultiTrack.h"
#include "SoundSample.h"
#include "Track.h"
#include "Types.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::string currentTest;
int currentTestFailures = 0;

void expect(bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAILED [" << currentTest << "]: " << message << '\n';
        ++currentTestFailures;
    }
}

std::string text(double value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

constexpr double pi = 3.14159265358979323846;  // MSVC has no M_PI by default

// The filter types, numbered as cmod passes them.
struct FilterType {
    int number;
    std::string name;
};
const std::vector<FilterType> filterTypes = {
    {0, "low pass"}, {1, "high pass"}, {2, "band pass"}, {3, "notch"},
    {4, "peaking"}, {5, "low shelf"}, {6, "high shelf"}};

struct Settings {
    int type;
    double gain;       // dB, only used by peaking and the shelves
    double frequency;  // Hz
    double bandwidth;  // octaves
    double rate = 44100;
};

std::unique_ptr<BiQuadFilter> makeFilter(const Settings& s)
{
    return std::make_unique<BiQuadFilter>(
        s.type, static_cast<m_sample_type>(s.gain), static_cast<m_sample_type>(s.frequency),
        static_cast<m_sample_type>(s.rate), static_cast<m_sample_type>(s.bandwidth));
}

// How much louder (in dB) a sine wave of this frequency comes out of the
// filter: played for one second to let the filter settle, then measured over
// the next second. Whole numbers of Hz fit exactly into that second.
double measuredGain(const Settings& s, double sine)
{
    const std::unique_ptr<BiQuadFilter> filter = makeFilter(s);
    const int rate = static_cast<int>(s.rate);
    double re = 0.0, im = 0.0;
    for (int i = 0; i < 2 * rate; ++i) {
        const double angle = 2.0 * pi * sine * (i % rate) / rate;
        const double out = filter->do_filter(static_cast<m_sample_type>(std::sin(angle)));
        if (i >= rate) {
            re += out * std::cos(angle);
            im += out * std::sin(angle);
        }
    }
    return 20.0 * std::log10(std::max(1.0e-6, 2.0 * std::hypot(re, im) / rate));
}

// The same gain worked out from the cookbook's formulas:
//   H(z) = (b0 + b1/z + b2/z^2) / (a0 + a1/z + a2/z^2), z = e^(i*2*pi*sine/rate)
double cookbookGain(const Settings& s, double sine)
{
    const double A = std::pow(10.0, s.gain / 40.0);
    const double omega = 2.0 * pi * s.frequency / s.rate;
    const double sn = std::sin(omega), cs = std::cos(omega);
    const double alpha = sn * std::sinh(std::log(2.0) / 2.0 * s.bandwidth * omega / sn);
    const double shelf = std::sqrt(2.0 * A) * sn;
    double b0 = 0, b1 = 0, b2 = 0, a0 = 1 + alpha, a1 = -2 * cs, a2 = 1 - alpha;
    switch (s.type) {
    case 0: b0 = b2 = (1 - cs) / 2; b1 = 1 - cs; break;
    case 1: b0 = b2 = (1 + cs) / 2; b1 = -(1 + cs); break;
    case 2: b0 = alpha; b2 = -alpha; break;
    case 3: b0 = b2 = 1; b1 = -2 * cs; break;
    case 4:
        b0 = 1 + alpha * A; b1 = -2 * cs; b2 = 1 - alpha * A;
        a0 = 1 + alpha / A; a2 = 1 - alpha / A;
        break;
    case 5:
        b0 = A * ((A + 1) - (A - 1) * cs + shelf);
        b1 = 2 * A * ((A - 1) - (A + 1) * cs);
        b2 = A * ((A + 1) - (A - 1) * cs - shelf);
        a0 = (A + 1) + (A - 1) * cs + shelf;
        a1 = -2 * ((A - 1) + (A + 1) * cs);
        a2 = (A + 1) + (A - 1) * cs - shelf;
        break;
    default:
        b0 = A * ((A + 1) + (A - 1) * cs + shelf);
        b1 = -2 * A * ((A - 1) + (A + 1) * cs);
        b2 = A * ((A + 1) + (A - 1) * cs - shelf);
        a0 = (A + 1) - (A - 1) * cs + shelf;
        a1 = 2 * ((A - 1) - (A + 1) * cs);
        a2 = (A + 1) - (A - 1) * cs - shelf;
    }
    const std::complex<double> back = std::polar(1.0, -2.0 * pi * sine / s.rate);  // 1/z
    return 20.0 * std::log10(std::max(1.0e-6,
        std::abs((b0 + b1 * back + b2 * back * back) / (a0 + a1 * back + a2 * back * back))));
}

// Below -60 dB nothing is audible, so everything quieter counts as equal.
void expectCookbookGain(const Settings& s, const std::string& name, const std::vector<double>& sines)
{
    for (double sine : sines) {
        const double wanted = std::max(-60.0, cookbookGain(s, sine));
        const double actual = std::max(-60.0, measuredGain(s, sine));
        expect(std::abs(actual - wanted) <= 0.2,
               name + " at " + text(s.frequency) + " Hz, " + text(s.bandwidth) + " octaves, "
                   + text(s.gain) + " dB: a " + text(sine) + " Hz sine should change by "
                   + text(wanted) + " dB, but changes by " + text(actual) + " dB");
    }
}

// ---------------------------------------------------------------------------

// What each type is for, in plain numbers (1000 Hz, 1 octave). These don't
// use the formulas above, so a mistake there can't hide one in the filter.
void testEachTypeDoesWhatItsNameSays()
{
    auto expectAbout = [](const Settings& s, const std::string& what, double sine, double low,
                          double high) {
        const double gain = measuredGain(s, sine);
        expect(gain >= low && gain <= high,
               what + ": a " + text(sine) + " Hz sine should change by " + text(low) + " to "
                   + text(high) + " dB, but changes by " + text(gain) + " dB");
    };
    const Settings low{0, 0, 1000, 1}, high{1, 0, 1000, 1}, band{2, 0, 1000, 1},
        notch{3, 0, 1000, 1};
    expectAbout(low, "low pass keeps low sounds", 100, -0.5, 0.5);
    expectAbout(low, "low pass removes high sounds", 8000, -100, -30);
    expectAbout(high, "high pass keeps high sounds", 8000, -0.5, 0.5);
    expectAbout(high, "high pass removes low sounds", 100, -100, -30);
    expectAbout(band, "band pass keeps its center", 1000, -0.5, 0.5);
    expectAbout(band, "band pass removes low sounds", 100, -100, -15);
    expectAbout(band, "band pass removes high sounds", 8000, -100, -15);
    expectAbout(notch, "notch removes its center", 1000, -200, -40);
    expectAbout(notch, "notch keeps low sounds", 100, -0.5, 0.5);
    expectAbout(notch, "notch keeps high sounds", 8000, -0.5, 0.5);
    for (double gain : {12.0, -6.0}) {
        const std::string dB = " " + text(gain) + " dB";
        expectAbout({4, gain, 1000, 1}, "peaking" + dB + " changes its center", 1000, gain - 0.5, gain + 0.5);
        expectAbout({4, gain, 1000, 1}, "peaking" + dB + " leaves low sounds", 100, -0.5, 0.5);
        expectAbout({5, gain, 1000, 1}, "low shelf" + dB + " changes low sounds", 100, gain - 0.5, gain + 0.5);
        expectAbout({5, gain, 1000, 1}, "low shelf" + dB + " leaves high sounds", 8000, -0.5, 0.5);
        expectAbout({6, gain, 1000, 1}, "high shelf" + dB + " changes high sounds", 8000, gain - 0.5, gain + 0.5);
        expectAbout({6, gain, 1000, 1}, "high shelf" + dB + " leaves low sounds", 100, -0.5, 0.5);
    }
}

// The whole curve follows the published design, for every type.
void testEveryTypeFollowsThePublishedDesign()
{
    for (const FilterType& type : filterTypes)
        expectCookbookGain({type.number, 12, 1000, 1}, type.name,
                           {100, 500, 800, 1000, 1300, 2000, 8000});
}

// Other center frequencies, bandwidths, gains and sample rates work too.
void testSettingsReachTheFilter()
{
    for (const FilterType& type : filterTypes) {
        expectCookbookGain({type.number, -9, 300, 0.5}, type.name, {150, 300, 600});
        expectCookbookGain({type.number, 6, 5000, 2}, type.name, {2500, 5000, 10000});
        expectCookbookGain({type.number, 6, 3000, 1, 96000}, type.name, {1500, 3000, 6000});
    }
}

// Filtering must fade out after the sound stops, never ring on or grow.
void testFilteredClickFadesOut()
{
    for (const FilterType& type : filterTypes) {
        const std::unique_ptr<BiQuadFilter> filter = makeFilter({type.number, 12, 1000, 1});
        double early = 0.0, late = 0.0;
        for (int i = 0; i < 44100; ++i) {
            const double out = std::abs(filter->do_filter(i == 0 ? 1.0f : 0.0f));
            (i < 441 ? early : late) = std::max(i < 441 ? early : late, i < 441 || i >= 22050 ? out : 0.0);
        }
        expect(early > 1.0e-3, type.name + ": a click should be heard, but its loudest sample is " + text(early));
        expect(late < 1.0e-6, type.name + ": half a second after a click the sound should be gone, "
                                          "but reaches " + text(late));
    }
}

// Every channel of a sound is filtered on its own: channels that go in equal
// come out equal, although the first one ends loudly.
void testChannelsDontLeakIntoEachOther()
{
    const bool amplitudeTrackingBefore = Track::amplitudeTrackingEnabled();
    Track::setAmplitudeTracking(false);
    constexpr m_sample_count_type samples = 2000;
    MultiTrack sound(3, samples, 44100);
    for (int c = 0; c < 3; ++c)
        for (m_sample_count_type i = 0; i < samples; ++i)
            sound.get(c)->getWave()[i] = static_cast<float>(0.8 * std::cos(2.0 * pi * 300.0 * i / 44100.0));
    for (const FilterType& type : filterTypes) {
        const std::unique_ptr<BiQuadFilter> filter = makeFilter({type.number, 12, 1000, 1});
        const std::unique_ptr<MultiTrack> filtered(&filter->do_filter_MultiTrack(sound));
        expect(filtered->size() == 3, type.name + ": 3 channels went in, "
                                          + std::to_string(filtered->size()) + " came out");
        for (int c = 0; c < filtered->size(); ++c) {
            SoundSample& wave = filtered->get(c)->getWave();
            expect(wave.getSampleCount() == samples && wave.getSamplingRate() == 44100,
                   type.name + ": channel " + std::to_string(c + 1) + " changed its length or sample rate");
            double difference = 0.0;
            for (m_sample_count_type i = 0; i < std::min(samples, wave.getSampleCount()); ++i)
                difference = std::max(difference, std::abs(static_cast<double>(wave[i])
                                                           - filtered->get(0)->getWave()[i]));
            expect(difference == 0.0, type.name + ": channel " + std::to_string(c + 1)
                                          + " should equal channel 1, but differs by up to " + text(difference));
        }
    }
    Track::setAmplitudeTracking(amplitudeTrackingBefore);
}

// reset() makes a used filter behave like a new one (Filter.h promises this).
void testResetMakesTheFilterNewAgain()
{
    for (const FilterType& type : filterTypes) {
        const Settings settings{type.number, 12, 1000, 1};
        const std::unique_ptr<BiQuadFilter> used = makeFilter(settings), fresh = makeFilter(settings);
        for (int i = 0; i < 1001; ++i)
            used->do_filter(static_cast<m_sample_type>(std::cos(0.05 * i)));
        used->reset();
        double difference = 0.0;
        for (int i = 0; i < 1000; ++i) {
            const m_sample_type in = static_cast<m_sample_type>(std::cos(0.3 * i));
            difference = std::max(difference, std::abs(static_cast<double>(used->do_filter(in)) - fresh->do_filter(in)));
        }
        expect(difference == 0.0, type.name + ": after reset() the output differs from a new filter's by up to "
                                      + text(difference));
    }
}

void testUnknownTypeIsRefused()
{
    for (int type : {-1, 7}) {
        bool refused = false;
        try {
            makeFilter({type, 0, 1000, 1});
        } catch (const std::invalid_argument&) {
            refused = true;
        }
        expect(refused, "filter type " + std::to_string(type) + " should be refused with std::invalid_argument");
    }
}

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
    if (currentTestFailures > 0)
        failedTests.push_back(name);
    else
        std::cerr << "OK   " << name << '\n';
}

} // namespace

int main()
{
    std::vector<std::string> failedTests;
    runTest("testEachTypeDoesWhatItsNameSays", testEachTypeDoesWhatItsNameSays, failedTests);
    runTest("testEveryTypeFollowsThePublishedDesign", testEveryTypeFollowsThePublishedDesign, failedTests);
    runTest("testSettingsReachTheFilter", testSettingsReachTheFilter, failedTests);
    runTest("testFilteredClickFadesOut", testFilteredClickFadesOut, failedTests);
    runTest("testChannelsDontLeakIntoEachOther", testChannelsDontLeakIntoEachOther, failedTests);
    runTest("testResetMakesTheFilterNewAgain", testResetMakesTheFilterNewAgain, failedTests);
    runTest("testUnknownTypeIsRefused", testUnknownTypeIsRefused, failedTests);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " LASS filter test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }
    std::cerr << "\nAll LASS filter tests passed\n";
    return 0;
}
