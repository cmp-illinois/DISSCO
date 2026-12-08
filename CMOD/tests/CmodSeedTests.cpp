// Tests that a project's Seed decides its piece: composing the same project
// with the same Seed twice must give the same sound file, byte for byte.
// -- Tony Chai, 2026
//
// Usage (ctest passes this): CmodSeedTests <cmod>
//
// The test project is a long piece of many short sounds, each with its own
// random loudness (RandomDensity), so cmod keeps drawing random numbers while
// earlier sounds are already rendering on another thread. That overlap is
// what broke the Seed before #244: LASS reseeded the shared C rand() from
// the clock while rendering, and drew from it for transients, so CMOD's later
// draws followed the clock instead of the Seed.

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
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
// checks depend on this one (e.g. cmod failed, so there's no sound to compare).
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
// The test project

constexpr int soundCount = 400;     // sounds in the piece
constexpr double soundLength = 0.05; // seconds each
constexpr double soundGap = 0.02;    // seconds between starts

// 400 sounds of 0.05 s, one every 0.02 s (about 9 s), each with 2 partials
// from 440 Hz and its own loudness drawn by RandomDensity (40-50), with the
// given Seed.
std::string projectXml(const std::string& seed)
{
    const std::string constantOne = "<Fun><Name>EnvLib</Name><Env>1</Env><Scale>1</Scale></Fun>";
    const std::string center = "<Fun><Name>EnvLib</Name><Env>1</Env><Scale>0.5</Scale></Fun>";
    const std::string randomLoudness =
        "<Fun><Name>RandomDensity</Name><Envelope>1</Envelope><LowBound>40</LowBound>"
        "<HighBound>50</HighBound></Fun>";
    const double pieceLength = soundCount * soundGap + soundLength + 1;
    auto event = [](const std::string& type, const std::string& name, int children,
                    const std::string& start, const std::string& duration,
                    const std::string& child, const std::string& childType) {
        return "<Event orderInPalette=\"\"><EventType>" + type + "</EventType><Name>" + name
            + "</Name><MaxChildDuration>100000</MaxChildDuration><EDUPerBeat>60</EDUPerBeat>"
              "<TimeSignature><Entry1>4</Entry1><Entry2>4</Entry2></TimeSignature>"
              "<Tempo><MethodFlag>0</MethodFlag><Prefix>0</Prefix><NoteValue>2</NoteValue>"
              "<FractionEntry1/><FractionEntry2/><ValueEntry>60</ValueEntry></Tempo>"
              "<NumberOfChildren><MethodFlag>0</MethodFlag><Entry1>" + std::to_string(children)
            + "</Entry1><Entry2/><Entry3/></NumberOfChildren><ChildEventDefinition><Entry1>"
            + start + "</Entry1><Entry2>0</Entry2><Entry3>" + duration + "</Entry3>"
              "<AttackSieve/><DurationSieve/><DefinitionFlag>0</DefinitionFlag>"
              "<StartTypeFlag>2</StartTypeFlag><DurationTypeFlag>2</DurationTypeFlag>"
              "</ChildEventDefinition><Layers><Layer><ByLayer/><DiscretePackages><Package>"
              "<EventName>" + child + "</EventName><EventType>" + childType + "</EventType>"
              "<Weight>1</Weight><AttackEnvelope/><AttackEnvelopeScale>1</AttackEnvelopeScale>"
              "<DurationEnvelope/><DurationEnvelopeScale>1</DurationEnvelopeScale></Package>"
              "</DiscretePackages></Layer></Layers><Spatialization/><Reverb/><Filter/>";
    };

    std::string xml =
        "<?xml version='1.0' encoding='UTF-8'?><ProjectRoot><ProjectConfiguration>"
        "<Title>seed</Title><FileFlag>THMLBsnv</FileFlag><TopEvent>0</TopEvent>"
        "<PieceStartTime>0</PieceStartTime><Duration>" + std::to_string(pieceLength)
        + "</Duration><Synthesis>True</Synthesis><Score>False</Score><GrandStaff>False</GrandStaff>"
          "<NumberOfStaff>1</NumberOfStaff><NumberOfChannels>2</NumberOfChannels>"
          "<SampleRate>44100</SampleRate><SampleSize>24</SampleSize>"
          "<NumberOfThreads>1</NumberOfThreads><OutputParticel>False</OutputParticel><Seed>"
        + seed + "</Seed></ProjectConfiguration><NoteModifiers><DefaultModifiers/>"
          "<CustomModifiers/></NoteModifiers><EnvelopeLibrary>\n1\nEnvelope 1\n2\n"
          "0.000     1.000     LINEAR              FLEXIBLE    1.000\n"
          "1.000     1.000\n</EnvelopeLibrary><MarkovModelLibrary>\n0\n</MarkovModelLibrary><Events>";
    // Top: one Bottom child over the whole piece (start/duration in seconds).
    xml += event("0", "0", 1, "0", std::to_string(pieceLength), "s1", "4") + "<Modifiers/></Event>";
    // Bottom: soundCount sounds, sound n starting at n * soundGap seconds.
    xml += event("4", "s1", soundCount,
                 "<Fun><Name>CURRENT_CHILD_NUM</Name></Fun> * " + std::to_string(soundGap),
                 std::to_string(soundLength), "sp1", "5")
        + "<ExtraInfo><FrequencyInfo><FrequencyFlag>2</FrequencyFlag>"
          "<FrequencyContinuumFlag>0</FrequencyContinuumFlag><FrequencyEntry1>440"
          "</FrequencyEntry1><FrequencyEntry2/></FrequencyInfo><Loudness>" + randomLoudness
        + "</Loudness><Phase>0</Phase><Spatialization><Fun><Name>SPA</Name><Method>STEREO</Method>"
          "<Apply>SOUND</Apply><Channels><Partials><P>" + center + "</P></Partials></Channels>"
          "</Fun></Spatialization><Reverb/><Filter/>"
          "<ModifierUsage samplingScope=\"per-sound\" version=\"1\"/><Modifiers></Modifiers>"
          "</ExtraInfo></Event>";
    // Spectrum: 2 equally loud harmonic partials.
    xml += "<Event orderInPalette=\"0\"><EventType>5</EventType><Name>sp1</Name>"
           "<NumberOfPartials>2</NumberOfPartials><Deviation>0</Deviation><GenerateSpectrum/>"
           "<Spectrum><Partial>" + constantOne + "</Partial><Partial>" + constantOne
        + "</Partial></Spectrum></Event>";
    return xml + "</Events></ProjectRoot>";
}

// ---------------------------------------------------------------------------
// Running cmod

std::string lastLines(const std::string& output)
{
    return output.size() > 1500 ? "..." + output.substr(output.size() - 1500) : output;
}

// Composes the project with `seed` in a fresh folder, the way LASSIE runs
// cmod, and returns the bytes of the sound file it writes. Stops the test if
// cmod fails or writes no sound file.
std::string compose(const std::string& seed, const std::string& label)
{
    std::string safeLabel;
    for (char c : currentTest + "-" + label)
        safeLabel += std::isalnum(static_cast<unsigned char>(c)) ? c : '-';
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path folder = fs::temp_directory_path()
        / ("dissco-cmod-seed-test-" + safeLabel + "-" + std::to_string(stamp));
    fs::remove_all(folder);
    fs::create_directories(folder);
    const fs::path projectFile = folder / "seed.dissco";
    std::ofstream(projectFile, std::ios::binary) << projectXml(seed);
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

    const std::string output = readFile(log);
    require(status == 0, label + ": cmod exited with code " + std::to_string(status)
                             + ". Its output ended with:\n" + lastLines(output));
    fs::path soundFile;
    if (fs::exists(folder / "SoundFiles"))
        for (const auto& entry : fs::directory_iterator(folder / "SoundFiles"))
            soundFile = entry.path();
    require(!soundFile.empty(), label + ": cmod wrote no sound file. Its output ended with:\n"
                                    + lastLines(output));
    const std::string bytes = readFile(soundFile);
    fs::remove_all(folder);
    return bytes;
}

// How many bytes of two files differ (bytes past the shorter one count too).
size_t differingBytes(const std::string& a, const std::string& b)
{
    size_t differing = a.size() > b.size() ? a.size() - b.size() : b.size() - a.size();
    for (size_t i = 0; i < a.size() && i < b.size(); i++)
        differing += a[i] != b[i];
    return differing;
}

// ---------------------------------------------------------------------------
// Tests

// The same project with the same Seed, composed twice, gives the same sound
// file. (Before #244, the second run differed in about 1.9 million of
// 2.9 million bytes, because rendering reseeded CMOD's random numbers from
// the clock.)
void testSameSeedGivesTheSamePiece()
{
    const std::string first = compose("12345", "first");
    const std::string second = compose("12345", "second");
    const size_t differing = differingBytes(first, second);
    expect(differing == 0, "two runs with Seed 12345 gave different sound files ("
                               + std::to_string(differing) + " of "
                               + std::to_string(first.size()) + " bytes differ)");
}

// A different Seed gives a different piece, so the random loudness really
// reaches the sound (otherwise testSameSeedGivesTheSamePiece proves nothing).
void testDifferentSeedGivesADifferentPiece()
{
    const std::string a = compose("12345", "seed-12345");
    const std::string b = compose("54321", "seed-54321");
    expect(differingBytes(a, b) > 0,
           "Seeds 12345 and 54321 gave the same sound file, so the test piece's "
           "random loudness doesn't reach the sound");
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
        std::cerr << "usage: CmodSeedTests <path to cmod>\n";
        return 2;
    }
    cmodProgram = fs::absolute(argv[1]);

    std::vector<std::string> failedTests;
    runTest("testSameSeedGivesTheSamePiece", testSameSeedGivesTheSamePiece, failedTests);
    runTest("testDifferentSeedGivesADifferentPiece", testDifferentSeedGivesADifferentPiece, failedTests);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " CMOD seed test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }
    std::cerr << "\nAll CMOD seed tests passed\n";
    return 0;
}
