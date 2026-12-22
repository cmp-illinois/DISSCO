// Tests for Discrete events: an event whose children are placed by an Attack
// Sieve (allowed start times), a Duration Sieve (allowed durations) and the
// Weight and envelopes of each child type. -- Tony Chai, 2026
//
// The rules checked here are the ones the sound tutorial gives composers:
//  - children start on the Attack Sieve, last a duration from the Duration
//    Sieve, and stay inside the event;
//  - children in the same layer never overlap, but different layers may;
//  - Weights decide how many children each type gets, and the envelopes make
//    some starts and durations more likely than others;
//  - when the children don't fit, cmod tries again a few times, and then stops
//    with an error that says what to change.
//
// Usage (ctest passes this): CmodDiscreteTests <cmod>
//
// Placement is random, so one placement proves little. Each test writes a
// project with many copies of the same Discrete event, runs the real cmod
// program once, and checks every copy in the project's .particel report. All
// times are in EDU; the tempo makes 60 EDU one beat and one second. Sound
// synthesis is off, which doesn't change the report.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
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
// checks depend on this one (e.g. cmod failed, so there is no report).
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

std::string listText(const std::vector<int>& values)
{
    std::string text;
    for (int value : values)
        text += (text.empty() ? "" : ", ") + std::to_string(value);
    return text;
}

std::string libraryEnvelope(const std::string& number, const std::string& scale)
{
    return "<Fun><Name>EnvLib</Name><Env>" + number + "</Env><Scale>" + scale + "</Scale></Fun>";
}

// A MakeSieve that allows exactly `values`, with equal weights unless given.
std::string sieve(const std::vector<int>& values, std::vector<int> weights = {})
{
    if (weights.empty())
        weights.assign(values.size(), 1);
    return "<Fun><Name>MakeSieve</Name><Low>" + libraryEnvelope("1", "0") + "</Low><High>"
        + libraryEnvelope("1", "100000") + "</High><Method>MEANINGFUL</Method><Elements>"
        + listText(values) + "</Elements><WeightMethod>INCLUDE</WeightMethod><Weight>"
        + listText(weights) + "</Weight><Offset>"
        + listText(std::vector<int>(values.size(), 0)) + "</Offset></Fun>";
}

// first, first + step, first + 2 * step, ... (`count` values)
std::vector<int> every(int step, int count, int first = 0)
{
    std::vector<int> values;
    for (int i = 0; i < count; ++i)
        values.push_back(first + i * step);
    return values;
}

// The project's envelope library: 1 is always 1; 2 is 0 in the first half and
// 1 in the second; 3 is always 0.
struct ChildType {
    std::string name;
    std::string weight = "1";
    std::string attackEnvelope = "1";
    std::string attackScale = "1";
    std::string durationEnvelope = "1";
};

struct DiscreteSpec {
    int copies = 24;                 // how many of this Discrete event to make
    int lengthEDU = 1200;
    std::string children = "1";      // Number of Children to Create
    std::string attacks;             // Attack Sieve
    std::string durations;           // Duration Sieve
    std::string maxChildDuration = "100000";
    std::vector<std::vector<ChildType>> layers = {{{"s1"}}};
    bool bottom = false;             // the Discrete event makes sounds itself
    std::string loudness = "45";     // of the sounds, in sones
};

std::string eventXml(const std::string& type, const std::string& name, const std::string& children,
                     const std::string& method, const std::string& duration,
                     const std::string& durationUnit, const DiscreteSpec& spec,
                     const std::string& childType,
                     const std::vector<std::vector<ChildType>>& layers)
{
    const bool discrete = method == "2";
    std::string xml = "<Event orderInPalette=\"\"><EventType>" + type + "</EventType><Name>" + name
        + "</Name><MaxChildDuration>" + (discrete ? spec.maxChildDuration : "1000")
        + "</MaxChildDuration><EDUPerBeat>60</EDUPerBeat>"
          "<TimeSignature><Entry1>4</Entry1><Entry2>4</Entry2></TimeSignature>"
          "<Tempo><MethodFlag>0</MethodFlag><Prefix>0</Prefix><NoteValue>2</NoteValue>"
          "<FractionEntry1/><FractionEntry2/><ValueEntry>60</ValueEntry></Tempo>"
          "<NumberOfChildren><MethodFlag>0</MethodFlag><Entry1>" + children
        + "</Entry1><Entry2/><Entry3/></NumberOfChildren><ChildEventDefinition><Entry1>0</Entry1>"
          "<Entry2>0</Entry2><Entry3>" + duration + "</Entry3><AttackSieve>"
        + (discrete ? spec.attacks : "") + "</AttackSieve><DurationSieve>"
        + (discrete ? spec.durations : "") + "</DurationSieve><DefinitionFlag>" + method
        + "</DefinitionFlag><StartTypeFlag>" + durationUnit + "</StartTypeFlag><DurationTypeFlag>"
        + durationUnit + "</DurationTypeFlag></ChildEventDefinition><Layers>";
    for (const auto& layer : layers) {
        xml += "<Layer><ByLayer/><DiscretePackages>";
        for (const ChildType& child : layer)
            xml += "<Package><EventName>" + child.name + "</EventName><EventType>" + childType
                + "</EventType><Weight>" + child.weight + "</Weight><AttackEnvelope>"
                + child.attackEnvelope + "</AttackEnvelope><AttackEnvelopeScale>"
                + child.attackScale + "</AttackEnvelopeScale><DurationEnvelope>"
                + child.durationEnvelope + "</DurationEnvelope><DurationEnvelopeScale>1"
                  "</DurationEnvelopeScale></Package>";
        xml += "</DiscretePackages></Layer>";
    }
    xml += "</Layers><Spatialization/><Reverb/><Filter/>";
    if (type == "4")
        xml += "<ExtraInfo><FrequencyInfo><FrequencyFlag>2</FrequencyFlag><FrequencyContinuumFlag>0"
               "</FrequencyContinuumFlag><FrequencyEntry1>440</FrequencyEntry1><FrequencyEntry2/>"
               "</FrequencyInfo><Loudness>" + spec.loudness + "</Loudness><Phase>0</Phase>"
               "<Spatialization/><Reverb/>"
               "<Filter/><ModifierUsage samplingScope=\"per-sound\" version=\"1\"/><Modifiers/>"
               "</ExtraInfo>";
    else
        xml += "<Modifiers/>";
    return xml + "</Event>";
}

// The Top "0" makes spec.copies of the Discrete event, all starting at 0.
// The Discrete event's children are Bottoms that make one sound each or, with
// spec.bottom, sounds that use the spectrum "s1".
std::string projectXml(const DiscreteSpec& spec)
{
    const std::string seconds = std::to_string(spec.lengthEDU / 60.0);
    const std::string parent = spec.bottom ? "sParent" : "Parent";
    const std::string parentType = spec.bottom ? "4" : "2";
    std::string xml =
        "<?xml version='1.0' encoding='UTF-8'?><ProjectRoot><ProjectConfiguration>"
        "<Title>discrete</Title><FileFlag>THMLBsnv</FileFlag><TopEvent>0</TopEvent>"
        "<PieceStartTime>0</PieceStartTime><Duration>" + seconds + "</Duration>"
        "<Synthesis>False</Synthesis><Score>False</Score><GrandStaff>False</GrandStaff>"
        "<NumberOfStaff>1</NumberOfStaff><NumberOfChannels>1</NumberOfChannels>"
        "<SampleRate>44100</SampleRate><SampleSize>24</SampleSize>"
        "<NumberOfThreads>1</NumberOfThreads><OutputParticel>True</OutputParticel>"
        "<Seed>discrete</Seed></ProjectConfiguration><NoteModifiers><DefaultModifiers/>"
        "<CustomModifiers/></NoteModifiers><EnvelopeLibrary>\n3\n"
        "Envelope 1\n2\n0.000 1.000 LINEAR FLEXIBLE 1.000\n1.000 1.000\n"
        "Envelope 2\n4\n0.000 0.000 LINEAR FLEXIBLE 0.480\n0.480 0.000 LINEAR FLEXIBLE 0.010\n"
        "0.490 1.000 LINEAR FLEXIBLE 0.510\n1.000 1.000\n"
        "Envelope 3\n2\n0.000 0.000 LINEAR FLEXIBLE 1.000\n1.000 0.000\n"
        "</EnvelopeLibrary><MarkovModelLibrary>\n0\n</MarkovModelLibrary><Events>";
    xml += eventXml("0", "0", std::to_string(spec.copies), "0", seconds, "2", spec, parentType,
                    {{{parent}}});
    xml += eventXml(parentType, parent, spec.children, "2", "1", "0", spec,
                    spec.bottom ? "5" : "4", spec.layers);
    std::set<std::string> children;
    for (const auto& layer : spec.layers)
        for (const ChildType& child : layer)
            children.insert(child.name);
    if (!spec.bottom)
        for (const std::string& child : children)
            xml += eventXml("4", child, "1", "0", "1", "0", spec, "5", {{{"spectrum"}}});
    return xml + "<Event orderInPalette=\"0\"><EventType>5</EventType><Name>"
        + (spec.bottom ? "s1" : "spectrum") + "</Name><NumberOfPartials>1</NumberOfPartials>"
          "<Deviation>0</Deviation><GenerateSpectrum/><Spectrum><Partial>"
        + libraryEnvelope("1", "1") + "</Partial></Spectrum></Event></Events></ProjectRoot>";
}

// ---------------------------------------------------------------------------
// Running cmod and reading its report

struct CmodRun {
    int exitCode = -1;
    std::string output;     // everything cmod printed
    std::string particel;   // empty if cmod wrote none
};

// Writes the project into a fresh folder and runs cmod on it there, the way
// LASSIE does.
CmodRun runCmod(const DiscreteSpec& spec)
{
    static int runs = 0;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path folder = fs::temp_directory_path()
        / ("dissco-cmod-discrete-test-" + std::to_string(stamp) + "-" + std::to_string(++runs));
    fs::create_directories(folder);
    const fs::path projectFile = folder / "discrete.dissco";
    std::ofstream(projectFile, std::ios::binary) << projectXml(spec);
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
    for (const auto& entry : fs::recursive_directory_iterator(folder))
        if (entry.path().extension() == ".particel")
            run.particel = readFile(entry.path());
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    return run;
}

std::string lastLines(const std::string& output)
{
    return output.size() > 900 ? "..." + output.substr(output.size() - 900) : output;
}

struct Child {
    std::string type;
    int start = 0;      // in EDU from the start of the Discrete event
    int duration = 0;   // in EDU
    int end() const { return start + duration; }
};
using Children = std::vector<Child>;

std::string text(const Children& children)
{
    std::string result;
    for (const Child& c : children)
        result += (result.empty() ? "" : ", ") + c.type + " " + std::to_string(c.start) + "-"
            + std::to_string(c.end());
    return "{" + result + "}";
}

// The children of every copy of the Discrete event, sorted by start time. A
// copy's section in the report starts with "+-Parent"; each child cmod placed
// is a "+-Discrete" section with its name and its start and duration in EDU.
// After "Retrying", cmod starts that copy over, so only its last
// `wantedChildren` placements count.
std::vector<Children> readChildren(const std::string& particel, std::size_t wantedChildren)
{
    std::vector<Children> copies;
    std::istringstream lines(particel);
    std::string line;
    bool inPlacement = false, inEDU = false;
    auto valueOf = [&line](const std::string& key) {
        const auto at = line.find(". " + key + ": ");
        return at == std::string::npos ? std::string() : line.substr(at + key.size() + 4);
    };
    while (std::getline(lines, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        const auto dash = line.find("+-");
        const std::string section = dash == std::string::npos ? "" : line.substr(dash + 2);
        if (section == "Parent" || section == "sParent") {
            copies.emplace_back();
        } else if (section == "Discrete" && !copies.empty()) {
            copies.back().emplace_back();
            inPlacement = true;
        } else if (line.find("End Discrete") != std::string::npos) {
            inPlacement = false;
        } else if (inPlacement) {
            Child& child = copies.back().back();
            if (!section.empty())
                inEDU = section == "EDU";
            if (child.type.empty() && !valueOf("Name").empty())
                child.type = valueOf("Name");
            if (inEDU && !valueOf("Start").empty())
                child.start = std::stoi(valueOf("Start"));
            if (inEDU && !valueOf("Duration").empty())
                child.duration = std::stoi(valueOf("Duration"));
        }
    }
    for (Children& children : copies) {
        if (children.size() > wantedChildren)
            children.erase(children.begin(),
                           children.end() - static_cast<std::ptrdiff_t>(wantedChildren));
        std::stable_sort(children.begin(), children.end(),
                         [](const Child& a, const Child& b) { return a.start < b.start; });
    }
    return copies;
}

// Composes the project, checks that every copy got all its children, and
// returns them.
std::vector<Children> childrenOf(const DiscreteSpec& spec, const CmodRun& run, const std::string& what)
{
    require(run.exitCode == 0, what + ": cmod exited with code " + std::to_string(run.exitCode)
                                   + ". Its output ended with:\n" + lastLines(run.output));
    const std::size_t wanted = std::stoul(spec.children);
    const std::vector<Children> copies = readChildren(run.particel, wanted);
    require(static_cast<int>(copies.size()) == spec.copies,
            what + ": the report has " + std::to_string(copies.size()) + " Discrete events, expected "
                + std::to_string(spec.copies));
    for (const Children& children : copies)
        require(children.size() == wanted, what + ": a Discrete event got "
                    + std::to_string(children.size()) + " of its " + spec.children + " children");
    return copies;
}

std::vector<Children> compose(const DiscreteSpec& spec, const std::string& what)
{
    return childrenOf(spec, runCmod(spec), what);
}

// Checks `rule` for every child, and reports the first child that breaks it.
void expectEveryChild(const std::vector<Children>& copies, const std::string& rule,
                      const std::function<bool(const Child&)>& holds)
{
    for (const Children& children : copies)
        for (const Child& child : children)
            if (!holds(child)) {
                expect(false, rule + ", but " + text({child}) + " doesn't. All children: "
                                  + text(children));
                return;
            }
}

bool contains(const std::vector<int>& values, int value)
{
    return std::find(values.begin(), values.end(), value) != values.end();
}

// Children of the same layer must not overlap. `layerOf` maps a type to its
// layer. Children are already sorted by start time.
void expectNoOverlap(const std::vector<Children>& copies, const std::string& what,
                     const std::map<std::string, int>& layerOf = {})
{
    for (const Children& children : copies)
        for (std::size_t i = 0; i < children.size(); ++i)
            for (std::size_t j = i + 1; j < children.size(); ++j) {
                const Child& a = children[i];
                const Child& b = children[j];
                if (!layerOf.empty() && layerOf.at(a.type) != layerOf.at(b.type))
                    continue;
                if (a.end() > b.start || a.start == b.start) {
                    expect(false, what + ": two children of one layer overlap: " + text({a, b})
                                      + ". All children: " + text(children));
                    return;
                }
            }
}

int countType(const Children& children, const std::string& type)
{
    return static_cast<int>(std::count_if(children.begin(), children.end(),
                                          [&](const Child& c) { return c.type == type; }));
}

// Every copy must have exactly this many children of `type`.
void expectTypeCount(const std::vector<Children>& copies, const std::string& type, int wanted,
                     const std::string& what)
{
    for (const Children& children : copies)
        if (countType(children, type) != wanted) {
            expect(false, what + ": expected " + std::to_string(wanted) + " children of type " + type
                              + ", got " + text(children));
            return;
        }
}

// cmod must stop with a "project error" that contains `words`, not crash.
void expectProjectError(const DiscreteSpec& spec, const std::vector<std::string>& words,
                        const std::string& what)
{
    const CmodRun run = runCmod(spec);
    expect(run.exitCode != 0, what + ": cmod finished as if nothing were wrong");
    expect(run.output.find("CMOD project error") != std::string::npos,
           what + ": cmod should stop with a \"CMOD project error\", but ended with code "
               + std::to_string(run.exitCode) + " and:\n" + lastLines(run.output));
    for (const std::string& word : words)
        expect(run.output.find(word) != std::string::npos,
               what + ": cmod's message should mention \"" + word + "\". Its output ended with:\n"
                   + lastLines(run.output));
}

// ---------------------------------------------------------------------------
// Where children go

// The tutorial's worked example: a Bottom with three one-second sounds and
// attacks at 0, 1, 2 and 3 seconds.
void testTutorialExample()
{
    DiscreteSpec spec;
    spec.bottom = true;
    spec.children = "3";
    spec.lengthEDU = 1800;
    spec.attacks = sieve({0, 60, 120, 180});
    spec.durations = sieve({60});
    spec.maxChildDuration = "60";
    const auto copies = compose(spec, "tutorial example");
    expectEveryChild(copies, "every sound should start at 0, 60, 120 or 180 EDU",
                     [](const Child& c) { return contains({0, 60, 120, 180}, c.start); });
    expectEveryChild(copies, "every sound should last 60 EDU",
                     [](const Child& c) { return c.duration == 60; });
    expectNoOverlap(copies, "tutorial example");
}

// While a sound is built, PREVIOUS_CHILD_END_TIME is where the sound placed
// before it ended, in EDU, and 0 for the first one. The loudness reports it:
// 1 sone more than a tenth of that end time.
void testPreviousChildEndTime()
{
    DiscreteSpec spec;
    spec.bottom = true;
    spec.children = "3";
    spec.lengthEDU = 600;
    spec.attacks = sieve({0, 60, 120, 180});
    spec.durations = sieve({60});
    spec.loudness = "1 + <Fun><Name>PREVIOUS_CHILD_END_TIME</Name></Fun> / 10";
    const CmodRun run = runCmod(spec);
    require(run.exitCode == 0, "previous end time: cmod failed:\n" + lastLines(run.output));

    // Where each sound ended, in the order cmod placed them, and what each
    // sound was then told about the one before it. Copies start at a
    // "+-sParent" section.
    std::vector<std::vector<int>> ends, previous;
    std::istringstream lines(run.particel);
    std::string line, section;
    int start = 0;
    while (std::getline(lines, line)) {
        if (const auto dash = line.find("+-"); dash != std::string::npos)
            section = line.substr(dash + 2, line.find_last_not_of(" \r") - dash - 1);
        const auto numberAfter = [&line](const std::string& key) -> std::optional<double> {
            const auto at = line.find(". " + key + ": ");
            if (at == std::string::npos)
                return std::nullopt;
            return std::stod(line.substr(at + key.size() + 4));
        };
        if (line.find("+-sParent") != std::string::npos) {
            ends.emplace_back();
            previous.emplace_back();
        } else if (section == "EDU" && !ends.empty()) {
            if (const auto placedAt = numberAfter("Start"))
                start = static_cast<int>(*placedAt);
            else if (const auto length = numberAfter("Duration"))
                ends.back().push_back(start + static_cast<int>(*length));
        } else if (!previous.empty()) {
            if (const auto loudness = numberAfter("Loudness"))
                previous.back().push_back(static_cast<int>(std::lround((*loudness - 1) * 10)));
        }
    }
    require(static_cast<int>(ends.size()) == spec.copies, "expected one section for each copy");
    for (std::size_t copy = 0; copy < ends.size(); ++copy) {
        const std::vector<int>& placed = ends[copy];
        require(placed.size() == 3 && previous[copy].size() == 3,
                "expected 3 placements and 3 sounds, got " + std::to_string(placed.size())
                    + " and " + std::to_string(previous[copy].size()));
        const std::vector<int> wanted = {0, placed[0], placed[1]};
        expect(previous[copy] == wanted, "previous end times: expected " + listText(wanted)
                                             + ", got " + listText(previous[copy]));
    }
}

// Children use only the sieves' values, and all of them come up.
void testChildrenUseTheSieves()
{
    DiscreteSpec spec;
    spec.copies = 60;
    spec.children = "3";
    spec.lengthEDU = 600;
    const std::vector<int> attacks = every(60, 10);
    const std::vector<int> durations = {60, 120, 180};
    spec.attacks = sieve(attacks);
    spec.durations = sieve(durations);
    const auto copies = compose(spec, "sieves");
    expectEveryChild(copies, "every start should be in the Attack Sieve",
                     [&](const Child& c) { return contains(attacks, c.start); });
    expectEveryChild(copies, "every duration should be in the Duration Sieve",
                     [&](const Child& c) { return contains(durations, c.duration); });
    std::set<int> starts, lengths;
    for (const Children& children : copies)
        for (const Child& c : children) {
            starts.insert(c.start);
            lengths.insert(c.duration);
        }
    expect(starts.size() == attacks.size(), "only " + std::to_string(starts.size()) + " of the "
               + std::to_string(attacks.size()) + " allowed starts were ever used");
    expect(lengths.size() == durations.size(), "only " + std::to_string(lengths.size()) + " of the "
               + std::to_string(durations.size()) + " allowed durations were ever used");
}

// A crowded layer with several durations: no overlaps, nothing past the end.
void testOneLayerNeverOverlaps()
{
    DiscreteSpec spec;
    spec.copies = 40;
    spec.children = "8";
    spec.lengthEDU = 600;
    spec.attacks = sieve(every(15, 40));
    spec.durations = sieve({15, 30, 45, 60});
    const auto copies = compose(spec, "crowded layer");
    expectNoOverlap(copies, "crowded layer");
    expectEveryChild(copies, "every child should end inside the 600-EDU event",
                     [](const Child& c) { return c.start >= 0 && c.end() <= 600; });
}

// Two types in one layer share its time; in two layers they may sound
// together. With 4 places and 4 children in each layer, both layers are full.
void testLayersMayOverlap()
{
    DiscreteSpec spec;
    spec.lengthEDU = 240;
    spec.attacks = sieve(every(60, 4));
    spec.durations = sieve({60});
    spec.children = "8";
    spec.layers = {{{"s1"}}, {{"s2"}}};
    const auto two = compose(spec, "two layers");
    expectTypeCount(two, "s1", 4, "two layers");
    expectTypeCount(two, "s2", 4, "two layers");
    expectNoOverlap(two, "two layers", {{"s1", 0}, {"s2", 1}});

    spec.children = "4";
    spec.layers = {{{"s1"}, {"s2"}}};
    expectNoOverlap(compose(spec, "one layer with two types"), "one layer with two types");
}

// No child lasts longer than Max Child Duration, which is in EDU here.
void testMaxChildDuration()
{
    DiscreteSpec spec;
    spec.children = "3";
    spec.attacks = sieve(every(60, 20));
    spec.durations = sieve({60, 240});
    spec.maxChildDuration = "90";
    const auto copies = compose(spec, "Max Child Duration");
    expectEveryChild(copies, "every child should last 60 EDU, or 240 cut to 90",
                     [](const Child& c) { return c.duration == 60 || c.duration == 90; });
}

// ---------------------------------------------------------------------------
// Which children, starts and durations are chosen

// Weights 1 : 3 share 8 children as 2 and 6. Weight 0 gets none.
void testWeightsShareTheChildren()
{
    DiscreteSpec spec;
    spec.children = "8";
    spec.attacks = sieve(every(60, 20));
    spec.durations = sieve({60});
    spec.layers = {{{"s1", "1"}, {"s2", "3"}}};
    expectTypeCount(compose(spec, "Weights 1 and 3"), "s1", 2, "Weights 1 and 3");
    spec.layers = {{{"s1", "3"}}, {{"s2", "1"}}};
    expectTypeCount(compose(spec, "Weights 3 and 1 in two layers"), "s1", 6,
                    "Weights 3 and 1 in two layers");
    spec.layers = {{{"s1", "0"}, {"s2", "1"}}};
    expectTypeCount(compose(spec, "Weight 0"), "s1", 0, "Weight 0");
}

// A type that should get about a third of a child may get one, never more,
// however unlikely the other type's envelope makes its starts.
void testRareTypeIsNotRepeated()
{
    DiscreteSpec spec;
    spec.children = "3";
    spec.attacks = sieve(every(60, 20));
    spec.durations = sieve({60});
    ChildType common{"s2", "9"};
    common.attackScale = "0.05";
    spec.layers = {{{"s1", "1"}}, {common}};
    int repeated = 0;
    const auto copies = compose(spec, "Weights 1 and 9");
    for (const Children& children : copies)
        repeated += countType(children, "s1") > 1;
    expect(repeated == 0, "with Weights 1 and 9 and 3 children, the type with Weight 1 came up more "
                          "than once in " + std::to_string(repeated) + " of "
                              + std::to_string(copies.size()) + " events");
}

// When the children can't be shared out evenly, every type gets its whole
// share and the children left over go to different types.
void testUnevenSharesStillFillTheEvent()
{
    DiscreteSpec spec;
    spec.children = "4";
    spec.attacks = sieve(every(60, 20));
    spec.durations = sieve({60});
    spec.layers = {{{"s1"}, {"s2"}, {"s3"}}};
    for (const Children& children : compose(spec, "4 children of 3 equal types"))
        for (const std::string type : {"s1", "s2", "s3"}) {
            const int count = countType(children, type);
            expect(count == 1 || count == 2, "4 children of 3 equal types: each type should come once or "
                                             "twice, but " + type + " came " + std::to_string(count)
                                                 + " times");
        }

    // Expected: 0.4 of s1 and 1.4 of each other type.
    spec.children = "6";
    spec.layers = {{{"s1", "4"}, {"s2", "14"}, {"s3", "14"}, {"s4", "14"}, {"s5", "14"}}};
    for (const Children& children : compose(spec, "6 children, one rare type"))
        expect(countType(children, "s1") <= 1, "6 children, one rare type: the rare type came "
                                                   + std::to_string(countType(children, "s1")) + " times");
}

// A start with weight 0 is never used, and weight 9 is used far more often
// than weight 1 (expected: 9 of 10; 120 tries can't fall below 3 of 4).
void testSieveWeights()
{
    DiscreteSpec spec;
    spec.copies = 120;
    spec.attacks = sieve({0, 60, 120}, {1, 9, 0});
    spec.durations = sieve({60, 120, 180}, {9, 1, 0});
    int often = 0, shortOnes = 0;
    const auto copies = compose(spec, "sieve weights");
    expectEveryChild(copies, "a start or duration with weight 0 should never be used",
                     [](const Child& c) { return c.start != 120 && c.duration != 180; });
    for (const Children& children : copies) {
        often += children[0].start == 60;
        shortOnes += children[0].duration == 60;
    }
    expect(often > 90 && often < 120, "the start with weight 9 of 10 was used "
                                          + std::to_string(often) + " times out of 120");
    expect(shortOnes > 90 && shortOnes < 120, "the duration with weight 9 of 10 was used "
                                                  + std::to_string(shortOnes) + " times out of 120");
}

// Envelope 2 is 0 in the first half of the list of starts or durations.
void testEnvelopesChooseStartsAndDurations()
{
    DiscreteSpec spec;
    spec.children = "3";
    spec.attacks = sieve(every(60, 20));
    spec.durations = sieve({60});
    ChildType late{"s1"};
    late.attackEnvelope = "2";
    spec.layers = {{late}};
    expectEveryChild(compose(spec, "Attack Envelope"),
                     "with an Attack Envelope that is 0 in the first half, every child should start in "
                     "the second half", [](const Child& c) { return c.start >= 600; });

    spec.durations = sieve({60, 120, 180, 240});
    ChildType lengthy{"s1"};
    lengthy.durationEnvelope = "2";
    spec.layers = {{lengthy}};
    expectEveryChild(compose(spec, "Duration Envelope"),
                     "with a Duration Envelope that is 0 in the first half, every child should last 180 "
                     "or 240 EDU", [](const Child& c) { return c.duration >= 180; });
}

// ---------------------------------------------------------------------------
// When children don't fit

// Four children only fit if none gets the long duration. cmod must start over
// when one does, and keep nothing from the failed try: the weight is read
// again for a new first child, which has no child before it.
void testRetriesUntilTheChildrenFit()
{
    DiscreteSpec spec;
    spec.copies = 40;
    spec.children = "4";
    spec.lengthEDU = 240;
    spec.attacks = sieve(every(60, 4));
    spec.durations = sieve({60, 120}, {9, 1});
    spec.layers[0][0].weight = "1 - <Fun><Name>PREVIOUS_CHILD_END_TIME</Name></Fun>";
    for (const bool bottom : {false, true}) {
        const std::string what = bottom ? "sounds" : "events";
        spec.bottom = bottom;
        const CmodRun run = runCmod(spec);
        for (const Children& children : childrenOf(spec, run, what)) {
            std::vector<int> starts;
            for (const Child& c : children)
                starts.push_back(c.start);
            if (starts != every(60, 4)) {
                expect(false, what + ": the children should fill 0-240, got " + text(children));
                break;
            }
        }
        expect(run.output.find("Retrying Discrete generation") != std::string::npos,
               what + ": this test needs at least one retry, but there was none");
        // What cmod really builds: one sound per child.
        std::size_t sounds = 0;
        for (auto at = run.particel.find("+-Sound"); at != std::string::npos;
             at = run.particel.find("+-Sound", at + 1))
            ++sounds;
        expect(sounds == 160, what + ": expected 40 x 4 sounds, the report has "
                                  + std::to_string(sounds));
    }
}

// Five children can't fit in four places. cmod gives up with an error that
// names the event and how far it got.
void testTooManyChildrenAreReported()
{
    DiscreteSpec spec;
    spec.copies = 1;
    spec.children = "5";
    spec.attacks = sieve(every(60, 4));
    spec.durations = sieve({60});
    expectProjectError(spec, {"Discrete", "'Parent'", "child 5 of 5", "Number of Children"},
                       "5 children in 4 places");
    spec.bottom = true;
    expectProjectError(spec, {"Discrete", "'sParent'", "child 5 of 5"}, "5 sounds in 4 places");

    // Longer than the event, so not even one fits.
    spec.bottom = false;
    spec.children = "1";
    spec.lengthEDU = 120;
    spec.durations = sieve({180});
    expectProjectError(spec, {"Discrete", "child 1 of 1", "Duration Sieve"}, "too long a duration");
}

// Settings that can't work are project errors that name what's wrong.
void testWrongSettingsAreReported()
{
    DiscreteSpec good;
    good.copies = 1;
    good.attacks = sieve(every(60, 4));
    good.durations = sieve({60});

    DiscreteSpec spec = good;
    spec.layers = {{{"s1", "-1"}, {"s2", "3"}}};
    expectProjectError(spec, {"'Parent'", "Weight", "negative"}, "Weights -1 and 3");
    spec.layers = {{{"s1", "0"}, {"s2", "0"}}};
    expectProjectError(spec, {"'Parent'", "weight"}, "only Weights of 0");
    ChildType never{"s1"};
    never.attackEnvelope = "3";
    spec.layers = {{never}};
    expectProjectError(spec, {"'Parent'", "envelopes"}, "Attack Envelope that is always 0");

    spec = good;
    spec.attacks = "";
    expectProjectError(spec, {"'Parent'", "Attack Sieve"}, "no Attack Sieve");
    spec = good;
    spec.durations = "";
    expectProjectError(spec, {"'Parent'", "Duration Sieve"}, "no Duration Sieve");
    spec = good;
    spec.attacks = sieve({200000}); // above the sieve's High Bound
    expectProjectError(spec, {"'Parent'", "Attack Sieve"}, "Attack Sieve without values");
}

// ---------------------------------------------------------------------------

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
    if (currentTestFailures == 0)
        std::cerr << "OK   " << name << '\n';
    else
        failedTests.push_back(name);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "usage: CmodDiscreteTests <cmod>\n";
        return 2;
    }
    cmodProgram = fs::absolute(argv[1]);

    std::vector<std::string> failedTests;
    runTest("testTutorialExample", testTutorialExample, failedTests);
    runTest("testPreviousChildEndTime", testPreviousChildEndTime, failedTests);
    runTest("testChildrenUseTheSieves", testChildrenUseTheSieves, failedTests);
    runTest("testOneLayerNeverOverlaps", testOneLayerNeverOverlaps, failedTests);
    runTest("testLayersMayOverlap", testLayersMayOverlap, failedTests);
    runTest("testMaxChildDuration", testMaxChildDuration, failedTests);
    runTest("testWeightsShareTheChildren", testWeightsShareTheChildren, failedTests);
    runTest("testRareTypeIsNotRepeated", testRareTypeIsNotRepeated, failedTests);
    runTest("testUnevenSharesStillFillTheEvent", testUnevenSharesStillFillTheEvent, failedTests);
    runTest("testSieveWeights", testSieveWeights, failedTests);
    runTest("testEnvelopesChooseStartsAndDurations", testEnvelopesChooseStartsAndDurations, failedTests);
    runTest("testRetriesUntilTheChildrenFit", testRetriesUntilTheChildrenFit, failedTests);
    runTest("testTooManyChildrenAreReported", testTooManyChildrenAreReported, failedTests);
    runTest("testWrongSettingsAreReported", testWrongSettingsAreReported, failedTests);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " CMOD Discrete test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }
    std::cerr << "\nAll CMOD Discrete tests passed\n";
    return 0;
}
