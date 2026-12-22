// Tests for where cmod places sounds (SPA: Stereo, Multi-Pan, Polar), for its
// reverberation (REV_Medium, REV_Advanced), applied to whole sounds and to
// single partials, and for its filters (MakeFilter). -- Tony Chai, 2026
//
// Usage (ctest passes this): CmodSpaceTests <cmod>
//
// Each test writes a small project (one Bottom making one 1-second sound with
// harmonic partials at 440, 880, ... Hz), runs the real cmod program on it
// with synthesis on, and measures every channel of the sound file. Loudness is
// always compared with the same sound in mono without space or reverb, called
// the "dry" sound below, so 0.8 means "80% as loud as the dry sound".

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

// ---------------------------------------------------------------------------
// Writing test projects

constexpr double pi = 3.14159265358979323846;  // MSVC has no M_PI by default
constexpr int sampleRate = 44100;

// Envelopes the way LASSIE's Insert Function writes them. Library Envelope 1
// is 1.0 throughout; Envelope 2 rises from 0 to 1 over the sound.
std::string constant(const std::string& value)
{
    return "<Fun><Name>EnvLib</Name><Env>1</Env><Scale>" + value + "</Scale></Fun>";
}

std::string risingTo(const std::string& value)
{
    return "<Fun><Name>EnvLib</Name><Env>2</Env><Scale>" + value + "</Scale></Fun>";
}

using Rows = std::vector<std::vector<std::string>>;

// The Spatialization function. `groups` are the dialog's groups (one per
// channel for MULTI_PAN; Theta then Radius for POLAR; one for STEREO), each
// with one envelope per partial, or a single one for SOUND.
std::string space(const std::string& method, const std::string& apply, const Rows& groups)
{
    std::string xml = "<Fun><Name>SPA</Name><Method>" + method + "</Method><Apply>" + apply
        + "</Apply><Channels>";
    for (const auto& group : groups) {
        xml += "<Partials>";
        for (const std::string& envelope : group)
            xml += "<P>" + envelope + "</P>";
        xml += "</Partials>";
    }
    return xml + "</Channels></Fun>";
}

// A reverb function: each parameter is saved as its own list with one entry
// per row (one row for SOUND, one per partial for PARTIAL).
std::string reverb(const std::string& name, const std::string& apply,
                   const std::vector<std::string>& parameters, const Rows& rows)
{
    std::string xml = "<Fun><Name>" + name + "</Name><Apply>" + apply + "</Apply>";
    for (size_t p = 0; p < parameters.size(); ++p) {
        xml += "<" + parameters[p] + "s>";
        for (const auto& row : rows)
            xml += "<" + parameters[p] + ">" + row.at(p) + "</" + parameters[p] + ">";
        xml += "</" + parameters[p] + "s>";
    }
    return xml + "</Fun>";
}

// Rows of {percent envelope, Hi/Low Spread, Gain All Pass, Delay}.
std::string mediumReverb(const std::string& apply, const Rows& rows)
{
    return reverb("REV_Medium", apply, {"Percent", "Spread", "AllPass", "Delay"}, rows);
}

// Rows of {percent envelope, Comb Gain List, LP Gain List, Gain All Pass, Delay}.
std::string advancedReverb(const std::string& apply, const Rows& rows)
{
    return reverb("REV_Advanced", apply,
                  {"Percent", "CombGainList", "LPGainList", "AllPass", "Delay"}, rows);
}

// The Filter field's MakeFilter function: Frequency in Hz, Band Width in octaves.
std::string filter(const std::string& type, const std::string& frequency,
                   const std::string& bandWidth, const std::string& gain = "")
{
    return "<Fun><Name>MakeFilter</Name><Type>" + type + "</Type><Frequency>" + frequency
        + "</Frequency><BandWidth>" + bandWidth + "</BandWidth><dBGain>" + gain + "</dBGain></Fun>";
}

struct ProjectSpec {
    int channels = 1;
    int partials = 1;
    std::string spatialization;
    std::string reverberation;
    std::string filter = "";
};

// A 1-second piece: the Top "0" places the Bottom "s1" over the whole second,
// and "s1" makes one 440 Hz sound from the spectrum "sp1".
std::string projectXml(const ProjectSpec& spec)
{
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
        "<Title>space</Title><FileFlag>THMLBsnv</FileFlag><TopEvent>0</TopEvent>"
        "<PieceStartTime>0</PieceStartTime><Duration>1</Duration><Synthesis>True</Synthesis>"
        "<Score>False</Score><GrandStaff>False</GrandStaff><NumberOfStaff>1</NumberOfStaff>"
        "<NumberOfChannels>" + std::to_string(spec.channels) + "</NumberOfChannels>"
        "<SampleRate>44100</SampleRate>"
        "<SampleSize>24</SampleSize><NumberOfThreads>1</NumberOfThreads>"
        "<OutputParticel>False</OutputParticel><Seed>space</Seed>"
        "</ProjectConfiguration><NoteModifiers><DefaultModifiers/><CustomModifiers/></NoteModifiers>"
        "<EnvelopeLibrary>\n2\nEnvelope 1\n2\n"
        "0.000     1.000     LINEAR              FLEXIBLE    1.000\n"
        "1.000     1.000\nEnvelope 2\n2\n"
        "0.000     0.000     LINEAR              FLEXIBLE    1.000\n"
        "1.000     1.000\n</EnvelopeLibrary><MarkovModelLibrary>\n0\n</MarkovModelLibrary><Events>";
    // Top: one Bottom child over the whole piece (start/duration in seconds).
    xml += event("0", "0", "2", "2", "s1", "4") + "<Modifiers/></Event>";
    // Bottom: one sound over the whole Bottom (start/duration as fractions).
    xml += event("4", "s1", "0", "0", "sp1", "5")
        + "<ExtraInfo><FrequencyInfo><FrequencyFlag>2</FrequencyFlag>"
          "<FrequencyContinuumFlag>0</FrequencyContinuumFlag><FrequencyEntry1>440"
          "</FrequencyEntry1><FrequencyEntry2/></FrequencyInfo><Loudness>45</Loudness>"
          "<Phase>0</Phase><Spatialization>" + spec.spatialization + "</Spatialization><Reverb>"
        + spec.reverberation + "</Reverb><Filter>" + spec.filter + "</Filter>"
          "<ModifierUsage samplingScope=\"per-sound\" version=\"1\"/><Modifiers/>"
          "</ExtraInfo></Event>";
    // Spectrum: equally strong harmonic partials.
    xml += "<Event orderInPalette=\"0\"><EventType>5</EventType><Name>sp1</Name>"
           "<NumberOfPartials>" + std::to_string(spec.partials) + "</NumberOfPartials>"
           "<Deviation>0</Deviation><GenerateSpectrum/><Spectrum>";
    for (int i = 0; i < spec.partials; ++i)
        xml += "<Partial>" + constant("1") + "</Partial>";
    return xml + "</Spectrum></Event></Events></ProjectRoot>";
}

// ---------------------------------------------------------------------------
// Running cmod and measuring the sound

fs::path freshFolder(const std::string& label)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path folder = fs::temp_directory_path()
        / ("dissco-cmod-space-test-" + label + "-" + std::to_string(stamp));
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
    const fs::path projectFile = folder / "space.dissco";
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

using Wave = std::vector<double>;

// Every channel of the sound file, from the start to the end of the tail.
std::vector<Wave> soundOf(const CmodRun& run, const std::string& what)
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
    std::vector<double> frames(static_cast<size_t>(info.frames) * info.channels);
    const sf_count_t read = sf_readf_double(sound, frames.data(), info.frames);
    sf_close(sound);
    require(read == info.frames && read >= sampleRate,
            what + ": the sound file has " + std::to_string(read)
                + " frames, less than the 1-second sound");
    std::vector<Wave> channels(info.channels, Wave(static_cast<size_t>(info.frames)));
    for (size_t i = 0; i < channels[0].size(); ++i)
        for (int c = 0; c < info.channels; ++c)
            channels[c][i] = frames[i * info.channels + c];
    return channels;
}

// Composes the project and returns its sound, which must have the project's
// number of channels.
std::vector<Wave> compose(const ProjectSpec& spec, const std::string& what)
{
    const std::vector<Wave> channels = soundOf(runCmod(projectXml(spec), what), what);
    require(static_cast<int>(channels.size()) == spec.channels,
            what + ": the sound file has " + std::to_string(channels.size())
                + " channels instead of the project's " + std::to_string(spec.channels));
    return channels;
}

// The same sound in mono with no space or reverb, composed once per number
// of partials and shared by every test.
const Wave& drySound(int partials)
{
    static std::map<int, Wave> sounds;
    if (!sounds.count(partials)) {
        ProjectSpec dry;
        dry.partials = partials;
        sounds[partials] = compose(dry, "the dry sound").at(0);
    }
    return sounds[partials];
}

double level(const Wave& wave, double fromSecond, double toSecond)
{
    const size_t from = static_cast<size_t>(fromSecond * sampleRate);
    const size_t to = std::min(wave.size(), static_cast<size_t>(toSecond * sampleRate));
    double sum = 0.0;
    for (size_t i = from; i < to; ++i)
        sum += wave[i] * wave[i];
    return to > from ? std::sqrt(sum / static_cast<double>(to - from)) : 0.0;
}

// How loud the first second is at one frequency (the size of the sine there).
// Every frequency used is a whole number of Hz, so over exactly one second the
// partials don't leak into each other.
double loudnessAt(const Wave& wave, double frequency)
{
    double re = 0.0, im = 0.0;
    for (int i = 0; i < sampleRate; ++i) {
        const double angle = 2.0 * pi * frequency * i / sampleRate;
        re += wave[i] * std::cos(angle);
        im += wave[i] * std::sin(angle);
    }
    return 2.0 * std::sqrt(re * re + im * im) / sampleRate;
}

void expectNear(double actual, double wanted, double tolerance, const std::string& what)
{
    expect(std::abs(actual - wanted) <= tolerance,
           what + " should be " + std::to_string(wanted) + " but is " + std::to_string(actual));
}

// Expects channel c to be gains[c] times as loud as the dry sound, over the
// given part of the sound.
void expectChannelLevels(const std::vector<Wave>& channels, const std::vector<double>& gains,
                         int partials, const std::string& what, double from = 0.0, double to = 1.0)
{
    const double dry = level(drySound(partials), from, to);
    require(dry > 1e-4, "the dry sound is silent, so there is nothing to compare with");
    for (size_t c = 0; c < gains.size(); ++c)
        expectNear(level(channels.at(c), from, to) / dry, gains[c], 0.01,
                   what + ": the loudness of channel " + std::to_string(c + 1));
}

// Expects partial p (440 Hz * (p + 1)) to be gains[c][p] times as loud in
// channel c as it is in the dry sound.
void expectPartialLevels(const std::vector<Wave>& channels, const std::vector<Wave>& gains,
                         const std::string& what)
{
    const int partials = static_cast<int>(gains.at(0).size());
    for (size_t c = 0; c < gains.size(); ++c)
        for (int p = 0; p < partials; ++p) {
            const double frequency = 440.0 * (p + 1);
            const double dry = loudnessAt(drySound(partials), frequency);
            require(dry > 1e-4, "the dry sound has no partial " + std::to_string(p + 1));
            expectNear(loudnessAt(channels.at(c), frequency) / dry, gains[c][p], 0.01,
                       what + ": partial " + std::to_string(p + 1) + " in channel "
                           + std::to_string(c + 1));
        }
}

// The largest difference between two sounds, as a share of the first one's
// loudest sample, over samples both have.
double largestDifference(const Wave& a, const Wave& b)
{
    double peak = 0.0, difference = 0.0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        peak = std::max(peak, std::abs(a[i]));
        difference = std::max(difference, std::abs(a[i] - b[i]));
    }
    return peak > 0.0 ? difference / peak : difference;
}

void expectMentions(const CmodRun& run, const std::vector<std::string>& words,
                    const std::string& what)
{
    for (const std::string& word : words)
        expect(run.output.find(word) != std::string::npos,
               what + ": cmod's message should mention \"" + word + "\". Its output ended with:\n"
                   + lastLines(run.output));
}

// cmod must refuse the project with a "project error" that contains `words`,
// not crash and not write a sound as if nothing were wrong.
void expectProjectError(const ProjectSpec& spec, const std::vector<std::string>& words,
                        const std::string& what)
{
    const CmodRun run = runCmod(projectXml(spec), what);
    expect(run.exitCode != 0, what + ": cmod finished as if nothing were wrong");
    expect(run.output.find("CMOD project error") != std::string::npos,
           what + ": cmod should stop with a \"CMOD project error\", but ended with code "
               + std::to_string(run.exitCode) + " and:\n" + lastLines(run.output));
    expectMentions(run, words, what);
}

// Composes a project that cmod should accept with a warning containing `words`.
std::vector<Wave> composeWithWarning(const ProjectSpec& spec, const std::vector<std::string>& words,
                                     const std::string& what)
{
    const CmodRun run = runCmod(projectXml(spec), what);
    const std::vector<Wave> channels = soundOf(run, what);
    expect(run.output.find("CMOD warning") != std::string::npos, what + ": cmod gave no warning");
    expectMentions(run, words, what);
    return channels;
}

// ---------------------------------------------------------------------------
// Multi-Pan

// Each channel plays the sound at the level of its own envelope.
void testMultiPanGivesEachChannelItsLevel()
{
    ProjectSpec spec;
    spec.channels = 3;
    spec.spatialization =
        space("MULTI_PAN", "SOUND", {{constant("0.8")}, {constant("0.2")}, {constant("0.5")}});
    expectChannelLevels(compose(spec, "3 channels"), {0.8, 0.2, 0.5}, 1, "3 channels");
}

// A channel envelope that rises from 0 to 1 fades that channel in while the
// other stays put.
void testMultiPanFollowsMovingEnvelopes()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.spatialization = space("MULTI_PAN", "SOUND", {{risingTo("1")}, {constant("0.5")}});
    const std::vector<Wave> channels = compose(spec, "fade in");
    expectChannelLevels(channels, {0.25, 0.5}, 1, "around 0.25 s", 0.24, 0.26);
    expectChannelLevels(channels, {0.75, 0.5}, 1, "around 0.75 s", 0.74, 0.76);
}

// By PARTIAL, each partial has its own channel levels: here partial 1 plays
// only in channel 1 and partial 2 mostly in channel 2.
void testMultiPanByPartialPlacesEachPartial()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.partials = 2;
    spec.spatialization = space("MULTI_PAN", "PARTIAL",
                                {{constant("1"), constant("0.3")}, {constant("0"), constant("0.7")}});
    expectPartialLevels(compose(spec, "by partial"), {{1.0, 0.3}, {0.0, 0.7}}, "by partial");
}

// A partial with an empty channel envelope is left out of the panning with a
// warning (it plays equally in every channel); the other partial keeps its place.
void testMultiPanSkipsAPartialWithAnEmptyEnvelope()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.partials = 2;
    spec.spatialization = space("MULTI_PAN", "PARTIAL",
                                {{constant("1"), constant("1")}, {constant("0"), ""}});
    expectPartialLevels(composeWithWarning(spec, {"MULTI_PAN", "partial #2"}, "empty envelope"),
                        {{1.0, 0.5}, {0.0, 0.5}}, "empty envelope");
}

// Partials beyond the rows that were filled in are also left alone, with a
// warning that says where the rows ran out.
void testMultiPanWithFewerRowsThanPartials()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.partials = 3;
    spec.spatialization =
        space("MULTI_PAN", "PARTIAL", {{constant("1")}, {constant("0")}});
    expectPartialLevels(composeWithWarning(spec, {"MULTI_PAN", "partial #2"}, "one row"),
                        {{1.0, 0.5, 0.5}, {0.0, 0.5, 0.5}}, "one row");
}

// For a whole sound, an empty channel envelope skips the panning with a
// warning, and no channels at all is a project error.
void testMultiPanWithoutEnvelopesForTheSound()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.spatialization = space("MULTI_PAN", "SOUND", {{constant("1")}, {""}});
    expectChannelLevels(composeWithWarning(spec, {"MULTI_PAN"}, "empty envelope"), {0.5, 0.5}, 1,
                        "empty envelope");
    spec.spatialization = space("MULTI_PAN", "SOUND", {});
    expectProjectError(spec, {"MULTI_PAN"}, "no channels");
}

// A Multi-Pan with more channels than the project can't be played as written.
// cmod must say so instead of crashing.
void testMultiPanWithMoreChannelsThanTheProject()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.spatialization =
        space("MULTI_PAN", "SOUND", {{constant("1")}, {constant("1")}, {constant("1")}});
    expectProjectError(spec, {"MULTI_PAN", "3", "2"}, "by SOUND");
    spec.spatialization =
        space("MULTI_PAN", "PARTIAL", {{constant("1")}, {constant("1")}, {constant("1")}});
    expectProjectError(spec, {"MULTI_PAN", "3", "2"}, "by PARTIAL");
}

// With fewer channels than the project, the rest of the speakers are silent.
// The channels that are there must still be right, and cmod must warn.
void testMultiPanWithFewerChannelsThanTheProject()
{
    ProjectSpec spec;
    spec.channels = 4;
    spec.spatialization = space("MULTI_PAN", "SOUND", {{constant("0.8")}, {constant("0.2")}});
    expectChannelLevels(composeWithWarning(spec, {"MULTI_PAN", "2", "4"}, "2 of 4 channels"),
                        {0.8, 0.2, 0.0, 0.0}, 1, "2 of 4 channels");
}

// ---------------------------------------------------------------------------
// Polar

ProjectSpec polarSound(int channels, const std::string& theta, const std::string& radius)
{
    ProjectSpec spec;
    spec.channels = channels;
    spec.spatialization = space("POLAR", "SOUND", {{theta}, {radius}});
    return spec;
}

// Speakers stand evenly around a circle, channel 1 at Theta 0, and Theta 2 is
// a full turn. A sound at a speaker is loudest there, equally loud in the two
// speakers beside it, and quietest across the circle.
void testPolarPutsTheSoundAtItsSpeaker()
{
    const std::vector<std::string> thetas = {"0", "0.5", "1", "1.5"};
    for (int speaker = 0; speaker < 4; ++speaker) {
        const std::string what = "theta " + thetas[speaker];
        const std::vector<Wave> channels =
            compose(polarSound(4, constant(thetas[speaker]), constant("1")), what);
        const double dry = level(drySound(1), 0, 1);
        std::vector<double> gain;
        for (const Wave& channel : channels)
            gain.push_back(level(channel, 0, 1) / dry);
        const double at = gain[speaker], next = gain[(speaker + 1) % 4],
                     across = gain[(speaker + 2) % 4], before = gain[(speaker + 3) % 4];
        expect(at > 2 * next, what + ": channel " + std::to_string(speaker + 1)
                                  + " should be clearly the loudest");
        expectNear(next, before, 0.005, what + ": the speaker on one side, like the other side,");
        expect(next > across, what + ": the speaker across the circle should be the quietest");
        expectNear(at + next + across + before, 1.0, 0.01, what + ": all channels together");
    }
}

// Radius 0 is the middle of the circle, whatever Theta says.
void testPolarRadiusZeroIsTheMiddle()
{
    expectChannelLevels(compose(polarSound(4, constant("0.25"), constant("0")), "radius 0"),
                        {0.25, 0.25, 0.25, 0.25}, 1, "radius 0");
}

// A Theta that goes from 0 to 1 moves the sound from the first of two
// speakers, through the middle, to the second.
void testPolarFollowsMovingTheta()
{
    const std::vector<Wave> channels =
        compose(polarSound(2, risingTo("1"), constant("1")), "moving theta");
    expectChannelLevels(channels, {0.9, 0.1}, 1, "at the start", 0.0, 0.02);
    expectChannelLevels(channels, {0.5, 0.5}, 1, "halfway", 0.49, 0.51);
    // The sound's last 10 ms are left out: they fade.
    expectChannelLevels(channels, {0.1, 0.9}, 1, "near the end", 0.96, 0.98);
}

// By PARTIAL each partial has its own direction; one without a Radius is left
// unplaced with a warning.
void testPolarByPartial()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.partials = 3;
    spec.spatialization = space("POLAR", "PARTIAL",
                                {{constant("0"), constant("1"), constant("1")},
                                 {constant("1"), constant("1"), ""}});
    expectPartialLevels(composeWithWarning(spec, {"POLAR", "partial #3"}, "by partial"),
                        {{0.9, 0.1, 0.5}, {0.1, 0.9, 0.5}}, "by partial");
}

// A whole sound without a Radius is left unplaced with a warning.
void testPolarWithoutRadius()
{
    expectChannelLevels(
        composeWithWarning(polarSound(2, constant("0"), ""), {"POLAR"}, "no radius"), {0.5, 0.5}, 1,
        "no radius");
}

// ---------------------------------------------------------------------------
// Stereo by partial, and wrong settings

// Envelope value 0 is left (channel 1) and 1 is right (channel 2). A partial without an envelope
// stays in the middle, with a warning.
void testStereoByPartial()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.partials = 3;
    spec.spatialization = space("STEREO", "PARTIAL", {{constant("0"), constant("1"), ""}});
    const std::vector<Wave> channels =
        composeWithWarning(spec, {"STEREO", "partial #3"}, "by partial");
    auto loud = [&](int channel, int partial) {
        return loudnessAt(channels.at(channel), 440.0 * partial)
            / loudnessAt(drySound(3), 440.0 * partial);
    };
    expectNear(loud(0, 1), 1.0, 0.01, "partial 1 (envelope 0) on the left");
    expectNear(loud(1, 1), 0.0, 0.01, "partial 1 (envelope 0) on the right");
    expectNear(loud(0, 2), 0.0, 0.01, "partial 2 (envelope 1) on the left");
    expectNear(loud(1, 2), 1.0, 0.01, "partial 2 (envelope 1) on the right");
    expectNear(loud(0, 3), loud(1, 3), 0.005, "partial 3 (no envelope) on the left, as the right,");
}

// Settings cmod doesn't know are project errors that name the wrong value.
void testUnknownSpaceSettingsAreReported()
{
    ProjectSpec spec;
    spec.channels = 2;
    spec.spatialization = space("CUBE", "SOUND", {{constant("1")}});
    expectProjectError(spec, {"Spatialization", "CUBE"}, "unknown Method");
    spec.spatialization = space("POLAR", "HALF", {{constant("1")}, {constant("1")}});
    expectProjectError(spec, {"Spatialization", "HALF"}, "unknown Apply");
}

// ---------------------------------------------------------------------------
// Reverb

// What REV_Medium's Hi/Low Spread 0.5 stands for in REV_Advanced's lists.
const char* const mediumCombGains = "0.46, 0.48, 0.5, 0.52, 0.53, 0.55";
const char* const mediumLowPassGains = "0.295, 0.285, 0.275, 0.265, 0.26, 0.25";

ProjectSpec mediumSound(const std::string& percent, const std::string& spread = "0.5",
                        const std::string& delay = "0.05", const std::string& allPass = "0.7")
{
    ProjectSpec spec;
    spec.reverberation = mediumReverb("SOUND", {{percent, spread, allPass, delay}});
    return spec;
}

ProjectSpec advancedSound(const std::string& combGains, const std::string& lowPassGains,
                          const std::string& delay = "0.05", const std::string& allPass = "0.7")
{
    ProjectSpec spec;
    spec.reverberation = advancedReverb(
        "SOUND", {{constant("1"), combGains, lowPassGains, allPass, delay}});
    return spec;
}

ProjectSpec simpleSound(const std::string& roomSize)
{
    ProjectSpec spec;
    spec.reverberation = reverb("REV_Simple", "SOUND", {"Size"}, {{roomSize}});
    return spec;
}

// The reverberator from F. R. Moore's "Elements of Computer Music", which LASS
// follows, worked out here in the plainest way: six low-passed echoes side by
// side, averaged, then an all-pass filter.
Wave mooreReverb(const Wave& dry, const Wave& combGains, const Wave& lowPassGains,
                 double allPassGain, double delay)
{
    const double echoTimes[] = {0.050, 0.056, 0.061, 0.068, 0.072, 0.078};
    Wave echoes(dry.size(), 0.0);
    for (size_t f = 0; f < 6; ++f) {
        const size_t d = static_cast<size_t>(sampleRate * echoTimes[f]);
        Wave line(dry.size(), 0.0);
        double lowPassed = 0.0;
        for (size_t t = d; t < dry.size(); ++t) {
            // What went into the echo line d samples ago comes out now...
            line[t] += dry[t - d];
            echoes[t] += line[t] / 6;
            // ...and goes back in, low-passed and quieter.
            lowPassed = line[t] + lowPassGains[f] * lowPassed;
            if (t + d < line.size())
                line[t + d] += combGains[f] * lowPassed;
        }
    }
    const size_t d = static_cast<size_t>(delay * sampleRate);
    Wave wet(dry.size());
    for (size_t t = 0; t < dry.size(); ++t) {
        const double before = t >= d ? echoes[t - d] + allPassGain * wet[t - d] : 0.0;
        wet[t] = -allPassGain * echoes[t] + (1 - allPassGain * allPassGain) * before;
    }
    return wet;
}

// The reverberated sound is the published design's, sample by sample.
void testMediumReverbMatchesThePublishedDesign()
{
    const Wave wet = compose(mediumSound(constant("1")), "Medium").at(0);
    const Wave wanted = mooreReverb(drySound(1), {0.46, 0.48, 0.5, 0.52, 0.53, 0.55},
                                    {0.295, 0.285, 0.275, 0.265, 0.26, 0.25}, 0.7, 0.05);
    const double difference = largestDifference(wanted, wet);
    expect(difference < 0.001, "the sound differs from the published reverberator by "
                                   + std::to_string(100 * difference) + "% of its peak");
}

// REV_Advanced with the lists that Medium works out from its Spread sounds
// the same, and different lists sound different.
void testAdvancedReverbUsesItsGainLists()
{
    const Wave medium = compose(mediumSound(constant("1")), "Medium").at(0);
    const Wave same =
        compose(advancedSound(mediumCombGains, mediumLowPassGains), "the same gains").at(0);
    const double difference = largestDifference(medium, same);
    expect(difference < 0.0001, "Advanced with Medium's gains differs from Medium by "
                                    + std::to_string(100 * difference) + "% of its peak");
    // One changed entry at the end of each list is enough to hear.
    const Wave comb = compose(advancedSound("0.46, 0.48, 0.5, 0.52, 0.53, 0.2", mediumLowPassGains),
                              "another comb gain").at(0);
    expect(largestDifference(medium, comb) > 0.01, "changing the last Comb Gain changed nothing");
    const Wave lowPass = compose(advancedSound(mediumCombGains, "0.295, 0.285, 0.275, 0.265, 0.26, 0"),
                                 "another LP gain").at(0);
    expect(largestDifference(medium, lowPass) > 0.01, "changing the last LP Gain changed nothing");
}

// Reverb Percentage mixes: 0 is the dry sound, 1 only the reverberated one,
// and 0.25 a quarter of it with three quarters of the dry sound.
void testReverbPercentageMixesWetAndDry()
{
    const Wave& dry = drySound(1);
    const Wave none = compose(mediumSound(constant("0")), "0 percent").at(0);
    expect(largestDifference(dry, none) < 0.0001, "at Percentage 0 the sound should be the dry one");
    expectNear(level(none, 1.0, 10.0), 0.0, 1e-6, "at Percentage 0, the tail's loudness");

    const Wave wet = compose(mediumSound(constant("1")), "100 percent").at(0);
    const Wave quarter = compose(mediumSound(constant("0.25")), "25 percent").at(0);
    Wave wanted(dry.size());
    for (size_t i = 0; i < wanted.size(); ++i)
        wanted[i] = 0.25 * wet.at(i) + 0.75 * dry[i];
    expect(largestDifference(wanted, quarter) < 0.0001,
           "at Percentage 0.25 the sound should be 1/4 reverberated and 3/4 dry");
}

// By PARTIAL, the reverb of partial 1 leaves partial 2 dry: taking the dry
// sound away leaves nothing at 880 Hz, and only 440 Hz rings on.
void testReverbByPartialAffectsOnlyItsPartial()
{
    ProjectSpec spec;
    spec.partials = 2;
    const std::vector<std::string> on = {constant("1"), "0.5", "0.7", "0.05"};
    std::vector<std::string> off = on;
    off[0] = constant("0");
    spec.reverberation = mediumReverb("PARTIAL", {on, off});
    const Wave wave = compose(spec, "Medium by partial").at(0);
    const Wave& dry = drySound(2);
    Wave change(dry.size());
    for (size_t i = 0; i < change.size(); ++i)
        change[i] = wave[i] - dry[i];
    const double strength = loudnessAt(dry, 440);
    expect(loudnessAt(change, 440) / strength > 0.1, "partial 1 was not reverberated");
    expectNear(loudnessAt(change, 880) / strength, 0.0, 0.01, "the change to partial 2");
    expect(level(wave, 1.0, 1.1) > 0.01 * level(dry, 0, 1), "partial 1 leaves no tail");

    ProjectSpec advanced = spec;
    advanced.reverberation = advancedReverb(
        "PARTIAL", {{on[0], mediumCombGains, mediumLowPassGains, "0.7", "0.05"},
                    {off[0], mediumCombGains, mediumLowPassGains, "0.7", "0.05"}});
    expect(largestDifference(wave, compose(advanced, "Advanced by partial").at(0)) < 0.0001,
           "Advanced by partial with Medium's gains should sound the same as Medium by partial");
}

// A reverb on the whole sound keeps partials where they were placed: partial
// 1's tail rings on only in channel 1, partial 2's only in channel 2.
void testSoundReverbKeepsPartialsInPlace()
{
    ProjectSpec spec = mediumSound(constant("1"));
    spec.channels = 2;
    spec.partials = 2;
    spec.spatialization = space("MULTI_PAN", "PARTIAL",
                                {{constant("1"), constant("0")}, {constant("0"), constant("1")}});
    const std::vector<Wave> channels = compose(spec, "placed partials with reverb");
    for (int c = 0; c < 2; ++c) {
        const double own = loudnessAt(channels[c], 440.0 * (c + 1));
        const double other = loudnessAt(channels[c], 440.0 * (2 - c));
        expect(own > 0.001 && other < 0.05 * own,
               "channel " + std::to_string(c + 1) + " should have only partial "
                   + std::to_string(c + 1));
    }
}

// A sound that isn't placed is the same in every channel, and so is its
// reverb: nothing of one channel's echoes may leak into the next.
void testReverbIsTheSameInEveryChannel()
{
    ProjectSpec spec = mediumSound(constant("1"));
    spec.channels = 3;
    const std::vector<Wave> channels = compose(spec, "3 channels");
    for (int c = 1; c < 3; ++c) {
        const double difference = largestDifference(channels[0], channels[c]);
        expect(difference < 0.00001, "channel " + std::to_string(c + 1) + " differs from channel 1 by "
                                         + std::to_string(100 * difference) + "% of its peak");
    }
}

// The tail must be allowed to fade. When the file stops while the echoes are
// still well above silence, the sound is cut off with a click. -50 dB is
// about 0.3% of the sound's loudness.
void testReverbTailsFadeOutBeforeTheSoundEnds()
{
    const std::vector<std::pair<std::string, ProjectSpec>> reverbs = {
        {"Medium with the tutorial's settings", mediumSound(constant("1"))},
        {"Medium with Delay 0.01", mediumSound(constant("1"), "0.5", "0.01")},
        {"Medium with Hi/Low Spread 0.8", mediumSound(constant("1"), "0.8")},
        {"Advanced with the tutorial's settings",
         advancedSound("0.6, 0.6, 0.6, 0.6, 0.6, 0.6", "0.2, 0.2, 0.2, 0.2, 0.2, 0.2")},
        // Quiet comb filters, so the all-pass filter's own echoes last longest.
        {"Advanced with a long Delay",
         advancedSound("0.2, 0.2, 0.2, 0.2, 0.2, 0.2", "0.2, 0.2, 0.2, 0.2, 0.2, 0.2", "0.3", "0.58")},
    };
    const double dry = level(drySound(1), 0, 1);
    for (const auto& [what, spec] : reverbs) {
        const Wave wave = compose(spec, what).at(0);
        const double end = static_cast<double>(wave.size()) / sampleRate;
        const double decibels = 20 * std::log10(std::max(level(wave, end - 0.02, end) / dry, 1e-9));
        expect(end > 1.1, what + ": the sound ends without a tail");
        expect(decibels < -50, what + ": the sound stops while its echoes are still at "
                                   + std::to_string(decibels) + " dB (after "
                                   + std::to_string(end - 1) + " s of tail)");
    }
}

// Some gains make each echo louder than the one before, so the reverb would
// grow forever. cmod must refuse them, not crash or cut the sound short.
void testReverbThatNeverFadesIsReported()
{
    // Only the third entry is wrong, and cmod must say so.
    expectProjectError(advancedSound("0.6, 0.6, 0.6, 0.6, 0.6, 0.6", "0.2, 0.2, 0.5, 0.2, 0.2, 0.2"),
                       {"REV_Advanced", "Comb Gain", "Entry 3"}, "Advanced gains");
    expectProjectError(advancedSound("0.1, 0.1, 0.1, 0.1, 0.1, 0.1", "0.2, 0.2, 0.2, 0.2, 0.2, 1.5"),
                       {"REV_Advanced", "LP Gain", "Entry 6"}, "Advanced, LP Gain above 1");
    // At exactly 1 the echoes stay equally loud forever.
    for (const std::string spread : {"1", "1.1"})
        expectProjectError(mediumSound(constant("1"), spread, "0.01"),
                           {"REV_Medium", "Hi/Low Spread", spread},
                           "Medium with Hi/Low Spread " + spread);
    for (const std::string gain : {"1.5", "-1.5"}) {
        expectProjectError(mediumSound(constant("1"), "0.5", "0.05", gain),
                           {"REV_Medium", "Gain All Pass", gain},
                           "Medium with Gain All Pass " + gain);
        expectProjectError(advancedSound(mediumCombGains, mediumLowPassGains, "0.05", gain),
                           {"REV_Advanced", "Gain All Pass", gain},
                           "Advanced with Gain All Pass " + gain);
    }
    expectProjectError(simpleSound("2.5"), {"REV_Simple", "Room Size", "2.5"}, "Simple, Room Size 2.5");
}

// Settings just inside the limits are still reverbs, not errors.
void testStrongReverbsAreAccepted()
{
    const std::vector<std::pair<std::string, ProjectSpec>> reverbs = {
        {"Medium with Hi/Low Spread 0.9", mediumSound(constant("1"), "0.9", "0.01")},
        {"Medium with Gain All Pass 1", mediumSound(constant("1"), "0.5", "0.05", "1")},
        {"Advanced, Comb Gain and LP Gain add up to 0.95",
         advancedSound("0.65, 0.65, 0.65, 0.65, 0.65, 0.65", "0.3, 0.3, 0.3, 0.3, 0.3, 0.3")},
        {"Simple with Room Size 0", simpleSound("0")},
        {"Simple with Room Size 1", simpleSound("1")},
    };
    for (const auto& [what, spec] : reverbs)
        expect(largestDifference(drySound(1), compose(spec, what).at(0)) > 0.05,
               what + " left the sound dry");
}

// Delay 0 or an empty Percentage switches the reverb off with a warning, and
// the sound is exactly the dry one.
void testReverbWithoutDelayOrPercentageIsSkipped()
{
    expect(largestDifference(drySound(1), composeWithWarning(mediumSound(constant("1"), "0.5", "0"),
                                                             {"REV_Medium", "Delay"},
                                                             "Medium, Delay 0").at(0)) < 0.0001,
           "Medium with Delay 0 should leave the sound dry");
    expect(largestDifference(drySound(1), composeWithWarning(mediumSound(""), {"REV_Medium", "Percent"},
                                                             "Medium, no Percentage").at(0)) < 0.0001,
           "Medium without a Percentage should leave the sound dry");
    expect(largestDifference(drySound(1),
                             composeWithWarning(advancedSound(mediumCombGains, mediumLowPassGains, "0"),
                                                {"REV_Advanced", "Delay"}, "Advanced, Delay 0").at(0))
               < 0.0001,
           "Advanced with Delay 0 should leave the sound dry");
}

// Partials without a row of reverb settings stay dry, with a warning; rows
// beyond the last partial are ignored, with a warning.
void testReverbRowsThatDontMatchThePartials()
{
    const std::vector<std::string> row = {constant("1"), "0.5", "0.7", "0.05"};
    ProjectSpec spec;
    spec.partials = 2;
    spec.reverberation = mediumReverb("PARTIAL", {row});
    const Wave one =
        composeWithWarning(spec, {"REV_Medium", "partial #2"}, "one row for two partials").at(0);
    Wave change(drySound(2).size());
    for (size_t i = 0; i < change.size(); ++i)
        change[i] = one[i] - drySound(2)[i];
    expect(loudnessAt(change, 440) > 0.1 * loudnessAt(drySound(2), 440),
           "one row for two partials: partial 1 was not reverberated");
    expectNear(loudnessAt(change, 880) / loudnessAt(drySound(2), 440), 0.0, 0.01,
               "one row for two partials: the change to partial 2");

    spec.reverberation = mediumReverb("PARTIAL", {row, row});
    const Wave two = compose(spec, "two rows").at(0);
    spec.reverberation = mediumReverb("PARTIAL", {row, row, row});
    const Wave three = composeWithWarning(spec, {"REV_Medium", "Extra"}, "three rows").at(0);
    expect(largestDifference(two, three) < 0.0001, "an extra row changed the sound");
}

// Settings that can't work are project errors that name what's wrong.
void testWrongReverbSettingsAreReported()
{
    expectProjectError(mediumSound(constant("1"), "0.5", "-1"), {"REV_Medium", "Delay"},
                       "negative Delay");
    expectProjectError(simpleSound("-1"), {"REV_Simple", "Room Size", "-1"}, "Room Size -1");
    expectProjectError(advancedSound("0.5, 0.5, 0.5, 0.5, 0.5", mediumLowPassGains),
                       {"Comb Gain List", "5", "6"}, "five Comb Gains");
    expectProjectError(advancedSound(mediumCombGains, "0.1, 0.1, 0.1, 0.1, 0.1, 0.1, 0.1"),
                       {"LP Gain List", "7", "6"}, "seven LP Gains");
    ProjectSpec spec;
    spec.reverberation = mediumReverb("HALF", {{constant("1"), "0.5", "0.7", "0.05"}});
    expectProjectError(spec, {"Reverb", "HALF"}, "unknown Apply");
    spec.reverberation = reverb("REV_Huge", "SOUND", {"Size"}, {{"0.5"}});
    expectProjectError(spec, {"REV_Huge"}, "unknown reverb");
}

// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Filters (LASS.Filters checks the filter curves themselves)

// Each type changes the partials at 440, 880, ... 3520 Hz the way the tutorial
// says, in both channels: 0.5 is a filter that halves a partial.
void testFiltersChangeTheRightPartials()
{
    struct Case {
        std::string what, xml;
        int partial;
        double low, high;
    };
    const std::vector<Case> cases = {
        {"LPF at 1000 Hz keeps 440 Hz", filter("LPF", "1000", "1"), 1, 0.9, 1.3},
        {"LPF at 1000 Hz reduces 3520 Hz", filter("LPF", "1000", "1"), 8, 0.0, 0.1},
        {"HPF at 1000 Hz reduces 440 Hz", filter("HPF", "1000", "1"), 1, 0.0, 0.3},
        {"HPF at 1000 Hz keeps 3520 Hz", filter("HPF", "1000", "1"), 8, 0.9, 1.2},
        {"BPF at 880 Hz keeps 880 Hz", filter("BPF", "880", "1"), 2, 0.98, 1.02},
        {"BPF at 880 Hz reduces 3520 Hz", filter("BPF", "880", "1"), 8, 0.0, 0.25},
        {"NF at 880 Hz removes 880 Hz", filter("NF", "880", "1"), 2, 0.0, 0.02},
        {"NF at 880 Hz keeps 3520 Hz", filter("NF", "880", "1"), 8, 0.95, 1.02},
        {"PBEQF at 880 Hz with -6 dB halves 880 Hz", filter("PBEQF", "880", "1", "-6"), 2, 0.49, 0.51},
        {"PBEQF at 880 Hz with 6 dB doubles 880 Hz", filter("PBEQF", "880", "1", "6"), 2, 1.97, 2.02},
        {"LSF at 1500 Hz with -6 dB about halves 440 Hz", filter("LSF", "1500", "1", "-6"), 1, 0.48, 0.55},
        {"LSF at 1500 Hz with -6 dB keeps 3520 Hz", filter("LSF", "1500", "1", "-6"), 8, 0.9, 1.05},
        {"HSF at 1500 Hz with -6 dB keeps 440 Hz", filter("HSF", "1500", "1", "-6"), 1, 0.9, 1.05},
        {"HSF at 1500 Hz with -6 dB about halves 3520 Hz", filter("HSF", "1500", "1", "-6"), 8, 0.48, 0.55},
    };
    std::map<std::string, std::vector<Wave>> sounds;  // one cmod run per filter
    for (const Case& c : cases) {
        if (!sounds.count(c.xml)) {
            ProjectSpec spec;
            spec.partials = 8;
            spec.channels = 2;
            spec.spatialization = space("MULTI_PAN", "SOUND", {{constant("1")}, {constant("1")}});
            spec.filter = c.xml;
            sounds[c.xml] = compose(spec, c.what);
        }
        const double frequency = 440.0 * c.partial;
        for (size_t channel = 0; channel < 2; ++channel) {
            const double gain = loudnessAt(sounds[c.xml].at(channel), frequency)
                / loudnessAt(drySound(8), frequency);
            expect(gain >= c.low && gain <= c.high,
                   c.what + ": in channel " + std::to_string(channel + 1) + " it should be "
                       + std::to_string(c.low) + " to " + std::to_string(c.high)
                       + " times as loud as without the filter, but is " + std::to_string(gain));
        }
    }
}

// A filter can only work between 0 Hz and half the sample rate. Outside that,
// cmod must say so instead of writing a broken or silent sound.
void testImpossibleFilterSettingsAreReported()
{
    auto refuse = [](const std::string& frequency, const std::string& bandWidth,
                     const std::string& field, const std::string& what) {
        ProjectSpec spec;
        spec.filter = filter("LPF", frequency, bandWidth);
        expectProjectError(spec, {"Filter", field}, what);
    };
    refuse("0", "1", "Frequency", "a frequency of 0 Hz");
    refuse("-500", "1", "Frequency", "a negative frequency");
    refuse("22050", "1", "Frequency", "a frequency of half the sample rate");
    refuse("30000", "1", "Frequency", "a frequency above half the sample rate");
    refuse("1000", "0", "BandWidth", "a band width of 0");
    refuse("1000", "-1", "BandWidth", "a negative band width");
}

void testUnknownFilterTypeIsReported()
{
    ProjectSpec spec;
    spec.filter = filter("XYZ", "1000", "1");
    expectProjectError(spec, {"Unknown filter Type", "XYZ"}, "filter type XYZ");
}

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
        std::cerr << "usage: CmodSpaceTests <path to cmod>\n";
        return 2;
    }
    cmodProgram = fs::absolute(argv[1]);

    std::vector<std::string> failedTests;
    runTest("testMultiPanGivesEachChannelItsLevel", testMultiPanGivesEachChannelItsLevel, failedTests);
    runTest("testMultiPanFollowsMovingEnvelopes", testMultiPanFollowsMovingEnvelopes, failedTests);
    runTest("testMultiPanByPartialPlacesEachPartial", testMultiPanByPartialPlacesEachPartial, failedTests);
    runTest("testMultiPanSkipsAPartialWithAnEmptyEnvelope", testMultiPanSkipsAPartialWithAnEmptyEnvelope, failedTests);
    runTest("testMultiPanWithFewerRowsThanPartials", testMultiPanWithFewerRowsThanPartials, failedTests);
    runTest("testMultiPanWithoutEnvelopesForTheSound", testMultiPanWithoutEnvelopesForTheSound, failedTests);
    runTest("testMultiPanWithMoreChannelsThanTheProject", testMultiPanWithMoreChannelsThanTheProject, failedTests);
    runTest("testMultiPanWithFewerChannelsThanTheProject", testMultiPanWithFewerChannelsThanTheProject, failedTests);
    runTest("testPolarPutsTheSoundAtItsSpeaker", testPolarPutsTheSoundAtItsSpeaker, failedTests);
    runTest("testPolarRadiusZeroIsTheMiddle", testPolarRadiusZeroIsTheMiddle, failedTests);
    runTest("testPolarFollowsMovingTheta", testPolarFollowsMovingTheta, failedTests);
    runTest("testPolarByPartial", testPolarByPartial, failedTests);
    runTest("testPolarWithoutRadius", testPolarWithoutRadius, failedTests);
    runTest("testStereoByPartial", testStereoByPartial, failedTests);
    runTest("testUnknownSpaceSettingsAreReported", testUnknownSpaceSettingsAreReported, failedTests);
    runTest("testMediumReverbMatchesThePublishedDesign", testMediumReverbMatchesThePublishedDesign, failedTests);
    runTest("testAdvancedReverbUsesItsGainLists", testAdvancedReverbUsesItsGainLists, failedTests);
    runTest("testReverbPercentageMixesWetAndDry", testReverbPercentageMixesWetAndDry, failedTests);
    runTest("testReverbByPartialAffectsOnlyItsPartial", testReverbByPartialAffectsOnlyItsPartial, failedTests);
    runTest("testSoundReverbKeepsPartialsInPlace", testSoundReverbKeepsPartialsInPlace, failedTests);
    runTest("testReverbIsTheSameInEveryChannel", testReverbIsTheSameInEveryChannel, failedTests);
    runTest("testReverbTailsFadeOutBeforeTheSoundEnds", testReverbTailsFadeOutBeforeTheSoundEnds, failedTests);
    runTest("testReverbThatNeverFadesIsReported", testReverbThatNeverFadesIsReported, failedTests);
    runTest("testStrongReverbsAreAccepted", testStrongReverbsAreAccepted, failedTests);
    runTest("testReverbWithoutDelayOrPercentageIsSkipped", testReverbWithoutDelayOrPercentageIsSkipped, failedTests);
    runTest("testReverbRowsThatDontMatchThePartials", testReverbRowsThatDontMatchThePartials, failedTests);
    runTest("testWrongReverbSettingsAreReported", testWrongReverbSettingsAreReported, failedTests);
    runTest("testFiltersChangeTheRightPartials", testFiltersChangeTheRightPartials, failedTests);
    runTest("testImpossibleFilterSettingsAreReported", testImpossibleFilterSettingsAreReported, failedTests);
    runTest("testUnknownFilterTypeIsReported", testUnknownFilterTypeIsReported, failedTests);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " CMOD space and reverb test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }
    std::cerr << "\nAll CMOD space and reverb tests passed\n";
    return 0;
}
