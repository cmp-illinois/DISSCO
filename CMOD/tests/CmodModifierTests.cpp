// Tests for what Bottom modifiers do to the sound cmod writes, starting with
// RING_MOD (Type 8, added in #236) and DETUNE (Type 3, which only applies to
// whole sounds). -- Tony Chai, 2026
//
// Usage (ctest passes this): CmodModifierTests <cmod>
//
// Each test writes a small project (one Bottom making one 1-second sound
// from 440 Hz, with 2 harmonic partials: 440 and 880 Hz), runs the real cmod
// program on it with synthesis on, and measures how loud each frequency is in
// the sound file. Results are compared with the same project without the
// modifier, so loudness and panning cancel out.
//
// Ring modulation at depth m and rate r multiplies a partial by
// (1 - m) + m*sin(2*pi*r*t): at depth 1 a partial at f Hz disappears and
// two sidebands at f - r and f + r appear, each half as loud as it was.

#ifdef _WIN32
// Lets the test open sound files whose paths aren't in the Windows code page.
// Only on Windows: older libsndfile (Ubuntu 22.04) declares sf_wchar_open
// with Windows types whenever this is defined.
#define ENABLE_SNDFILE_WINDOWS_PROTOTYPES 1
#endif
#include <sndfile.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;

namespace {

std::string currentTest;
int currentTestFailures = 0;
fs::path cmodProgram;

void expect(bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAILED [" << currentTest << "]: " << message << '\n';
        ++currentTestFailures;
    }
}

// Thrown by require() to stop just the current test when the following
// checks depend on this one (e.g. cmod failed, so there's no sound to measure).
struct RequirementFailed : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void require(bool condition, const std::string& message)
{
    if (!condition)
        throw RequirementFailed(message);
}

std::string readFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// Escapes text to sit inside an XML element (PartialResultString holds XML
// as text, the way LASSIE saves it).
std::string escapeXml(const std::string& text)
{
    std::string out;
    for (char c : text) {
        switch (c) {
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '&': out += "&amp;"; break;
        default: out += c;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Writing test projects

constexpr double pi = 3.14159265358979323846;  // MSVC has no M_PI by default
constexpr int sampleRate = 44100;
constexpr double fundamental = 440.0;   // partial 1; partial 2 is 880 Hz
constexpr double ringRate = 100.0;      // Hz, the ring modulator's frequency

// A constant envelope at `value` (library Envelope 1 is 1.0 throughout),
// the way LASSIE's Insert Function writes one. cmod takes only functions
// here, not plain numbers.
std::string constant(const std::string& value)
{
    return "<Fun><Name>EnvLib</Name><Env>1</Env><Scale>" + value + "</Scale></Fun>";
}

// One modifier on the Bottom, as LASSIE saves it. applyHow 0 = SOUND
// (Amplitude/Rate fields), 1 = PARTIAL (partialRows).
struct ModifierSpec {
    std::string type = "8";
    int applyHow = 0;
    std::string amplitude;
    std::string rate;
    std::string width;
    // DETUNE by SOUND only: spread (0 to 1), direction (- detune, + tune)
    // and velocity (-1 to 1).
    std::string detuneSpread;
    std::string detuneDirection;
    std::string detuneVelocity;
    // How likely a sound gets the modifier: 1 always, 0 never.
    std::string defaultOn = "1";
    // PARTIAL only: one row per partial, from partial 1:
    // {probability, magnitude, width, rate}.
    std::vector<std::vector<std::string>> partialRows;
};

std::string modifierXml(const ModifierSpec& modifier)
{
    std::string rows;
    if (modifier.applyHow == 1) {
        rows = "<Fun><Name>Partials</Name><Envelopes>";
        for (const auto& row : modifier.partialRows)
            for (const std::string& value : row)
                rows += "<Envelope>" + value + "</Envelope>";
        rows = escapeXml(rows + "</Envelopes></Fun>");
    }
    auto field = [](const std::string& tag, const std::string& value) {
        return value.empty() ? "<" + tag + "/>" : "<" + tag + ">" + value + "</" + tag + ">";
    };
    return "<Modifier><Type>" + modifier.type + "</Type><ApplyHow>"
        + std::to_string(modifier.applyHow) + "</ApplyHow>"
        + field("Amplitude", modifier.amplitude) + field("Rate", modifier.rate)
        + field("Width", modifier.width) + field("DetuneSpread", modifier.detuneSpread)
        + field("DetuneDirection", modifier.detuneDirection)
        + field("DetuneVelocity", modifier.detuneVelocity)
        + field("PartialResultString", rows)
        + "<Usage defaultOn=\"" + modifier.defaultOn + "\" id=\"88888888-8888-4888-8888-888888888888\">"
          "<Exceptions/></Usage></Modifier>";
}

// A 1-second piece: the Top "0" places the Bottom "s1" over the whole second,
// and "s1" makes one 440 Hz sound from the 2-partial spectrum "sp1", with the
// given modifier (or none).
std::string projectXml(const std::optional<ModifierSpec>& modifier)
{
    const std::string constantOne =
        "<Fun><Name>EnvLib</Name><Env>1</Env><Scale>1</Scale></Fun>";
    const std::string center =
        "<Fun><Name>EnvLib</Name><Env>1</Env><Scale>0.5</Scale></Fun>";
    auto event = [](const std::string& type, const std::string& name,
                    const std::string& startUnit, const std::string& durationUnit,
                    const std::string& child, const std::string& childType) {
        return "<Event orderInPalette=\"\"><EventType>" + type + "</EventType><Name>" + name
            + "</Name><MaxChildDuration>1000</MaxChildDuration><EDUPerBeat>60</EDUPerBeat>"
              "<TimeSignature><Entry1>4</Entry1><Entry2>4</Entry2></TimeSignature>"
              "<Tempo><MethodFlag>0</MethodFlag><Prefix>0</Prefix><NoteValue>2</NoteValue>"
              "<FractionEntry1/><FractionEntry2/><ValueEntry>60</ValueEntry></Tempo>"
              "<NumberOfChildren><MethodFlag>0</MethodFlag><Entry1>1</Entry1><Entry2/><Entry3/>"
              "</NumberOfChildren><ChildEventDefinition><Entry1>0</Entry1><Entry2>0</Entry2>"
              "<Entry3>1</Entry3><AttackSieve/><DurationSieve/><DefinitionFlag>0</DefinitionFlag>"
              "<StartTypeFlag>" + startUnit + "</StartTypeFlag><DurationTypeFlag>" + durationUnit
            + "</DurationTypeFlag></ChildEventDefinition><Layers><Layer><ByLayer/>"
              "<DiscretePackages><Package><EventName>" + child + "</EventName><EventType>"
            + childType + "</EventType><Weight>1</Weight><AttackEnvelope/>"
              "<AttackEnvelopeScale>1</AttackEnvelopeScale><DurationEnvelope/>"
              "<DurationEnvelopeScale>1</DurationEnvelopeScale></Package></DiscretePackages>"
              "</Layer></Layers><Spatialization/><Reverb/><Filter/>";
    };

    std::string xml =
        "<?xml version='1.0' encoding='UTF-8'?><ProjectRoot><ProjectConfiguration>"
        "<Title>modifiers</Title><FileFlag>THMLBsnv</FileFlag><TopEvent>0</TopEvent>"
        "<PieceStartTime>0</PieceStartTime><Duration>1</Duration><Synthesis>True</Synthesis>"
        "<Score>False</Score><GrandStaff>False</GrandStaff><NumberOfStaff>1</NumberOfStaff>"
        "<NumberOfChannels>2</NumberOfChannels><SampleRate>44100</SampleRate>"
        "<SampleSize>24</SampleSize><NumberOfThreads>1</NumberOfThreads>"
        "<OutputParticel>False</OutputParticel><Seed>modifiers</Seed>"
        "</ProjectConfiguration><NoteModifiers><DefaultModifiers/><CustomModifiers/></NoteModifiers>"
        "<EnvelopeLibrary>\n1\nEnvelope 1\n2\n"
        "0.000     1.000     LINEAR              FLEXIBLE    1.000\n"
        "1.000     1.000\n</EnvelopeLibrary><MarkovModelLibrary>\n0\n</MarkovModelLibrary><Events>";
    // Top: one Bottom child over the whole piece (start/duration in seconds).
    xml += event("0", "0", "2", "2", "s1", "4") + "<Modifiers/></Event>";
    // Bottom: one sound over the whole Bottom (start/duration as fractions).
    xml += event("4", "s1", "0", "0", "sp1", "5")
        + "<ExtraInfo><FrequencyInfo><FrequencyFlag>2</FrequencyFlag>"
          "<FrequencyContinuumFlag>0</FrequencyContinuumFlag><FrequencyEntry1>440"
          "</FrequencyEntry1><FrequencyEntry2/></FrequencyInfo><Loudness>45</Loudness>"
          "<Phase>0</Phase><Spatialization><Fun><Name>SPA</Name><Method>STEREO</Method>"
          "<Apply>SOUND</Apply><Channels><Partials><P>" + center + "</P></Partials></Channels>"
          "</Fun></Spatialization><Reverb/><Filter/>"
          "<ModifierUsage samplingScope=\"per-sound\" version=\"1\"/><Modifiers>"
        + (modifier ? modifierXml(*modifier) : "") + "</Modifiers></ExtraInfo></Event>";
    // Spectrum: 2 equally loud harmonic partials.
    xml += "<Event orderInPalette=\"0\"><EventType>5</EventType><Name>sp1</Name>"
           "<NumberOfPartials>2</NumberOfPartials><Deviation>0</Deviation><GenerateSpectrum/>"
           "<Spectrum><Partial>" + constantOne + "</Partial><Partial>" + constantOne
        + "</Partial></Spectrum></Event>";
    return xml + "</Events></ProjectRoot>";
}

// ---------------------------------------------------------------------------
// Running cmod and measuring the sound

fs::path freshFolder(const std::string& label)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path folder = fs::temp_directory_path()
        / ("dissco-cmod-modifier-test-" + label + "-" + std::to_string(stamp));
    fs::remove_all(folder);
    fs::create_directories(folder);
    return folder;
}

struct CmodRun {
    int exitCode = -1;
    std::string output;      // everything cmod printed
    fs::path soundFile;      // empty if cmod wrote none
};

// Writes the project into a fresh folder and runs cmod on it there, the way
// LASSIE does.
CmodRun runCmod(const std::string& project, const std::string& label)
{
    std::string safeLabel;
    for (char c : currentTest + "-" + label)
        safeLabel += std::isalnum(static_cast<unsigned char>(c)) ? c : '-';
    const fs::path folder = freshFolder(safeLabel);
    const fs::path projectFile = folder / "modifiers.dissco";
    std::ofstream(projectFile, std::ios::binary) << project;
    const fs::path log = folder / "cmod-output.log";

    const fs::path previous = fs::current_path();
    fs::current_path(folder);
    // cmod asks how many times to run and waits for the keyboard; an empty
    // input makes it run once.
#ifdef _WIN32
    std::wstring command = L"\"\"" + cmodProgram.wstring() + L"\" \"" + projectFile.wstring()
        + L"\" > \"" + log.wstring() + L"\" 2>&1 < NUL\"";
    const int status = _wsystem(command.c_str());
#else
    const std::string command = "\"" + cmodProgram.string() + "\" \"" + projectFile.string()
        + "\" > \"" + log.string() + "\" 2>&1 < /dev/null";
    const int raw = std::system(command.c_str());
    const int status = WIFEXITED(raw) ? WEXITSTATUS(raw) : -1;
#endif
    fs::current_path(previous);

    CmodRun run;
    run.exitCode = status;
    run.output = readFile(log);
    if (fs::exists(folder / "SoundFiles"))
        for (const auto& entry : fs::directory_iterator(folder / "SoundFiles"))
            run.soundFile = entry.path();
    return run;
}

std::string lastLines(const std::string& output)
{
    return output.size() > 1500 ? "..." + output.substr(output.size() - 1500) : output;
}

// The first second of the sound file's first channel.
std::vector<double> firstSecond(const CmodRun& run, const std::string& what)
{
    require(run.exitCode == 0, what + ": cmod exited with code " + std::to_string(run.exitCode)
                                   + ". Its output ended with:\n" + lastLines(run.output));
    require(!run.soundFile.empty(), what + ": cmod wrote no sound file");
    SF_INFO info{};
#ifdef _WIN32
    SNDFILE* sound = sf_wchar_open(run.soundFile.c_str(), SFM_READ, &info);
#else
    SNDFILE* sound = sf_open(run.soundFile.c_str(), SFM_READ, &info);
#endif
    require(sound != nullptr, what + ": could not open the sound file: "
                                  + std::string(sf_strerror(nullptr)));
    std::vector<double> frames(static_cast<size_t>(sampleRate) * std::max(1, info.channels));
    const sf_count_t read = sf_readf_double(sound, frames.data(), sampleRate);
    sf_close(sound);
    require(read == sampleRate, what + ": the sound file has " + std::to_string(read)
                                    + " frames, less than the 1-second sound");
    std::vector<double> channel(sampleRate);
    for (int i = 0; i < sampleRate; ++i)
        channel[i] = frames[static_cast<size_t>(i) * info.channels];
    return channel;
}

// How loud the sound is at one frequency: the size of the sine at
// `frequency` Hz over the second. Every frequency used is a whole number of
// Hz, so over exactly one second the tones don't leak into each other.
double loudnessAt(const std::vector<double>& wave, double frequency)
{
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < wave.size(); ++i) {
        const double angle = 2.0 * pi * frequency * static_cast<double>(i) / sampleRate;
        re += wave[i] * std::cos(angle);
        im += wave[i] * std::sin(angle);
    }
    return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(wave.size());
}

// The project without any modifier, composed once and shared by every test.
const std::vector<double>& unmodifiedSound()
{
    static const std::vector<double> wave = firstSecond(
        runCmod(projectXml(std::nullopt), "unmodified"), "the project without a modifier");
    return wave;
}

// Expects each frequency to be `fraction` as loud as `reference` Hz is in the
// unmodified sound (within +/- 0.02 of that).
void expectLoudness(const std::vector<double>& wave,
                    const std::map<double, std::pair<double, double>>& expected)
{
    for (const auto& [frequency, referenceAndFraction] : expected) {
        const auto [reference, fraction] = referenceAndFraction;
        const double original = loudnessAt(unmodifiedSound(), reference);
        require(original > 1e-4, "the unmodified sound has no " + std::to_string(int(reference))
                                     + " Hz partial to compare with");
        const double actual = loudnessAt(wave, frequency) / original;
        expect(std::abs(actual - fraction) <= 0.02,
               std::to_string(int(frequency)) + " Hz should be " + std::to_string(fraction)
                   + " as loud as the unmodified " + std::to_string(int(reference))
                   + " Hz partial, but is " + std::to_string(actual));
    }
}

// ---------------------------------------------------------------------------
// RING_MOD

// Applied by SOUND at depth 1 and 100 Hz, every partial is ring modulated:
// 440 and 880 Hz are gone, and 340/540 and 780/980 Hz appear, each half as
// loud as the partial they came from.
void testRingModBySoundModulatesEveryPartial()
{
    ModifierSpec ringMod;
    ringMod.amplitude = constant("1");
    ringMod.rate = constant("100");
    const std::vector<double> wave =
        firstSecond(runCmod(projectXml(ringMod), "ring-mod"), "RING_MOD by SOUND");
    expectLoudness(wave, {
        {440, {440, 0.0}}, {340, {440, 0.5}}, {540, {440, 0.5}},
        {880, {880, 0.0}}, {780, {880, 0.5}}, {980, {880, 0.5}},
    });
}

// Applied by SOUND at depth 0.5, each partial keeps half its tone and gains
// sidebands a quarter as loud.
void testRingModBySoundAtHalfDepth()
{
    ModifierSpec ringMod;
    ringMod.amplitude = constant("0.5");
    ringMod.rate = constant("100");
    const std::vector<double> wave =
        firstSecond(runCmod(projectXml(ringMod), "ring-mod"), "RING_MOD by SOUND, depth 0.5");
    expectLoudness(wave, {
        {440, {440, 0.5}}, {340, {440, 0.25}}, {540, {440, 0.25}},
        {880, {880, 0.5}}, {780, {880, 0.25}}, {980, {880, 0.25}},
    });
}

// Applied by PARTIAL with a row for partial 1 only (Width left N/A, as LASSIE
// saves it): partial 1 (440 Hz) is ring modulated, partial 2 (880 Hz) is
// untouched.
void testRingModByPartialModulatesOnlyItsPartial()
{
    ModifierSpec ringMod;
    ringMod.applyHow = 1;
    ringMod.partialRows = {{constant("1"), constant("1"), "N/A", constant("100")}};
    const std::vector<double> wave =
        firstSecond(runCmod(projectXml(ringMod), "ring-mod"), "RING_MOD by PARTIAL");
    expectLoudness(wave, {
        {440, {440, 0.0}}, {340, {440, 0.5}}, {540, {440, 0.5}},
        {880, {880, 1.0}}, {780, {880, 0.0}}, {980, {880, 0.0}},
    });
}

// A RING_MOD without a Rate can't be composed; cmod must stop and say which
// modifier is missing what, instead of writing a sound.
void testRingModWithoutRateIsReported()
{
    ModifierSpec ringMod;
    ringMod.amplitude = constant("1");
    const CmodRun run = runCmod(projectXml(ringMod), "no-rate");
    expect(run.exitCode != 0, "cmod finished normally (exit code 0) on a RING_MOD with no Rate");
    expect(run.output.find("RING_MOD") != std::string::npos
               && run.output.find("Rate") != std::string::npos,
           "cmod's message should name RING_MOD and the missing Rate. Its output ended with:\n"
               + lastLines(run.output));
}

// RING_MOD is the last modifier type, so Type 9 is rejected, and the message
// lists the types up to 8 (RING_MOD).
void testTypeAfterRingModIsRejected()
{
    ModifierSpec unknown;
    unknown.type = "9";
    unknown.amplitude = constant("1");
    unknown.rate = constant("100");
    const CmodRun run = runCmod(projectXml(unknown), "type-9");
    expect(run.exitCode != 0, "cmod finished normally (exit code 0) on modifier Type 9");
    expect(run.output.find("8 (RING_MOD)") != std::string::npos,
           "cmod's message should list the types through 8 (RING_MOD). Its output ended with:\n"
               + lastLines(run.output));
}

// ---------------------------------------------------------------------------
// DETUNE (Prof. Tipei, 2026-12-01: DETUNE only applies to whole sounds; each
// partial still gets its own random detune amount)

// How far apart two sounds are: the RMS of their difference, as a fraction
// of the RMS of `reference`.
double differenceFrom(const std::vector<double>& wave, const std::vector<double>& reference)
{
    double difference = 0.0, size = 0.0;
    for (size_t i = 0; i < wave.size() && i < reference.size(); ++i) {
        difference += (wave[i] - reference[i]) * (wave[i] - reference[i]);
        size += reference[i] * reference[i];
    }
    return size > 0.0 ? std::sqrt(difference / size) : 1.0;
}

// Expects `wave` to be the unmodified sound, sample for sample.
void expectUnmodified(const std::vector<double>& wave, const std::string& what)
{
    double largest = 0.0;
    for (size_t i = 0; i < wave.size(); ++i)
        largest = std::max(largest, std::abs(wave[i] - unmodifiedSound()[i]));
    expect(largest < 1e-6, what + " should sound the same as the project without a modifier, "
                                  "but a sample differs by " + std::to_string(largest));
}

// While it renders a sound, cmod prints "using DETUNE" if the sound is detuned.
bool saysItUsesDetune(const CmodRun& run)
{
    return run.output.find("using DETUNE") != std::string::npos;
}

// Applied by SOUND (spread 0.5, detuning, linear), DETUNE moves the
// partials' frequencies, so the sound is no longer the unmodified one.
void testDetuneBySoundDetunesTheSound()
{
    ModifierSpec detune;
    detune.type = "3";
    detune.detuneSpread = "0.5";
    detune.detuneDirection = "-1";
    detune.detuneVelocity = "0.5";
    const CmodRun run = runCmod(projectXml(detune), "detune");
    const std::vector<double> wave = firstSecond(run, "DETUNE by SOUND");
    const double difference = differenceFrom(wave, unmodifiedSound());
    expect(difference > 0.1, "DETUNE by SOUND should change the sound, but it differs from the "
                             "unmodified sound by only " + std::to_string(difference));
    expect(run.output.find("DETUNE only applies to whole sounds") == std::string::npos,
           "cmod should not warn about DETUNE by SOUND. Its output ended with:\n"
               + lastLines(run.output));
    expect(saysItUsesDetune(run), "cmod should say that the sound uses DETUNE. Its output ended "
                                  "with:\n" + lastLines(run.output));
}

// A sound without a DETUNE modifier is not reported as using DETUNE.
void testNoDetuneIsNotReportedAsUsed()
{
    const CmodRun run = runCmod(projectXml(std::nullopt), "no-detune");
    firstSecond(run, "the project without a modifier");
    expect(!saysItUsesDetune(run), "cmod says \"using DETUNE\" for a project without DETUNE");
}

// A DETUNE that is in the project but turned off (its chance to be used is 0)
// leaves the sound alone and is not reported as used.
void testDetuneThatIsOffIsNotUsedOrReported()
{
    ModifierSpec detune;
    detune.type = "3";
    detune.detuneSpread = "0.5";
    detune.detuneDirection = "-1";
    detune.detuneVelocity = "0.5";
    detune.defaultOn = "0";
    const CmodRun run = runCmod(projectXml(detune), "detune-off");
    expectUnmodified(firstSecond(run, "DETUNE turned off"), "DETUNE turned off");
    expect(!saysItUsesDetune(run), "cmod says \"using DETUNE\" for a DETUNE that is turned off");
}

// DETUNE set to PARTIAL (as LASSIE v2.2.2 saved it: spread, direction and
// velocity in partial 1's row) is skipped: cmod still composes, says why,
// and the sound is the unmodified one.
void testDetuneByPartialIsSkippedWithAWarning()
{
    ModifierSpec detune;
    detune.type = "3";
    detune.applyHow = 1;
    detune.partialRows = {{constant("1"), "0.5", "-1", "0.5"}};
    const CmodRun run = runCmod(projectXml(detune), "detune-partial");
    expectUnmodified(firstSecond(run, "DETUNE by PARTIAL"), "DETUNE by PARTIAL");
    expect(run.output.find("DETUNE only applies to whole sounds") != std::string::npos,
           "cmod should warn that DETUNE only applies to whole sounds. Its output ended with:\n"
               + lastLines(run.output));
    expect(!saysItUsesDetune(run), "cmod says \"using DETUNE\" for a DETUNE that it skipped");
}

// A DETUNE by PARTIAL from before v2.2.2 (a Detuning envelope in partial 1's
// row) composes again and sounds as it did then: unmodified.
void testOldDetuneByPartialProjectStillComposes()
{
    ModifierSpec detune;
    detune.type = "3";
    detune.applyHow = 1;
    detune.partialRows = {{constant("1"), constant("1.5"), "N/A", "N/A"}};
    const CmodRun run = runCmod(projectXml(detune), "old-detune-partial");
    expectUnmodified(firstSecond(run, "an old DETUNE by PARTIAL"), "an old DETUNE by PARTIAL");
}

// ---------------------------------------------------------------------------
// Transients follow ApplyHow and the Seed

// How loud the wave is at `frequency` Hz over time: one value every 10 ms,
// each measured through a 20 ms Hann window (far shorter than a 50 ms
// transient).
std::vector<double> loudnessOverTime(const std::vector<double>& wave, double frequency)
{
    constexpr size_t width = 882;
    constexpr size_t hop = 441;
    std::vector<double> values;
    for (size_t start = 0; start + width <= wave.size(); start += hop) {
        double re = 0.0, im = 0.0, windowSum = 0.0;
        for (size_t n = 0; n < width; ++n) {
            const double window = 0.5 - 0.5 * std::cos(2.0 * pi * n / (width - 1));
            const double angle = 2.0 * pi * frequency * static_cast<double>(n) / sampleRate;
            re += window * wave[start + n] * std::cos(angle);
            im += window * wave[start + n] * std::sin(angle);
            windowSum += window;
        }
        values.push_back(2.0 * std::sqrt(re * re + im * im) / windowSum);
    }
    return values;
}

// How much two series rise and fall together: 1 = exactly together,
// 0 = unrelated.
double correlation(const std::vector<double>& a, const std::vector<double>& b)
{
    const size_t n = std::min(a.size(), b.size());
    double meanA = 0.0, meanB = 0.0;
    for (size_t i = 0; i < n; ++i) {
        meanA += a[i];
        meanB += b[i];
    }
    meanA /= n;
    meanB /= n;
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (size_t i = 0; i < n; ++i) {
        ab += (a[i] - meanA) * (b[i] - meanB);
        aa += (a[i] - meanA) * (a[i] - meanA);
        bb += (b[i] - meanB) * (b[i] - meanB);
    }
    return (aa > 0.0 && bb > 0.0) ? ab / std::sqrt(aa * bb) : 0.0;
}

// Frequent, deep amplitude transients (AMPTRANS): depth 0.9, a 50% chance at
// every check, 50 ms (2205 samples) wide. By SOUND, or by PARTIAL with the
// same settings on both partials.
ModifierSpec amplitudeTransients(int applyHow)
{
    ModifierSpec transients;
    transients.type = "4";
    transients.applyHow = applyHow;
    if (applyHow == 0) {
        transients.amplitude = constant("0.9");
        transients.rate = constant("0.5");
        transients.width = constant("2205");
    } else {
        const std::vector<std::string> row = {constant("1"), constant("0.9"),
                                              constant("2205"), constant("0.5")};
        transients.partialRows = {row, row};
    }
    return transients;
}

// How closely the sound's two partials (440 and 880 Hz) swell and dip
// together.
double partialsTogether(const std::vector<double>& wave)
{
    return correlation(loudnessOverTime(wave, fundamental),
                       loudnessOverTime(wave, 2 * fundamental));
}

// AMPTRANS applied by SOUND: both partials share the sound's transients, so
// the whole sound swells and dips together (Prof. Tipei, 2026-12-01).
void testTransientsBySoundAreSharedByItsPartials()
{
    const std::vector<double> wave = firstSecond(
        runCmod(projectXml(amplitudeTransients(0)), "amptrans"), "AMPTRANS by SOUND");
    const double together = partialsTogether(wave);
    expect(together > 0.9, "the 440 and 880 Hz partials should swell and dip together "
                           "(correlation above 0.9), got " + std::to_string(together));
}

// AMPTRANS applied by PARTIAL: each partial gets transients of its own.
void testTransientsByPartialAreEachPartialsOwn()
{
    const std::vector<double> wave = firstSecond(
        runCmod(projectXml(amplitudeTransients(1)), "amptrans"), "AMPTRANS by PARTIAL");
    const double together = partialsTogether(wave);
    expect(together < 0.5, "the 440 and 880 Hz partials should swell and dip on their own "
                           "(correlation below 0.5), got " + std::to_string(together));
}

// The transients follow the project's Seed: composing the same project twice
// gives the same sound. Through v2.2.2 they followed the clock.
void testTransientsFollowTheSeed()
{
    const std::string project = projectXml(amplitudeTransients(0));
    const std::vector<double> first = firstSecond(runCmod(project, "first"), "first run");
    const std::vector<double> second = firstSecond(runCmod(project, "second"), "second run");
    size_t differing = 0;
    for (size_t i = 0; i < first.size(); ++i)
        differing += first[i] != second[i] ? 1 : 0;
    expect(differing == 0, "composing the same project twice should give the same sound, but "
                               + std::to_string(differing) + " of "
                               + std::to_string(first.size()) + " samples differ");
}

// Runs one test and reports it by name; a failed requirement or an exception
// fails only that test, so the others still run.
void runTest(const char* name, void (*test)(), std::vector<std::string>& failedTests)
{
    currentTest = name;
    currentTestFailures = 0;
    std::cerr << "RUN  " << name << '\n';
    try {
        test();
    } catch (const RequirementFailed& e) {
        std::cerr << "FAILED [" << name << "]: " << e.what() << '\n';
        ++currentTestFailures;
    } catch (const std::exception& e) {
        std::cerr << "FAILED [" << name << "]: unexpected exception: " << e.what() << '\n';
        ++currentTestFailures;
    }
    if (currentTestFailures > 0)
        failedTests.push_back(name);
    else
        std::cerr << "OK   " << name << '\n';
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "usage: CmodModifierTests <path to cmod>\n";
        return 2;
    }
    cmodProgram = fs::absolute(argv[1]);

    std::vector<std::string> failedTests;
    runTest("testRingModBySoundModulatesEveryPartial", testRingModBySoundModulatesEveryPartial, failedTests);
    runTest("testRingModBySoundAtHalfDepth", testRingModBySoundAtHalfDepth, failedTests);
    runTest("testRingModByPartialModulatesOnlyItsPartial", testRingModByPartialModulatesOnlyItsPartial, failedTests);
    runTest("testRingModWithoutRateIsReported", testRingModWithoutRateIsReported, failedTests);
    runTest("testTypeAfterRingModIsRejected", testTypeAfterRingModIsRejected, failedTests);
    runTest("testDetuneBySoundDetunesTheSound", testDetuneBySoundDetunesTheSound, failedTests);
    runTest("testNoDetuneIsNotReportedAsUsed", testNoDetuneIsNotReportedAsUsed, failedTests);
    runTest("testDetuneThatIsOffIsNotUsedOrReported", testDetuneThatIsOffIsNotUsedOrReported, failedTests);
    runTest("testDetuneByPartialIsSkippedWithAWarning", testDetuneByPartialIsSkippedWithAWarning, failedTests);
    runTest("testOldDetuneByPartialProjectStillComposes", testOldDetuneByPartialProjectStillComposes, failedTests);
    runTest("testTransientsBySoundAreSharedByItsPartials", testTransientsBySoundAreSharedByItsPartials, failedTests);
    runTest("testTransientsByPartialAreEachPartialsOwn", testTransientsByPartialAreEachPartialsOwn, failedTests);
    runTest("testTransientsFollowTheSeed", testTransientsFollowTheSeed, failedTests);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " CMOD modifier test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }
    std::cerr << "\nAll CMOD modifier tests passed\n";
    return 0;
}
