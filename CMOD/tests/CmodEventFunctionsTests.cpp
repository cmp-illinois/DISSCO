// Tests for the CMOD functions that read from the event being built:
// CURRENT_CHILD_NUM, CURRENT_TYPE, CURRENT_LAYER, PREVIOUS_CHILD_END_TIME,
// AVAILABLE_EDU, CURRENT_PARTIAL_NUM, and GetPattern (which remembers its
// place between children), plus how Sweep reads its Start Time and the rule
// that a Start Time can't use the child's type. -- Tony Chai, 2026
//
// Also checks that a note Bottom ("n...") ignores its unused modifier
// settings, which LASSIE hides, and which score marks its notes print:
// those checked on the Note object and those its mark table draws.
//
// Usage (ctest passes this): CmodEventFunctionsTests <cmod>
//
// These functions only have a value while a piece is being composed, so each
// test writes a small project that uses one of them in a child's Start Time,
// Type, Duration, frequency or partial deviation, runs the real cmod program
// on it, and checks the numbers cmod reports in the project's .particel file
// (the start, duration and name of every child, and the frequencies of every
// sound). Sound synthesis is turned off to keep the runs fast; the particel
// is written either way. Score tests read the LilyPond file cmod writes; a
// stand-in "lilypond" that only fails is put first on PATH, so the tests
// don't depend on LilyPond being installed.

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
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <NotationMarks.hpp>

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
// checks depend on this one (e.g. cmod failed, so there's no particel).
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

// <Fun><Name>name</Name><Tag>value</Tag>...</Fun>, as LASSIE writes it.
std::string fun(const std::string& name,
                const std::vector<std::pair<std::string, std::string>>& fields = {})
{
    std::string xml = "<Fun><Name>" + name + "</Name>";
    for (const auto& [tag, value] : fields)
        xml += "<" + tag + ">" + value + "</" + tag + ">";
    return xml + "</Fun>";
}

const std::string childNum = fun("CURRENT_CHILD_NUM");

// One choice in a parent's Layers list. Its position across all layers
// (counting from 0) is the number the parent's Type field picks it with.
struct Choice {
    std::string name;
    int eventType; // 1 High, 2 Mid, 3 Low, 4 Bottom
};

// A Top/High/Mid/Low/Bottom event and how it builds its children.
// Units: 0 = fraction of the parent, 1 = EDU, 2 = seconds.
struct EventSpec {
    int eventType = 0;
    std::string name = "0";
    std::string children = "1";       // Number of Children to Create
    std::string method = "0";         // 0 Continuum, 1 Sweep, 2 Discrete
    std::string start = "0";
    std::string type = "0";
    std::string duration = "1";
    std::string startUnit = "2";
    std::string durationUnit = "2";
    std::vector<std::vector<Choice>> layers;
    std::string frequency = "440";    // Bottom only, in Hz
    std::string samplingScope = "per-sound"; // Bottom only: Modifier Usage
    std::string notationMarks;        // Bottom only: <NotationMarks> XML, if any
};

std::string eventXml(const EventSpec& event)
{
    std::string layers;
    for (const auto& layer : event.layers) {
        layers += "<Layer><ByLayer/><DiscretePackages>";
        for (const Choice& choice : layer) {
            layers += "<Package><EventName>" + choice.name + "</EventName><EventType>"
                + std::to_string(choice.eventType) + "</EventType><Weight>1</Weight>"
                "<AttackEnvelope/><AttackEnvelopeScale>1</AttackEnvelopeScale>"
                "<DurationEnvelope/><DurationEnvelopeScale>1</DurationEnvelopeScale></Package>";
        }
        layers += "</DiscretePackages></Layer>";
    }

    std::string xml = "<Event orderInPalette=\"\"><EventType>" + std::to_string(event.eventType)
        + "</EventType><Name>" + event.name + "</Name>"
        "<MaxChildDuration>1000</MaxChildDuration><EDUPerBeat>60</EDUPerBeat>"
        "<TimeSignature><Entry1>4</Entry1><Entry2>4</Entry2></TimeSignature>"
        "<Tempo><MethodFlag>0</MethodFlag><Prefix>0</Prefix><NoteValue>2</NoteValue>"
        "<FractionEntry1/><FractionEntry2/><ValueEntry>60</ValueEntry></Tempo>"
        "<NumberOfChildren><MethodFlag>0</MethodFlag><Entry1>" + event.children
        + "</Entry1><Entry2/><Entry3/></NumberOfChildren>"
        "<ChildEventDefinition><Entry1>" + event.start + "</Entry1><Entry2>" + event.type
        + "</Entry2><Entry3>" + event.duration + "</Entry3><AttackSieve/><DurationSieve/>"
        "<DefinitionFlag>" + event.method + "</DefinitionFlag><StartTypeFlag>" + event.startUnit
        + "</StartTypeFlag><DurationTypeFlag>" + event.durationUnit + "</DurationTypeFlag>"
        "</ChildEventDefinition><Layers>" + layers + "</Layers>"
        "<Spatialization/><Reverb/><Filter/>";
    if (event.eventType == 4) {
        xml += "<ExtraInfo><FrequencyInfo><FrequencyFlag>2</FrequencyFlag>"
               "<FrequencyContinuumFlag>0</FrequencyContinuumFlag><FrequencyEntry1>"
            + event.frequency + "</FrequencyEntry1><FrequencyEntry2/></FrequencyInfo>"
               "<Loudness>45</Loudness><Phase>0</Phase><Spatialization>"
            + fun("SPA", {{"Method", "STEREO"}, {"Apply", "SOUND"},
                          {"Channels", "<Partials><P>" + fun("EnvLib", {{"Env", "2"}, {"Scale", "0.5"}})
                                           + "</P></Partials>"}})
            + "</Spatialization><Reverb/><Filter/>"
               "<ModifierUsage samplingScope=\""
            + event.samplingScope + "\" version=\"1\"/><Modifiers/>" + event.notationMarks
            + "</ExtraInfo>";
    } else {
        xml += "<Modifiers/>";
    }
    return xml + "</Event>";
}

// A Bottom event that makes `sounds` sounds, each lasting the whole Bottom,
// all using the spectrum "sp1".
EventSpec soundEvent(const std::string& name, const std::string& sounds = "1",
                     const std::string& frequency = "440")
{
    EventSpec bottom;
    bottom.eventType = 4;
    bottom.name = name;
    bottom.children = sounds;
    bottom.startUnit = "0";
    bottom.durationUnit = "0";
    bottom.layers = {{{"sp1", 5}}};
    bottom.frequency = frequency;
    return bottom;
}

// The spectrum "sp1": `partials` partials, each with the same loudness
// envelope, and the given partial Deviation.
std::string spectrumXml(int partials, const std::string& deviation)
{
    std::string spectrum;
    for (int i = 0; i < partials; ++i)
        spectrum += "<Partial>" + fun("EnvLib", {{"Env", "1"}, {"Scale", "1"}}) + "</Partial>";
    return "<Event orderInPalette=\"0\"><EventType>5</EventType><Name>sp1</Name>"
           "<NumberOfPartials>" + std::to_string(partials) + "</NumberOfPartials>"
           "<Deviation>" + deviation + "</Deviation><GenerateSpectrum/>"
           "<Spectrum>" + spectrum + "</Spectrum></Event>";
}

// A Note object, which a note Bottom ("n...") builds instead of a sound,
// with the score marks checked on it.
std::string noteXml(const std::string& name, const std::vector<std::string>& marks = {})
{
    std::string modifiers;
    for (const std::string& mark : marks)
        modifiers += "<Modifier>" + mark + "</Modifier>";
    return "<Event orderInPalette=\"0\"><EventType>12</EventType><Name>" + name
        + "</Name><NoteInfo><Staffs>0</Staffs><Modifiers>" + modifiers
        + "</Modifiers></NoteInfo></Event>";
}

// A 30-second piece (1800 EDU: 60 BPM, 60 EDU per beat) whose top event is
// named "0", with synthesis off and the particel on. `objects` is added after
// the spectrum "sp1" (e.g. Note objects).
// With score, the score is printed too (cmod writes event_functions.ly).
std::string projectXml(const std::vector<EventSpec>& events, int partials = 1,
                       const std::string& deviation = "0",
                       const std::string& objects = "", bool score = false)
{
    std::string xml =
        "<?xml version='1.0' encoding='UTF-8'?><ProjectRoot><ProjectConfiguration>"
        "<Title>event_functions</Title><FileFlag>THMLBsnv</FileFlag><TopEvent>0</TopEvent>"
        "<PieceStartTime>0</PieceStartTime><Duration>30</Duration><Synthesis>False</Synthesis>"
        "<Score>" + std::string(score ? "True" : "False") + "</Score>"
        "<GrandStaff>False</GrandStaff><NumberOfStaff>1</NumberOfStaff>"
        "<NumberOfChannels>2</NumberOfChannels><SampleRate>44100</SampleRate>"
        "<SampleSize>24</SampleSize><NumberOfThreads>1</NumberOfThreads>"
        "<OutputParticel>True</OutputParticel><Seed>event-functions</Seed>"
        "</ProjectConfiguration>"
        "<EnvelopeLibrary>\n2\nEnvelope 1\n3\n"
        "0.000     0.000     LINEAR              FLEXIBLE    0.500\n"
        "0.500     1.000     LINEAR              FLEXIBLE    0.500\n"
        "1.000     0.000\n"
        "Envelope 2\n2\n"
        "0.000     1.000     LINEAR              FLEXIBLE    1.000\n"
        "1.000     1.000\n</EnvelopeLibrary><MarkovModelLibrary>\n0\n</MarkovModelLibrary><Events>";
    for (const EventSpec& event : events)
        xml += eventXml(event);
    return xml + spectrumXml(partials, deviation) + objects + "</Events></ProjectRoot>";
}

// ---------------------------------------------------------------------------
// Reading cmod's report (.particel)

// One section of the particel, e.g. an event, a "Continuum" step that placed
// a child, or a "Sound". Lines look like:
//   +-Name             starts a section inside the current one
//   | . Key: Value     a property of the current section
//   | End Name         ends the current section
struct ReportNode {
    std::string name;
    std::vector<std::pair<std::string, std::string>> properties;
    std::vector<ReportNode> sections;

    // The property's value ("" if missing), including units, e.g. "2.00 sec.".
    std::string property(const std::string& key) const
    {
        for (const auto& [k, v] : properties)
            if (k == key)
                return v;
        return "";
    }

    const ReportNode* section(const std::string& sectionName) const
    {
        for (const ReportNode& s : sections)
            if (s.name == sectionName)
                return &s;
        return nullptr;
    }
};

ReportNode parseParticel(const std::string& text)
{
    ReportNode root;
    std::vector<ReportNode*> open; // the sections we're inside, innermost last
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        std::size_t pos = 0;
        bool startsSection = false;
        while (line.compare(pos, 2, "| ") == 0 || line.compare(pos, 2, "+-") == 0) {
            startsSection = line.compare(pos, 2, "+-") == 0;
            pos += 2;
        }
        const std::string content = line.substr(pos);
        if (content.empty())
            continue;
        if (startsSection || open.empty()) {
            ReportNode& parent = open.empty() ? root : *open.back();
            parent.sections.push_back(ReportNode{content, {}, {}});
            open.push_back(&parent.sections.back());
        } else if (content.rfind(". ", 0) == 0) {
            const std::size_t colon = content.find(": ");
            if (colon != std::string::npos)
                open.back()->properties.emplace_back(content.substr(2, colon - 2),
                                                     content.substr(colon + 2));
        } else if (content.rfind("End ", 0) == 0) {
            open.pop_back();
        }
    }
    return root;
}

// Every section named `name`, anywhere in the report, in order.
void findAll(const ReportNode& node, const std::string& name,
             std::vector<const ReportNode*>& found)
{
    for (const ReportNode& s : node.sections) {
        if (s.name == name)
            found.push_back(&s);
        findAll(s, name, found);
    }
}

std::vector<const ReportNode*> findAll(const ReportNode& report, const std::string& name)
{
    std::vector<const ReportNode*> found;
    findAll(report, name, found);
    return found;
}

// The number at the start of a value like "2.00 sec." (NaN if none).
double number(const std::string& value)
{
    try {
        return std::stod(value);
    } catch (const std::exception&) {
        return std::nan("");
    }
}

// How a parent placed one child, as reported in its Continuum/Sweep section.
struct Placement {
    std::string name;
    double start = 0;            // as entered, in the parent's Start Time unit
    double duration = 0;         // as entered, in the parent's Duration unit
    double startSeconds = 0;
    double durationSeconds = 0;
    std::string startEDU;        // e.g. "450", or "indeterminate"
    std::string durationEDU;
};

std::vector<Placement> placements(const ReportNode& parent)
{
    std::vector<Placement> result;
    for (const ReportNode& step : parent.sections) {
        if (step.name != "Continuum" && step.name != "Sweep" && step.name != "Discrete")
            continue;
        Placement p;
        p.name = step.property("Name");
        if (const ReportNode* entered = step.section("Parameters")) {
            p.start = number(entered->property("Start"));
            p.duration = number(entered->property("Duration"));
        }
        if (const ReportNode* seconds = step.section("Seconds")) {
            p.startSeconds = number(seconds->property("Start"));
            p.durationSeconds = number(seconds->property("Duration"));
        }
        if (const ReportNode* edu = step.section("EDU")) {
            p.startEDU = edu->property("Start");
            p.durationEDU = edu->property("Duration");
        }
        result.push_back(p);
    }
    return result;
}

std::string listText(const std::vector<double>& values)
{
    std::ostringstream out;
    out << '{';
    for (std::size_t i = 0; i < values.size(); ++i)
        out << (i ? ", " : "") << values[i];
    return out.str() + '}';
}

std::string listText(const std::vector<std::string>& values)
{
    std::string out = "{";
    for (std::size_t i = 0; i < values.size(); ++i)
        out += (i ? ", " : "") + values[i];
    return out + "}";
}

// Checks a list of reported numbers against what's expected. The particel
// rounds to 2 decimals, so values only need to agree to within 0.005.
void expectValues(const std::vector<double>& actual, const std::vector<double>& expected,
                  const std::string& what)
{
    bool same = actual.size() == expected.size();
    for (std::size_t i = 0; same && i < actual.size(); ++i)
        same = std::abs(actual[i] - expected[i]) < 0.006;
    expect(same, what + ": expected " + listText(expected) + ", got " + listText(actual));
}

template <typename Field>
std::vector<double> column(const std::vector<Placement>& list, Field field)
{
    std::vector<double> values;
    for (const Placement& p : list)
        values.push_back(p.*field);
    return values;
}

std::vector<std::string> names(const std::vector<Placement>& list)
{
    std::vector<std::string> values;
    for (const Placement& p : list)
        values.push_back(p.name);
    return values;
}

// ---------------------------------------------------------------------------
// Running cmod

// A fresh, empty folder under the system temp directory.
fs::path freshFolder(const std::string& label)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path folder = fs::temp_directory_path()
        / ("dissco-cmod-event-test-" + label + "-" + std::to_string(stamp));
    fs::remove_all(folder);
    fs::create_directories(folder);
    return folder;
}

struct CmodRun {
    int exitCode = -1;
    std::string output;     // everything cmod printed
    std::string particel;   // empty if cmod wrote none
    std::string score;      // the LilyPond file; empty if cmod wrote none
};

// Writes the project into a fresh folder, runs cmod on it there (the way
// LASSIE does), and returns what it printed and wrote.
CmodRun runCmod(const std::string& project)
{
    std::string label;
    for (char c : currentTest)
        label += std::isalnum(static_cast<unsigned char>(c)) ? c : '-';
    const fs::path folder = freshFolder(label);
    const fs::path projectFile = folder / "event_functions.dissco";
    std::ofstream(projectFile, std::ios::binary) << project;
    const fs::path log = folder / "cmod-output.log";

    const fs::path previous = fs::current_path();
    fs::current_path(folder);
    // Bug fix: cmod asks "how many times you want to run" and waits for the
    // keyboard. Run from a terminal, ctest passed the keyboard through, so cmod
    // waited until the 120 s timeout. It now gets an empty input, answers
    // nothing, and runs once, as it does on GitHub. -- Tony Chai, 2026
#ifdef _WIN32
    const std::string noInput = " < NUL";
#else
    const std::string noInput = " < /dev/null";
#endif
    std::string command = "\"" + cmodProgram.string() + "\" \"" + projectFile.string()
        + "\" > \"" + log.string() + "\" 2>&1" + noInput;
#ifdef __linux__
    // A wrong number can make cmod write a score of many gigabytes. With a
    // limit of 4 GB it stops with an error, and the test says what failed;
    // without one the whole CI machine ran out of memory.
    command = "ulimit -v 4000000; " + command;
#endif
    CmodRun run;
#ifdef _WIN32
    command = "\"" + command + "\""; // cmd.exe strips one outer pair of quotes
    run.exitCode = std::system(command.c_str());
#else
    const int status = std::system(command.c_str());
    run.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    fs::current_path(previous);

    run.output = readFile(log);
    const fs::path particel = folder / "event_functions.particel";
    if (fs::exists(particel))
        run.particel = readFile(particel);
    const fs::path score = folder / "event_functions.ly";
    if (fs::exists(score))
        run.score = readFile(score);
    fs::remove_all(folder);
    return run;
}

// Composes a project with the score on and returns what cmod printed and
// wrote. The stand-in lilypond always fails, so cmod is expected to stop
// with that error right after writing the LilyPond file; anything else
// stops the test.
CmodRun composeScore(const std::string& project)
{
    CmodRun run = runCmod(project);
    if (run.score.empty() || run.output.find("LilyPond failed") == std::string::npos) {
        std::string output = run.output;
        if (output.size() > 1500)
            output = "..." + output.substr(output.size() - 1500);
        require(false, "cmod wrote no score (exit code " + std::to_string(run.exitCode)
                           + "). Its output ended with:\n" + output);
    }
    require(!run.particel.empty(), "cmod wrote no particel");
    return run;
}

// How many times `text` contains `part`.
int occurrences(const std::string& text, const std::string& part)
{
    int count = 0;
    for (std::size_t pos = text.find(part); pos != std::string::npos;
         pos = text.find(part, pos + part.size()))
        ++count;
    return count;
}

// Puts a "lilypond" that only exits with an error first on PATH. Returns
// its folder, for removing after the tests.
fs::path useFailingLilyPond()
{
    const fs::path folder = freshFolder("fake-lilypond");
#ifdef _WIN32
    std::ofstream(folder / "lilypond.cmd") << "@exit /b 1\r\n";
    const char* previous = std::getenv("PATH");
    const std::string path = folder.string() + ";" + (previous ? previous : "");
    _putenv_s("PATH", path.c_str());
#else
    const fs::path script = folder / "lilypond";
    std::ofstream(script) << "#!/bin/sh\nexit 1\n";
    fs::permissions(script, fs::perms::owner_all);
    const char* previous = std::getenv("PATH");
    const std::string path = folder.string() + ":" + (previous ? previous : "");
    setenv("PATH", path.c_str(), 1);
#endif
    return folder;
}

// Composes the project and returns the parsed particel. Stops the test if
// cmod fails or writes no particel.
ReportNode compose(const std::string& project)
{
    const CmodRun run = runCmod(project);
    if (run.exitCode != 0) {
        std::string output = run.output;
        if (output.size() > 1500)
            output = "..." + output.substr(output.size() - 1500);
        require(false, "cmod exited with code " + std::to_string(run.exitCode)
                           + ". Its output ended with:\n" + output);
    }
    require(!run.particel.empty(), "cmod wrote no particel");
    return parseParticel(run.particel);
}

// Checks that cmod refuses the project and that its output says `message`.
void expectCmodError(const std::string& project, const std::string& message,
                     const std::string& what)
{
    const CmodRun run = runCmod(project);
    std::string output = run.output;
    if (output.size() > 600)
        output = "..." + output.substr(output.size() - 600);
    expect(run.exitCode != 0 && run.output.find(message) != std::string::npos,
           what + ": expected cmod to stop with \"" + message + "\", but it exited with code "
               + std::to_string(run.exitCode) + " and printed:\n" + output);
}

// The children placed by the first event named `name`. Stops the test if
// that event isn't in the report.
std::vector<Placement> placementsOf(const ReportNode& report, const std::string& name)
{
    const auto events = findAll(report, name);
    require(!events.empty(), "event '" + name + "' isn't in the particel");
    return placements(*events.front());
}

// ---------------------------------------------------------------------------
// Tests

// CURRENT_CHILD_NUM is the number of the child being built: 0, 1, 2, ...
void testCurrentChildNum()
{
    // In a parent's Start Time: children start at 0, 2, 4, 6 seconds.
    EventSpec top;
    top.children = "4";
    top.start = childNum + " * 2";
    top.layers = {{{"s1", 4}}};
    const auto placed = placementsOf(compose(projectXml({top, soundEvent("s1")})), "0");
    expectValues(column(placed, &Placement::startSeconds), {0, 2, 4, 6},
                 "Start Time = CURRENT_CHILD_NUM * 2, child starts in seconds");

    // In a Bottom's frequency, it counts the sounds that Bottom makes.
    EventSpec one;
    one.layers = {{{"s1", 4}}};
    const ReportNode report =
        compose(projectXml({one, soundEvent("s1", "3", "440 + 10 * " + childNum)}));
    std::vector<double> frequencies;
    for (const ReportNode* sound : findAll(report, "Sound"))
        frequencies.push_back(number(sound->property("Base Frequency")));
    expectValues(frequencies, {440, 450, 460},
                 "Bottom frequency = 440 + 10 * CURRENT_CHILD_NUM, base frequencies of its 3 sounds");
}

// CURRENT_TYPE is the Type just chosen for the child being built, so a
// Duration can depend on which event was picked.
void testCurrentType()
{
    EventSpec top;
    top.children = "4";
    top.type = fun("Select", {{"List", "0, 1, 1, 0"}, {"Index", childNum}});
    top.duration = fun("CURRENT_TYPE") + " + 1";
    top.layers = {{{"sA", 4}, {"sB", 4}}};
    const auto placed =
        placementsOf(compose(projectXml({top, soundEvent("sA"), soundEvent("sB")})), "0");
    expect(names(placed) == std::vector<std::string>{"sA", "sB", "sB", "sA"},
           "Type = Select 0, 1, 1, 0: expected children {sA, sB, sB, sA}, got "
               + listText(names(placed)));
    expectValues(column(placed, &Placement::durationSeconds), {1, 2, 2, 1},
                 "Duration = CURRENT_TYPE + 1, child durations in seconds");
}

// CURRENT_LAYER is the layer (0, 1, ...) holding the child just chosen.
void testCurrentLayer()
{
    EventSpec top;
    top.children = "3";
    top.type = childNum;
    top.duration = fun("CURRENT_LAYER") + " + 1";
    top.layers = {{{"sA", 4}}, {{"sB", 4}, {"sC", 4}}};
    const auto placed = placementsOf(
        compose(projectXml({top, soundEvent("sA"), soundEvent("sB"), soundEvent("sC")})), "0");
    expect(names(placed) == std::vector<std::string>{"sA", "sB", "sC"},
           "Type = CURRENT_CHILD_NUM over layers {sA} {sB, sC}: expected children {sA, sB, sC}, got "
               + listText(names(placed)));
    expectValues(column(placed, &Placement::durationSeconds), {1, 2, 2},
                 "Duration = CURRENT_LAYER + 1 with sA in layer 0 and sB, sC in layer 1");
}

// PREVIOUS_CHILD_END_TIME is where the previous child ended (0 for the
// first one), so using it as the Start Time puts children back to back. It
// used to be called PREVIOUS_CHILD_DURATION, and that name still works.
void testPreviousChildEndTime()
{
    // Continuum reads it from the Start Time field.
    EventSpec top;
    top.children = "4";
    top.start = fun("PREVIOUS_CHILD_END_TIME");
    top.duration = childNum + " + 1";
    top.layers = {{{"s1", 4}}};
    auto placed = placementsOf(compose(projectXml({top, soundEvent("s1")})), "0");
    expectValues(column(placed, &Placement::startSeconds), {0, 1, 3, 6},
                 "Continuum, Start Time = PREVIOUS_CHILD_END_TIME, durations 1-4: child starts");

    // Sweep, the way the tutorial sets it up, gives the same placement.
    top.method = "1";
    placed = placementsOf(compose(projectXml({top, soundEvent("s1")})), "0");
    expectValues(column(placed, &Placement::startSeconds), {0, 1, 3, 6},
                 "Sweep, Start Time = PREVIOUS_CHILD_END_TIME, durations 1-4: child starts");
    expectValues(column(placed, &Placement::durationSeconds), {1, 2, 3, 4},
                 "Sweep, durations 1-4: child durations");

    // Older projects that say PREVIOUS_CHILD_DURATION compose the same.
    top.method = "0";
    top.start = fun("PREVIOUS_CHILD_DURATION");
    placed = placementsOf(compose(projectXml({top, soundEvent("s1")})), "0");
    expectValues(column(placed, &Placement::startSeconds), {0, 1, 3, 6},
                 "Continuum, Start Time = old name PREVIOUS_CHILD_DURATION: child starts");
}

// The child's type is chosen after its start time, so a Start Time can't use
// CURRENT_TYPE or CURRENT_LAYER (Prof. Tipei: the start time must not depend
// on the type). cmod stops with an error instead of quietly using the
// previous child's type.
void testNoTypeInStartTime()
{
    EventSpec top;
    top.children = "2";
    top.layers = {{{"sA", 4}}, {{"sB", 4}}};
    const auto project = [&] {
        return projectXml({top, soundEvent("sA"), soundEvent("sB")});
    };

    top.start = fun("CURRENT_TYPE") + " * 10";
    expectCmodError(project(), "CURRENT_TYPE can't be used in a child Start Time",
                    "Continuum, Start Time = CURRENT_TYPE * 10");

    top.start = fun("CURRENT_LAYER") + " * 10";
    expectCmodError(project(), "CURRENT_LAYER can't be used in a child Start Time",
                    "Continuum, Start Time = CURRENT_LAYER * 10");

    // Also when it's inside another function.
    top.start = fun("Select", {{"List", "0, 5"}, {"Index", fun("CURRENT_TYPE")}});
    expectCmodError(project(), "CURRENT_TYPE can't be used in a child Start Time",
                    "Continuum, Start Time = Select(0, 5) by CURRENT_TYPE");

    top.method = "1";
    top.start = fun("CURRENT_TYPE");
    expectCmodError(project(), "CURRENT_TYPE can't be used in a child Start Time",
                    "Sweep, Start Time = CURRENT_TYPE");

    // Type and Duration can still use them.
    top.method = "0";
    top.start = childNum + " * 10";
    top.type = childNum;
    top.duration = fun("CURRENT_LAYER") + " + " + fun("CURRENT_TYPE") + " + 1";
    const auto placed = placementsOf(compose(project()), "0");
    expectValues(column(placed, &Placement::durationSeconds), {1, 3},
                 "Duration = CURRENT_LAYER + CURRENT_TYPE + 1 still works");
}

// Sweep reads its Start Time field (Prof. Tipei: any number or function).
// It's when the child starts; a start before the previous child's end is
// moved to that end, so Sweep children never overlap.
void testSweepStartTime()
{
    EventSpec top;
    top.method = "1";
    top.children = "3";
    top.duration = "1";
    top.layers = {{{"s1", 4}}};
    const auto starts = [&] {
        return column(placementsOf(compose(projectXml({top, soundEvent("s1")})), "0"),
                      &Placement::startSeconds);
    };

    top.start = "0";
    expectValues(starts(), {0, 1, 2}, "Sweep, Start Time = 0: back to back");

    top.start = "5";
    expectValues(starts(), {5, 6, 7},
                 "Sweep, Start Time = 5: first child at 5, the rest moved to the previous end");

    top.start = fun("PREVIOUS_CHILD_END_TIME") + " + 2";
    expectValues(starts(), {2, 5, 8}, "Sweep, Start Time = PREVIOUS_CHILD_END_TIME + 2: 2 s rests");

    top.start = fun("Select", {{"List", "0, 4, 4.5"}, {"Index", childNum}});
    expectValues(starts(), {0, 4, 5},
                 "Sweep, Start Time = Select 0, 4, 4.5: 4.5 overlaps the child ending at 5");

    // A random start lands somewhere inside its range, never overlapping.
    top.start = fun("PREVIOUS_CHILD_END_TIME") + " + "
        + fun("Random", {{"Low", "1"}, {"High", "2"}});
    const auto randomStarts = starts();
    require(randomStarts.size() == 3, "Sweep with a Random start: expected 3 children");
    double previousEnd = 0;
    for (double start : randomStarts) {
        expect(start >= previousEnd + 1 - 1e-4 && start <= previousEnd + 2 + 1e-4,
               "Sweep, Start Time = PREVIOUS_CHILD_END_TIME + Random(1, 2): start "
                   + std::to_string(start) + " should be 1-2 s after " + std::to_string(previousEnd));
        previousEnd = start + 1;
    }

    // In EDU (60 EDU per second here): starts 60, 180 and 300 EDU.
    top.startUnit = "1";
    top.durationUnit = "1";
    top.duration = "60";
    top.start = fun("PREVIOUS_CHILD_END_TIME") + " + 60";
    const auto inEDU = placementsOf(compose(projectXml({top, soundEvent("s1")})), "0");
    expectValues(column(inEDU, &Placement::startSeconds), {1, 3, 5},
                 "Sweep in EDU, Start Time = PREVIOUS_CHILD_END_TIME + 60: starts in seconds");
    std::vector<std::string> startEDUs;
    for (const Placement& p : inEDU)
        startEDUs.push_back(p.startEDU);
    expect(startEDUs == std::vector<std::string>{"60 EDU", "180 EDU", "300 EDU"},
           "Sweep in EDU: expected start EDUs {60, 180, 300}, got " + listText(startEDUs));

    // Start in seconds, durations as a fraction of the 30 s parent (0.1 = 3 s).
    top.startUnit = "2";
    top.durationUnit = "0";
    top.duration = "0.1";
    top.start = "5";
    expectValues(starts(), {5, 8, 11},
                 "Sweep, Start Time = 5 s with durations 0.1 of 30 s: starts");
}

// A parent can have a length of exactly 0, for example when its Duration comes
// from a list with a 0 in it. Its children sit at its start, so the Checkpoint
// (where a child starts, from 0 to 1 within the parent) is 0. It used to be
// 0/0, which the particel printed as "nan", and which a Sweep passed on to
// envelope functions in the child's fields.
void testZeroLengthParent()
{
    EventSpec top;
    top.duration = "0";
    top.layers = {{{"L1", 3}}};

    // An envelope that starts at 2 and ends at 6, read at the checkpoint.
    const std::string ramp = fun("MakeEnvelope", {{"Xs", "<X>0</X><X>1</X>"},
                                                  {"Ys", "<Y>2</Y><Y>6</Y>"},
                                                  {"Types", "<T>LINEAR</T>"},
                                                  {"Pros", "<P>FLEXIBLE</P>"},
                                                  {"Scale", "1"}});
    EventSpec low;
    low.eventType = 3;
    low.name = "L1";
    low.layers = {{{"s1", 4}}};

    for (const std::string method : {"0", "1"}) {
        const std::string section = method == "0" ? "Continuum" : "Sweep";
        low.method = method;
        low.duration = method == "0" ? "1" : ramp;
        const ReportNode report = compose(projectXml({top, low, soundEvent("s1")}));

        const auto parents = findAll(report, "L1");
        require(!parents.empty(), section + ": the zero-length parent isn't in the particel");
        const ReportNode* step = parents.front()->section(section);
        require(step != nullptr, section + ": the zero-length parent placed no child");
        expect(step->property("Checkpoint") == "0.00 of parent",
               section + " in a zero-length parent: expected Checkpoint \"0.00 of parent\", got \""
                   + step->property("Checkpoint") + "\"");
        if (method == "1")
            expectValues(column(placementsOf(report, "L1"), &Placement::durationSeconds), {2},
                         "Sweep in a zero-length parent, Duration = envelope from 2 to 6");
    }
}

// AVAILABLE_EDU is the parent's length in EDU (here 30 s = 1800 EDU).
void testAvailableEdu()
{
    EventSpec top;
    top.children = "4";
    top.start = childNum + " * " + fun("AVAILABLE_EDU") + " / 4";
    top.duration = fun("AVAILABLE_EDU") + " / 4";
    top.startUnit = "1";
    top.durationUnit = "1";
    top.layers = {{{"s1", 4}}};
    const auto placed = placementsOf(compose(projectXml({top, soundEvent("s1")})), "0");
    expectValues(column(placed, &Placement::start), {0, 450, 900, 1350},
                 "Start Time = CURRENT_CHILD_NUM * AVAILABLE_EDU / 4, in EDU");
    expectValues(column(placed, &Placement::duration), {450, 450, 450, 450},
                 "Duration = AVAILABLE_EDU / 4, in EDU");
    expectValues(column(placed, &Placement::startSeconds), {0, 7.5, 15, 22.5},
                 "quarters of a 30-second parent: child starts in seconds");
}

// The frequencies of a single 440 Hz sound's partials ("Fundamental",
// "Partial 1", ...), when the spectrum's partial Deviation is `deviation`.
std::vector<double> partialFrequencies(int partials, const std::string& deviation)
{
    EventSpec one;
    one.layers = {{{"s1", 4}}};
    const ReportNode report = compose(projectXml({one, soundEvent("s1")}, partials, deviation));
    const auto sounds = findAll(report, "Sound");
    require(sounds.size() == 1, "expected 1 sound, found " + std::to_string(sounds.size()));
    const ReportNode* section = sounds.front()->section("Partials");
    require(section != nullptr, "the sound has no Partials section");

    std::vector<double> frequencies{number(section->property("Fundamental"))};
    for (int i = 1; i < partials; ++i)
        frequencies.push_back(number(section->property("Partial " + std::to_string(i))));
    return frequencies;
}

// Checks partial `i` (of 440 Hz) moved off its harmonic by at most
// `deviation` x 440 Hz (the deviation is random, but never exactly 0).
void expectDeviated(const std::vector<double>& frequencies, int i, double deviation,
                    const std::string& what)
{
    const double harmonic = 440.0 * (i + 1);
    const double offBy = std::abs(frequencies[i] - harmonic);
    expect(offBy > 0.005 && offBy <= deviation * 440 + 0.005,
           what + ": expected Partial " + std::to_string(i) + " within "
               + std::to_string(deviation * 440) + " Hz of " + std::to_string(harmonic)
               + " but not on it, got " + std::to_string(frequencies[i]));
}

// CURRENT_PARTIAL_NUM is the partial being built (0 = fundamental). Here the
// partial Deviation is 0.1 x (partial - 1): 0 for partial 1, so it sits
// exactly on its harmonic, and 0.1, 0.2 for partials 2, 3, which move off.
void testCurrentPartialNum()
{
    const auto frequencies =
        partialFrequencies(4, fun("CURRENT_PARTIAL_NUM") + " * 0.1 - 0.1");
    require(frequencies.size() == 4, "expected 4 partials");
    expectValues({frequencies[0], frequencies[1]}, {440, 880},
                 "Deviation 0.1 x (partial - 1): Fundamental and Partial 1 in Hz");
    expectDeviated(frequencies, 2, 0.1, "Deviation 0.1 x (partial - 1)");
    expectDeviated(frequencies, 3, 0.2, "Deviation 0.1 x (partial - 1)");
}

// A comparison such as >= can sit next to a function in a field, e.g.
// (CURRENT_PARTIAL_NUM >= 2) * 0.4 (1 when true, 0 when false).
void testComparisonNextToFunction()
{
    const auto frequencies =
        partialFrequencies(4, "(" + fun("CURRENT_PARTIAL_NUM") + " >= 2) * 0.4");
    require(frequencies.size() == 4, "expected 4 partials");
    expectValues({frequencies[0], frequencies[1]}, {440, 880},
                 "Deviation (CURRENT_PARTIAL_NUM >= 2) * 0.4: Fundamental and Partial 1 in Hz");
    expectDeviated(frequencies, 2, 0.4, "Deviation (CURRENT_PARTIAL_NUM >= 2) * 0.4");
    expectDeviated(frequencies, 3, 0.4, "Deviation (CURRENT_PARTIAL_NUM >= 2) * 0.4");
}

// GetPattern remembers where it is: each child gets the next value of the
// pattern, and two different GetPatterns keep their own places.
void testGetPatternRemembers()
{
    const auto getPattern = [](const std::string& origin, const std::string& intervals) {
        return fun("GetPattern", {{"Method", "IN_ORDER"}, {"Offset", origin},
                                  {"Pattern", fun("MakePattern", {{"List", intervals}})}});
    };
    EventSpec top;
    top.children = "6";
    top.start = getPattern("0", "3");        // 0, 3, then repeats
    top.duration = getPattern("1", "1, 2");  // 1, 2, 4, then repeats
    top.layers = {{{"s1", 4}}};
    const auto placed = placementsOf(compose(projectXml({top, soundEvent("s1")})), "0");
    expectValues(column(placed, &Placement::startSeconds), {0, 3, 0, 3, 0, 3},
                 "Start Time = GetPattern from 0, intervals 3: child starts");
    expectValues(column(placed, &Placement::durationSeconds), {1, 2, 4, 1, 2, 4},
                 "Duration = GetPattern from 1, intervals 1, 2: child durations");
}

// Each parent event has its own GetPattern memory: two copies of the same
// High event both start their pattern from the beginning.
void testGetPatternPerParent()
{
    EventSpec top;
    top.children = "2";
    top.start = childNum + " * 10";
    top.duration = "10";
    top.layers = {{{"h", 1}}};

    EventSpec high;
    high.eventType = 1;
    high.name = "h";
    high.children = "3";
    high.duration = fun("GetPattern", {{"Method", "IN_ORDER"}, {"Offset", "1"},
                                       {"Pattern", fun("MakePattern", {{"List", "1, 1, 1"}})}});
    high.layers = {{{"s1", 4}}};

    const ReportNode report = compose(projectXml({top, high, soundEvent("s1")}));
    const auto highs = findAll(report, "h");
    require(highs.size() == 2, "expected 2 'h' events, found " + std::to_string(highs.size()));
    for (std::size_t i = 0; i < highs.size(); ++i)
        expectValues(column(placements(*highs[i]), &Placement::durationSeconds), {1, 2, 3},
                     "'h' number " + std::to_string(i + 1)
                         + ", Duration = GetPattern from 1, intervals 1, 1, 1: child durations");
}

// A note Bottom ("n...") builds notes, never sounds, so its modifiers have no
// effect and LASSIE hides them. CMOD must not stop on a broken modifier
// setting there, but must still stop on it in a sound Bottom.
void testNoteBottomIgnoresModifierSettings()
{
    const std::string brokenScope = "not-a-scope";
    const std::string rejected = "Invalid Modifier Usage configuration";

    EventSpec top;
    top.layers = {{{"s1", 4}}};
    EventSpec sound = soundEvent("s1");
    sound.samplingScope = brokenScope;
    expectCmodError(projectXml({top, sound}), rejected,
                    "sound Bottom with an invalid Modifier Usage sampling scope");

    top.layers = {{{"n1", 4}}};
    EventSpec note = soundEvent("n1");
    note.layers = {{{"no0", 12}}};
    note.samplingScope = brokenScope;
    const ReportNode report = compose(projectXml({top, note}, 1, "0", noteXml("no0")));
    expect(!findAll(report, "Note").empty(),
           "note Bottom with an invalid sampling scope: CMOD must still build its notes");
}

// A note Bottom whose one note uses the Note object "no0".
EventSpec noteBottom(const std::string& name)
{
    EventSpec bottom = soundEvent(name);
    bottom.layers = {{{"no0", 12}}};
    return bottom;
}

// Each Bottom prints one quarter note (60 EDU per beat, 1 second each).
EventSpec topOfNoteBottoms(const std::string& bottoms, const std::string& bottomName = "n1")
{
    EventSpec top;
    top.children = bottoms;
    top.start = childNum;
    top.layers = {{{bottomName, 4}}};
    return top;
}

// A frequency in Hz gives the note the nearest pitch: 440 Hz is A4, 57
// semitones above C0. The pitch used to come from a value that was never set.
void testNotePitchFromHertz()
{
    const CmodRun run = composeScore(projectXml({topOfNoteBottoms("8"), noteBottom("n1")}, 1,
                                                "0", noteXml("no0"), true));
    const ReportNode report = parseParticel(run.particel);
    std::vector<double> pitches;
    for (const ReportNode* note : findAll(report, "Note"))
        pitches.push_back(number(note->property("Pitch Number")));
    expectValues(pitches, std::vector<double>(8, 57), "pitch numbers of 8 notes at 440 Hz");
}

// The marks checked on a Note object are printed on every note made from
// it. A name DISSCO can't print (+8va, -8va, a typo) is left out with one
// warning per name; "null", an old checkbox meaning "no mark", is ignored.
void testNoteObjectMarks()
{
    const CmodRun run = composeScore(projectXml(
        {topOfNoteBottoms("3"), noteBottom("n1")}, 1, "0",
        noteXml("no0", {"accent", "+8va", "null", "tenuto", "-8va"}), true));
    expect(occurrences(run.score, "\\accent") == 3,
           "accent on 3 notes: expected 3 \\accent in the score, found "
               + std::to_string(occurrences(run.score, "\\accent")));
    expect(occurrences(run.score, "\\tenuto") == 3,
           "tenuto on 3 notes: expected 3 \\tenuto in the score, found "
               + std::to_string(occurrences(run.score, "\\tenuto")));
    expect(run.score.find("8va") == std::string::npos && run.score.find("null") == std::string::npos,
           "+8va, -8va and null must not reach the score");
    for (const char* mark : {"+8va", "-8va"}) {
        const std::string warning =
            std::string("score mark \"") + mark + "\" is not one DISSCO can print";
        expect(occurrences(run.output, warning) == 1,
               std::string("expected one warning about ") + mark + " for 3 notes, found "
                   + std::to_string(occurrences(run.output, warning)));
    }
    expect(run.output.find("\"null\"") == std::string::npos, "null must not be warned about");
}

// One row of a note Bottom's mark table, as LASSIE writes it. defaultOn is a
// chance ("0.5") or, when it starts with "<", a Default ON envelope.
// exceptions is the XML inside <Exceptions>.
std::string markXml(const std::string& name, const std::string& defaultOn,
                    const std::string& exceptions = "")
{
    const bool envelope = !defaultOn.empty() && defaultOn[0] == '<';
    return "<Mark><Name>" + name + "</Name><Usage id=\"" + name + "-id\""
        + (envelope ? std::string(">") + "<DefaultOn>" + defaultOn + "</DefaultOn>"
                    : " defaultOn=\"" + defaultOn + "\">")
        + "<Exceptions>" + exceptions + "</Exceptions></Usage></Mark>";
}

std::string marksXml(const std::string& scope, const std::vector<std::string>& marks)
{
    std::string xml = "<NotationMarks samplingScope=\"" + scope + "\">";
    for (const std::string& mark : marks)
        xml += mark;
    return xml + "</NotationMarks>";
}

// 20 note Bottoms, one per second, each printing 4 sixteenth notes (15 EDU
// each) that use the Note object "no0" with the given marks checked.
std::string markTableProject(const std::string& notationMarks,
                             const std::vector<std::string>& noteObjectMarks = {})
{
    EventSpec bottom = noteBottom("n1");
    bottom.children = "4";
    bottom.start = childNum + " * 0.25";
    bottom.duration = "0.25";
    bottom.notationMarks = notationMarks;
    return projectXml({topOfNoteBottoms("20"), bottom}, 1, "0",
                      noteXml("no0", noteObjectMarks), true);
}

// The marks of every note, grouped by the Bottom that printed it.
std::vector<std::vector<std::string>> marksByBottom(const CmodRun& run)
{
    std::vector<std::vector<std::string>> result;
    const ReportNode report = parseParticel(run.particel);
    for (const ReportNode* bottom : findAll(report, "n1")) {
        std::vector<std::string> marks;
        for (const ReportNode* note : findAll(*bottom, "Note"))
            marks.push_back(note->property("Marks"));
        result.push_back(marks);
    }
    require(result.size() == 20, "expected 20 'n1' Bottoms in the particel, found "
                                     + std::to_string(result.size()));
    for (const auto& marks : result)
        require(marks.size() == 4, "expected 4 notes in each 'n1' Bottom");
    return result;
}

// Per note, each note draws its own marks: at 50%, some Bottoms mix notes
// with and without the mark, and the particel and score agree.
void testMarkTablePerNote()
{
    const CmodRun run =
        composeScore(markTableProject(marksXml("per-note", {markXml("accent", "0.5")})));
    int accented = 0;
    bool mixed = false;
    for (const auto& marks : marksByBottom(run)) {
        int inBottom = 0;
        for (const std::string& mark : marks) {
            expect(mark == "accent" || mark == "none", "unexpected marks: " + mark);
            inBottom += mark == "accent";
        }
        accented += inBottom;
        mixed = mixed || (inBottom > 0 && inBottom < 4);
    }
    expect(accented > 10 && accented < 70,
           "accent at 50% on 80 notes: expected about 40, got " + std::to_string(accented));
    expect(mixed, "per note: some Bottom should have notes with and without accent");
    expect(occurrences(run.score, "\\accent") == accented,
           "the score should print \\accent once for each accented note in the particel");
}

// Once per Bottom, every note of a Bottom shares one draw.
void testMarkTablePerBottom()
{
    const CmodRun run =
        composeScore(markTableProject(marksXml("per-bottom", {markXml("accent", "0.5")})));
    int accentedBottoms = 0;
    for (const auto& marks : marksByBottom(run)) {
        for (const std::string& mark : marks)
            expect(mark == marks.front(), "once per Bottom: notes of one Bottom differ");
        accentedBottoms += marks.front() == "accent";
    }
    expect(accentedBottoms > 0 && accentedBottoms < 20,
           "accent at 50% on 20 Bottoms: expected some with and some without, got "
               + std::to_string(accentedBottoms) + " with");
}

// An exception makes two marks exclusive: tenuto is ON unless staccato is.
void testMarkTableExceptions()
{
    const std::string whenStaccato =
        "<Exception onChance=\"0\"><When modifierId=\"staccato-id\" state=\"on\"/></Exception>";
    const CmodRun run = composeScore(markTableProject(marksXml(
        "per-note", {markXml("staccato", "0.5"), markXml("tenuto", "1", whenStaccato)})));
    int staccato = 0;
    for (const auto& marks : marksByBottom(run)) {
        for (const std::string& mark : marks) {
            expect(mark == "staccato" || mark == "tenuto",
                   "each note should have exactly one of staccato and tenuto, got " + mark);
            staccato += mark == "staccato";
        }
    }
    expect(staccato > 0 && staccato < 80, "both staccato and tenuto should occur");
}

// A Default ON envelope is read on the parent's timeline (#230): Envelope 1
// rises from 0 at the start of the 30-second piece to 1 in its middle.
void testMarkTableEnvelope()
{
    const std::string rising = fun("EnvLib", {{"Env", "1"}, {"Scale", "1"}});
    const CmodRun run =
        composeScore(markTableProject(marksXml("per-bottom", {markXml("accent", rising)})));
    const auto marks = marksByBottom(run);
    expect(marks[0].front() == "none", "the Bottom at 0 seconds (chance 0) has no accent");
    expect(marks[15].front() == "accent", "the Bottom at 15 seconds (chance 1) has an accent");
}

// A function inside the envelope that changes over time follows the parent's
// timeline too. Here the scaling factor is a Stochos that gives Envelope 1's
// value: 0 at the start of the piece, 1 in its middle. Read inside the
// one-second Bottom instead, the notes at 0, 25, 50 and 75% would have
// chances of 0, 50, 100 and 50% in every Bottom.
void testMarkTableEnvelopeWithTimedScale()
{
    const std::string rising = fun("EnvLib", {{"Env", "1"}, {"Scale", "1"}});
    const std::string timed = fun("Stochos", {{"Method", "FUNCTIONS"},
                                              {"Envelopes", "<Envelope>" + rising + "</Envelope>"},
                                              {"Offset", "0"}});
    const CmodRun run = composeScore(markTableProject(marksXml(
        "per-note", {markXml("accent", fun("EnvLib", {{"Env", "2"}, {"Scale", timed}}))})));
    const auto marks = marksByBottom(run);
    int early = 0;
    int middle = 0;
    for (int second = 0; second < 2; ++second) {
        for (int note = 0; note < 4; ++note) {
            early += marks[second][note] == "accent";       // 0 to 2 seconds
            middle += marks[14 + second][note] == "accent"; // 14 to 16 seconds
        }
    }
    expect(early <= 3, "in the first 2 seconds the chance is at most 12%: expected few of 8 "
                       "notes with an accent, got " + std::to_string(early));
    expect(middle >= 6, "from 14 to 16 seconds the chance is over 93%: expected most of 8 "
                        "notes with an accent, got " + std::to_string(middle));
}

// Once per Bottom, the envelope is read once, at the Bottom's start. Here it
// would give 50% for the first note, 100% for the second and 150% (an error)
// for the third if it were read again for each note.
void testMarkTablePerBottomEnvelopeReadOnce()
{
    const std::string growing =
        fun("EnvLib", {{"Env", "2"}, {"Scale", "0.5 + 0.5 * " + childNum}});
    const CmodRun run =
        composeScore(markTableProject(marksXml("per-bottom", {markXml("accent", growing)})));
    for (const auto& marks : marksByBottom(run)) {
        for (const std::string& mark : marks)
            expect(mark == marks.front(), "once per Bottom: notes of one Bottom differ");
    }
}

// CURRENT_TYPE in a mark's envelope is the type of the note being built:
// here accent is ON for type 1 (Note object no1) and OFF for type 0.
void testMarkTableCurrentType()
{
    EventSpec bottom = noteBottom("n1");
    bottom.children = "4";
    bottom.start = childNum + " * 0.25";
    bottom.duration = "0.25";
    bottom.type = fun("Select", {{"List", "0, 1, 0, 1"}, {"Index", childNum}});
    bottom.layers = {{{"no0", 12}, {"no1", 12}}};
    bottom.notationMarks = marksXml(
        "per-note",
        {markXml("accent", fun("EnvLib", {{"Env", "2"}, {"Scale", fun("CURRENT_TYPE")}}))});
    const CmodRun run = composeScore(projectXml({topOfNoteBottoms("20"), bottom}, 1, "0",
                                                noteXml("no0") + noteXml("no1"), true));
    const std::vector<std::string> expected = {"none", "accent", "none", "accent"};
    for (const auto& marks : marksByBottom(run)) {
        expect(marks == expected, "types 0, 1, 0, 1: expected marks {none, accent, none, accent}, got "
                                      + listText(marks));
    }
}

// PREVIOUS_CHILD_END_TIME in a mark's envelope is where the note before this
// one ended, not where the Bottom's last note ends.
void testMarkTablePreviousChildEndTime()
{
    EventSpec bottom = noteBottom("n1");
    bottom.children = "2";
    bottom.start = childNum + " * 0.5";
    bottom.duration = "0.5";
    // The first note follows nothing (0, a chance of 0%); the second follows
    // a note that ended at 0.5 (a chance of 100%).
    bottom.notationMarks = marksXml(
        "per-note",
        {markXml("accent", fun("EnvLib", {{"Env", "2"},
                                          {"Scale", "2 * " + fun("PREVIOUS_CHILD_END_TIME")}}))});
    const CmodRun run = composeScore(
        projectXml({topOfNoteBottoms("20"), bottom}, 1, "0", noteXml("no0"), true));
    const ReportNode report = parseParticel(run.particel);
    const std::vector<const ReportNode*> bottoms = findAll(report, "n1");
    require(bottoms.size() == 20, "expected 20 'n1' Bottoms in the particel, found "
                                      + std::to_string(bottoms.size()));
    for (const ReportNode* node : bottoms) {
        std::vector<std::string> marks;
        for (const ReportNode* note : findAll(*node, "Note"))
            marks.push_back(note->property("Marks"));
        expect(marks == std::vector<std::string>({"none", "accent"}),
               "previous ends 0 and 0.5: expected marks {none, accent}, got " + listText(marks));
    }
}

// The names in a "Marks" property, e.g. "accent, staccato".
std::vector<std::string> namesIn(std::string marks)
{
    std::vector<std::string> names;
    marks += ", ";
    for (std::size_t end; (end = marks.find(", ")) != std::string::npos;) {
        names.push_back(marks.substr(0, end));
        marks.erase(0, end + 2);
    }
    return names;
}

// Which marks contradict each other. Marks of different kinds combine, and so
// do staccato and tenuto (together they are the portato sign).
void testConflictingMarks()
{
    using dissco::notation_marks::conflict;
    const std::vector<std::vector<std::string>> onlyOne = {
        {"accent", "marcato"},
        {"staccato", "staccatissimo", "portato"},
        {"tenuto", "staccatissimo", "portato"},
        {"prall", "prallup", "pralldown", "upprall", "downprall", "prallprall", "lineprall",
         "prallmordent", "mordent", "upmordent", "downmordent", "trill", "turn", "reverseturn"},
        {"shortfermata", "fermata", "longfermata", "verylongfermata"},
        {"upbow", "downbow", "snappizzicato"},
        {"open", "halfopen", "stopped"},
        {"lheel", "rheel", "ltoe", "rtoe"},
    };
    for (const auto& a : dissco::notation_marks::kMarks) {
        for (const auto& b : dissco::notation_marks::kMarks) {
            const bool expected = a.name != b.name
                && std::any_of(onlyOne.begin(), onlyOne.end(), [&](const auto& group) {
                       return std::find(group.begin(), group.end(), a.name) != group.end()
                           && std::find(group.begin(), group.end(), b.name) != group.end();
                   });
            expect(conflict(a.name, b.name) == expected,
                   std::string(a.name) + " and " + std::string(b.name)
                       + (expected ? " should" : " should not") + " exclude each other");
        }
    }
}

// Marks that contradict each other are never drawn for the same note: the one
// listed first stays, even where the other one is at 100%. An exception does
// not change that.
void testMarkTableConflicts()
{
    const std::string whenAccent =
        "<Exception onChance=\"1\"><When modifierId=\"accent-id\" state=\"on\"/></Exception>";
    const CmodRun run = composeScore(markTableProject(marksXml(
        "per-note", {markXml("accent", "0.5"), markXml("marcato", "1", whenAccent)})));
    int accented = 0;
    for (const auto& marks : marksByBottom(run)) {
        for (const std::string& mark : marks) {
            expect(mark == "accent" || mark == "marcato",
                   "each note should have exactly one of accent and marcato, got " + mark);
            accented += mark == "accent";
        }
    }
    expect(accented > 10 && accented < 70,
           "accent at 50% on 80 notes: expected about 40, got " + std::to_string(accented));
}

// The marks checked on the Note object all stay, even two that contradict
// each other; a drawn mark that contradicts one of them is left out.
void testCheckedMarksStay()
{
    const CmodRun run = composeScore(markTableProject(
        marksXml("per-note", {markXml("snappizzicato", "1"), markXml("accent", "1")}),
        {"upbow", "downbow"}));
    for (const auto& marks : marksByBottom(run)) {
        for (const std::string& mark : marks)
            expect(mark == "upbow, downbow, accent",
                   "expected \"upbow, downbow, accent\", got " + mark);
    }
}

// One selection decides a whole table, so its random number must be fine
// enough for every row. With all 39 marks at 50%, the last row must be ON for
// about half of the notes too, not for all or none of them. No note may have
// two marks that contradict each other.
void testMarkTableLongList()
{
    std::vector<std::string> rows;
    for (const auto& mark : dissco::notation_marks::kMarks)
        rows.push_back(markXml(std::string(mark.name), "0.5"));
    const CmodRun run = composeScore(markTableProject(marksXml("per-note", rows)));

    std::map<std::string, int> notesWith;
    for (const auto& marks : marksByBottom(run)) {
        for (const std::string& noteMarks : marks) {
            const std::vector<std::string> names = namesIn(noteMarks);
            for (const std::string& name : names) {
                ++notesWith[name];
                for (const std::string& other : names)
                    expect(!dissco::notation_marks::conflict(name, other),
                           name + " and " + other + " are on the same note");
            }
        }
    }
    for (const auto& mark : dissco::notation_marks::kMarks) {
        if (mark.exclusive != dissco::notation_marks::Exclusive::None)
            continue; // less often, as an earlier mark may exclude it
        const std::string name(mark.name);
        expect(notesWith[name] > 15 && notesWith[name] < 65,
               name + " at 50% on 80 notes: expected about 40, got "
                   + std::to_string(notesWith[name]));
    }
}

// Marks checked on the Note object print on every note, together with the
// drawn ones; a mark in both prints once.
void testMarkTableMergesNoteObjectMarks()
{
    const CmodRun run = composeScore(markTableProject(
        marksXml("per-note", {markXml("accent", "1"), markXml("staccato", "1")}), {"accent"}));
    for (const auto& marks : marksByBottom(run)) {
        for (const std::string& mark : marks)
            expect(mark == "accent, staccato", "expected \"accent, staccato\", got " + mark);
    }
    expect(occurrences(run.score, "\\accent") == 80,
           "accent on 80 notes, from the Note object and the table: expected 80 \\accent, found "
               + std::to_string(occurrences(run.score, "\\accent")));
}

// The note values of the score's one staff in order, with their marks and
// ties, e.g. "<a'\\accent>1~ <a'>4". All its notes have the dynamic mf, which is
// left out.
std::string valuesIn(const std::string& score)
{
    std::istringstream words(score.substr(score.find("\\time")));
    std::string values;
    bool inChord = false;
    for (std::string word; words >> word;) {
        const bool starts = word[0] == '<' && word != "<<";
        if (starts || inChord)
            values += (values.empty() ? "" : " ") + word;
        else if (word[0] == '~')
            values += word;
        inChord = (starts || inChord) && word.find('>') == std::string::npos;
    }
    if (const std::size_t dynamic = values.find("\\mf"); dynamic != std::string::npos)
        values.erase(dynamic, 3);
    return values;
}

// A note Bottom with one note, as long as the Bottom, that draws all of `marks`.
EventSpec markedNote(const std::string& name, const std::string& frequency,
                     const std::vector<std::string>& marks)
{
    EventSpec bottom = noteBottom(name);
    bottom.frequency = frequency;
    std::vector<std::string> rows;
    for (const std::string& mark : marks)
        rows.push_back(markXml(mark, "1"));
    bottom.notationMarks = marksXml("per-note", rows);
    return bottom;
}

// Of a note written as tied values, the first carries the marks of its attack
// and the last those of its end (how long it is held, fermata).
void testMarksOnTiedNotes()
{
    EventSpec top;
    top.duration = "5.5";
    top.layers = {{{"n1", 4}}};
    const CmodRun run = composeScore(projectXml(
        {top, markedNote("n1", "440", {"accent", "staccato", "trill", "fermata"})}, 1, "0",
        noteXml("no0"), true));
    const std::string expected =
        "<a'\\trill\\accent>1~ <a'>4~ <a'\\fermata\\staccato>8";
    expect(valuesIn(run.score) == expected,
           "a note of 5.5 beats: expected " + expected + ", got " + valuesIn(run.score));
}

// Pitches written as one chord share its marks, so the rule holds for the
// chord: one of two drawn marks that contradict each other, and all checked
// ones. Each pitch's end marks are where that pitch ends.
void testMarksOnChords()
{
    EventSpec top;
    top.children = "2";
    top.type = childNum;
    top.layers = {{{"n1", 4}, {"n2", 4}}};
    const EventSpec low = markedNote("n1", "220", {"upbow", "staccato"});
    EventSpec high = markedNote("n2", "440", {"downbow", "accent", "staccatissimo"});

    const std::string drawn = valuesIn(
        composeScore(projectXml({top, low, high}, 1, "0", noteXml("no0"), true)).score);
    expect(drawn == "<a\\staccato\\upbow a'\\accent>4",
           "drawn marks that contradict each other in one chord: got " + drawn);

    high.layers = {{{"no1", 12}}};
    const std::string checked = valuesIn(composeScore(projectXml(
        {top, low, high}, 1, "0", noteXml("no0", {"open"}) + noteXml("no1", {"stopped"}),
        true)).score);
    expect(checked == "<a\\staccato\\upbow\\open a'\\accent\\stopped>4",
           "checked marks that contradict each other in one chord: got " + checked);

    top.duration = "1 + " + childNum;
    const std::string overlapping = valuesIn(
        composeScore(projectXml({top, low, high}, 1, "0", noteXml("no0") + noteXml("no1"),
                                true)).score);
    expect(overlapping == "<a\\staccato\\upbow a'\\accent^~>4 <a'\\staccatissimo>4",
           "the upper pitch ends one beat later: got " + overlapping);
}

// In one chord the list decides too, not the order of the pitches: the first
// pitch draws only marcato (row 2), the second also accent (row 1).
void testChordKeepsTheHigherRow()
{
    EventSpec top;
    top.layers = {{{"n1", 4}}};
    EventSpec bottom = noteBottom("n1");
    bottom.children = "2";
    bottom.frequency = "440 * (1 + " + childNum + ")";
    bottom.notationMarks = marksXml(
        "per-note", {markXml("accent", fun("EnvLib", {{"Env", "2"}, {"Scale", childNum}})),
                     markXml("marcato", "1")});
    const std::string values = valuesIn(
        composeScore(projectXml({top, bottom}, 1, "0", noteXml("no0"), true)).score);
    expect(values == "<a' a''\\accent>4",
           "accent is listed above marcato, so the chord keeps it: got " + values);
}

// Without a mark table (or with an empty one) a Bottom draws no random
// numbers for marks, so a project written before mark tables existed gives
// the same score. Random pitches make any extra draw visible.
void testNoMarkTableDrawsNothing()
{
    const auto randomPitches = [](const std::string& notationMarks) {
        EventSpec bottom = noteBottom("n1");
        bottom.children = "4";
        bottom.start = childNum + " * 0.25";
        bottom.duration = "0.25";
        bottom.frequency = fun("RandomInt", {{"Low", "200"}, {"High", "900"}});
        bottom.notationMarks = notationMarks;
        return projectXml({topOfNoteBottoms("5"), bottom}, 1, "0", noteXml("no0"), true);
    };
    const CmodRun without = composeScore(randomPitches(""));
    const CmodRun empty = composeScore(randomPitches(marksXml("per-note", {})));
    expect(without.score == empty.score && without.particel == empty.particel,
           "an empty mark table must not change the piece");
    const CmodRun withMark = composeScore(randomPitches(marksXml("per-note", {markXml("accent", "0")})));
    expect(withMark.score.find("\\accent") == std::string::npos, "accent at 0% must never print");
}

// With Score printing off, LASSIE hides the mark table, so CMOD ignores it:
// a table it would refuse doesn't stop the run, and no random numbers are
// drawn for it (the random pitches stay the same).
void testMarkTableIgnoredWithoutScore()
{
    const auto randomPitches = [](const std::string& notationMarks) {
        EventSpec bottom = noteBottom("n1");
        bottom.children = "4";
        bottom.start = childNum + " * 0.25";
        bottom.duration = "0.25";
        bottom.frequency = fun("RandomInt", {{"Low", "200"}, {"High", "900"}});
        bottom.notationMarks = notationMarks;
        return projectXml({topOfNoteBottoms("5"), bottom}, 1, "0", noteXml("no0"));
    };
    const CmodRun without = runCmod(randomPitches(""));
    require(without.exitCode == 0 && !without.particel.empty(),
            "a note Bottom without Score printing must compose");
    const CmodRun refused = runCmod(randomPitches(
        marksXml("per-note", {markXml("accent", "0.5"), markXml("+8va", "1.5")})));
    expect(refused.exitCode == 0, "a hidden mark table must not stop the run:\n" + refused.output);
    const CmodRun valid = runCmod(randomPitches(marksXml("per-note", {markXml("accent", "0.5")})));
    expect(valid.particel == without.particel,
           "a hidden mark table must not draw random numbers or add marks");
}

// Bad mark tables stop cmod with a message that names the problem.
void testMarkTableErrors()
{
    const std::string rejected = "Invalid score mark settings";
    expectCmodError(markTableProject(marksXml("per-note", {markXml("+8va", "1")})),
                    "mark '+8va' is not a score mark DISSCO can print", "a mark CMOD can't print");
    expectCmodError(markTableProject(marksXml("per-note", {markXml("accent", "1"),
                                                           markXml("accent", "1")})),
                    "listed more than once", "the same mark twice");
    expectCmodError(markTableProject(marksXml("per-sound", {markXml("accent", "1")})),
                    rejected, "the sound modifiers' scope name");
    expectCmodError(markTableProject(marksXml("per-note", {markXml("accent", "1.5")})),
                    rejected, "a Default ON above 100%");
    expectCmodError(
        markTableProject(marksXml(
            "per-note",
            {markXml("accent",
                     fun("EnvLib", {{"Env", "2"}, {"Scale", fun("CURRENT_PARTIAL_NUM")}}))})),
        "CURRENT_PARTIAL_NUM can't be used in a note Bottom", "CURRENT_PARTIAL_NUM for a note");
    // The number of children is read while the event is being made.
    EventSpec counting = noteBottom("n1");
    counting.children = fun("CURRENT_PARTIAL_NUM");
    expectCmodError(projectXml({topOfNoteBottoms("1"), counting}, 1, "0", noteXml("no0"), true),
                    "CURRENT_PARTIAL_NUM can't be used in a note Bottom",
                    "CURRENT_PARTIAL_NUM as a note Bottom's number of children");

    // A sound Bottom keeps a mark table it was given as a note Bottom, but
    // doesn't use it.
    EventSpec top;
    top.layers = {{{"s1", 4}}};
    EventSpec sound = soundEvent("s1");
    sound.notationMarks = marksXml("per-note", {markXml("+8va", "1")});
    compose(projectXml({top, sound}));
}

// Runs one test and reports it by name; a failure stops only that test.
void runTest(const std::string& name, void (*test)(), std::vector<std::string>& failedTests)
{
    currentTest = name;
    currentTestFailures = 0;
    std::cerr << "RUN  " << name << '\n';
    try {
        test();
    } catch (const RequirementFailed& e) {
        std::cerr << "FAILED [" << name << "]: " << e.what()
                  << " (stopped this test; later checks depend on it)\n";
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
        std::cerr << "usage: CmodEventFunctionsTests <cmod>\n";
        return 2;
    }
    cmodProgram = fs::absolute(argv[1]);
    const fs::path fakeLilyPond = useFailingLilyPond();

    std::vector<std::string> failedTests;
    runTest("CURRENT_CHILD_NUM", testCurrentChildNum, failedTests);
    runTest("CURRENT_TYPE", testCurrentType, failedTests);
    runTest("CURRENT_LAYER", testCurrentLayer, failedTests);
    runTest("PREVIOUS_CHILD_END_TIME (formerly PREVIOUS_CHILD_DURATION)", testPreviousChildEndTime,
            failedTests);
    runTest("no CURRENT_TYPE or CURRENT_LAYER in a Start Time", testNoTypeInStartTime, failedTests);
    runTest("Sweep reads its Start Time", testSweepStartTime, failedTests);
    runTest("children of a zero-length parent", testZeroLengthParent, failedTests);
    runTest("AVAILABLE_EDU", testAvailableEdu, failedTests);
    runTest("CURRENT_PARTIAL_NUM", testCurrentPartialNum, failedTests);
    runTest("GetPattern remembers its place", testGetPatternRemembers, failedTests);
    runTest("GetPattern memory is per parent", testGetPatternPerParent, failedTests);
    runTest("comparison next to a function", testComparisonNextToFunction, failedTests);
    runTest("note Bottom ignores its modifier settings", testNoteBottomIgnoresModifierSettings,
            failedTests);
    runTest("note pitch from a frequency in Hz", testNotePitchFromHertz, failedTests);
    runTest("Note object marks", testNoteObjectMarks, failedTests);
    runTest("mark table, per note", testMarkTablePerNote, failedTests);
    runTest("mark table, once per Bottom", testMarkTablePerBottom, failedTests);
    runTest("mark table exceptions", testMarkTableExceptions, failedTests);
    runTest("mark table Default ON envelope", testMarkTableEnvelope, failedTests);
    runTest("mark table envelope with a timed scale", testMarkTableEnvelopeWithTimedScale,
            failedTests);
    runTest("mark table envelope, once per Bottom", testMarkTablePerBottomEnvelopeReadOnce,
            failedTests);
    runTest("mark table reads the note's CURRENT_TYPE", testMarkTableCurrentType, failedTests);
    runTest("mark table reads the previous note's end time", testMarkTablePreviousChildEndTime,
            failedTests);
    runTest("marks that contradict each other", testConflictingMarks, failedTests);
    runTest("mark table leaves out contradicting marks", testMarkTableConflicts, failedTests);
    runTest("marks checked on the Note object stay", testCheckedMarksStay, failedTests);
    runTest("marks on tied notes", testMarksOnTiedNotes, failedTests);
    runTest("marks on chords", testMarksOnChords, failedTests);
    runTest("a chord keeps the higher row's mark", testChordKeepsTheHigherRow, failedTests);
    runTest("mark table with all 39 marks", testMarkTableLongList, failedTests);
    runTest("mark table with Note object marks", testMarkTableMergesNoteObjectMarks,
            failedTests);
    runTest("no mark table draws nothing", testNoMarkTableDrawsNothing, failedTests);
    runTest("mark table ignored without a score", testMarkTableIgnoredWithoutScore,
            failedTests);
    runTest("mark table errors", testMarkTableErrors, failedTests);

    fs::remove_all(fakeLilyPond);

    if (!failedTests.empty()) {
        std::cerr << '\n' << failedTests.size() << " CMOD event function test(s) failed:\n";
        for (const std::string& name : failedTests)
            std::cerr << "  " << name << '\n';
        return 1;
    }
    std::cerr << "\nAll CMOD event function tests passed\n";
    return 0;
}
