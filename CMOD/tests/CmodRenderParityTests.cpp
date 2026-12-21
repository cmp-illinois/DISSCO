// Checks that settings which must not change the music don't: the number of
// render threads, stage profiling (DISSCO_PROFILE) and, in builds with the
// CUDA renderer, the GPU versus the CPU (LASS_PIPELINE=cpu), and the GPU
// failing or running out of memory. Each variant is
// rendered from a fresh copy of an example project and must give the same
// sound file, byte for byte, as a single-thread CPU-default render.
//
// Usage (ctest passes these): CmodRenderParityTests <cmod> <project.dissco>
//
// Renders are only compared with each other on this machine: stored
// "expected" audio would differ between platforms (see
// CmodExampleProjectsTests.cpp).
//
// Adapted from the whole-render parity checks of DISSCO 2.1
// viskores-restructure (restructure/harness, dde0ee5 and b27fb80).

#include <sndfile.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        ++failures;
    }
}

std::string readFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// Sets (or, with an empty value, removes) an environment variable for this
// process; cmod, started from here, inherits it.
void setEnvironment(const std::string& name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name.c_str(), value.c_str());
#else
    if (value.empty())
        unsetenv(name.c_str());
    else
        setenv(name.c_str(), value.c_str(), 1);
#endif
}

struct Render {
    fs::path folder;
    std::string audio;
    std::string particel;
    std::string log;
};

// Copies the project into a fresh folder (with its thread count set), runs
// cmod there with `environment` set, and returns what it wrote.
Render render(const fs::path& cmod, const fs::path& original, const std::string& label,
              int threads, const std::vector<std::pair<std::string, std::string>>& environment)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path folder = fs::temp_directory_path()
        / ("dissco-render-parity-" + label + "-" + std::to_string(stamp));
    fs::remove_all(folder);
    fs::create_directories(folder);

    std::string project = readFile(original);
    project = std::regex_replace(project, std::regex(R"(<NumberOfThreads>[^<]*</NumberOfThreads>)"),
                                 "<NumberOfThreads>" + std::to_string(threads) + "</NumberOfThreads>");
    const fs::path projectFile = folder / original.filename();
    std::ofstream(projectFile, std::ios::binary) << project;
    const fs::path logFile = folder / "cmod-output.log";

    for (const auto& [name, value] : environment)
        setEnvironment(name, value);
    const fs::path previous = fs::current_path();
    fs::current_path(folder);
    // cmod asks how many runs to make; empty input makes it run once.
#ifdef _WIN32
    std::wstring command = L"\"\"" + cmod.wstring() + L"\" \"" + projectFile.wstring()
        + L"\" > \"" + logFile.wstring() + L"\" 2>&1 < NUL\"";
    const int status = _wsystem(command.c_str());
    const int exitCode = status;
#else
    const std::string command = "\"" + cmod.string() + "\" \"" + projectFile.string()
        + "\" > \"" + logFile.string() + "\" 2>&1 < /dev/null";
    const int status = std::system(command.c_str());
    const int exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    fs::current_path(previous);
    for (const auto& [name, value] : environment)
        setEnvironment(name, "");

    Render result;
    result.folder = folder;
    result.log = readFile(logFile);
    if (exitCode != 0) {
        expect(false, "cmod exited with code " + std::to_string(exitCode) + " (" + label + ")");
        return result;
    }
    std::vector<fs::path> sounds;
    if (fs::exists(folder / "SoundFiles"))
        for (const auto& entry : fs::directory_iterator(folder / "SoundFiles"))
            sounds.push_back(entry.path());
    expect(sounds.size() == 1, "expected 1 sound file (" + label + "), found "
                                   + std::to_string(sounds.size()));
    if (sounds.size() == 1)
        result.audio = readFile(sounds[0]);
    result.particel = readFile(folder / (original.stem().string() + ".particel"));
    return result;
}

// How many times `text` occurs in `log`.
int count(const std::string& log, const std::string& text)
{
    int found = 0;
    for (size_t at = log.find(text); at != std::string::npos; at = log.find(text, at + text.size()))
        ++found;
    return found;
}

// The particel without the line that reports the thread count.
std::string withoutThreadLine(const std::string& particel)
{
    return std::regex_replace(particel, std::regex(R"([^\n]*Threads: [0-9]+[^\n]*\n)"), "");
}

// How two sound files' samples differ (they are read as 32-bit integers).
struct AudioDifference {
    bool readable = false;
    long long frames[2] = {0, 0};
    long long differing = 0;
    long long firstDiffering = -1;
    long long largest = 0; // in steps of the files' 24-bit (or other) samples
};

std::vector<int> samples(const std::string& bytes, SF_INFO& info)
{
    // libsndfile reads from memory through a virtual file.
    struct Memory { const std::string* data; sf_count_t position; };
    Memory memory{&bytes, 0};
    SF_VIRTUAL_IO io{};
    io.get_filelen = [](void* user) -> sf_count_t {
        return (sf_count_t) static_cast<Memory*>(user)->data->size(); };
    io.seek = [](sf_count_t offset, int whence, void* user) -> sf_count_t {
        auto* m = static_cast<Memory*>(user);
        sf_count_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? m->position
                                                 : (sf_count_t) m->data->size();
        m->position = base + offset;
        return m->position; };
    io.read = [](void* out, sf_count_t count, void* user) -> sf_count_t {
        auto* m = static_cast<Memory*>(user);
        sf_count_t available = (sf_count_t) m->data->size() - m->position;
        sf_count_t n = std::max<sf_count_t>(0, std::min(count, available));
        std::copy_n(m->data->data() + m->position, n, static_cast<char*>(out));
        m->position += n;
        return n; };
    io.write = [](const void*, sf_count_t, void*) -> sf_count_t { return 0; };
    io.tell = [](void* user) -> sf_count_t { return static_cast<Memory*>(user)->position; };
    info = SF_INFO{};
    SNDFILE* file = sf_open_virtual(&io, SFM_READ, &info, &memory);
    std::vector<int> result;
    if (!file)
        return result;
    result.resize((size_t) (info.frames * info.channels));
    sf_readf_int(file, result.data(), info.frames);
    sf_close(file);
    return result;
}

AudioDifference compareSamples(const std::vector<int>& a, const std::vector<int>& b, int shift)
{
    AudioDifference d;
    d.readable = true;
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; i++) {
        if (a[i] == b[i]) continue;
        if (d.firstDiffering < 0) d.firstDiffering = (long long) i;
        d.differing++;
        d.largest = std::max(d.largest, std::llabs(((long long) a[i] - b[i]) >> shift));
    }
    d.differing += (long long) (std::max(a.size(), b.size()) - n);
    return d;
}

AudioDifference compareAudio(const std::string& a, const std::string& b)
{
    SF_INFO infoA, infoB;
    const std::vector<int> sa = samples(a, infoA), sb = samples(b, infoB);
    if (sa.empty() || sb.empty()) return AudioDifference{};
    // sf_readf_int scales to 32 bits; report steps of the file's own size.
    const int bits = (infoA.format & SF_FORMAT_SUBMASK) == SF_FORMAT_PCM_16 ? 16
                   : (infoA.format & SF_FORMAT_SUBMASK) == SF_FORMAT_PCM_24 ? 24 : 32;
    AudioDifference d = compareSamples(sa, sb, 32 - bits);
    d.frames[0] = infoA.frames;
    d.frames[1] = infoB.frames;
    return d;
}

// Expects the variant to have made exactly the reference's music.
void expectSame(const Render& reference, const Render& variant, const std::string& what,
                bool ignoreThreadLine)
{
    if (reference.audio.empty() || variant.audio.empty())
        return; // already reported
    if (reference.audio != variant.audio) {
        const AudioDifference d = compareAudio(reference.audio, variant.audio);
        expect(false, what + " changed the audio: " + std::to_string(d.differing)
                          + " samples differ (first at sample " + std::to_string(d.firstDiffering)
                          + ", largest by " + std::to_string(d.largest) + " steps; "
                          + std::to_string(d.frames[0]) + " vs " + std::to_string(d.frames[1])
                          + " frames)");
    }
    const std::string a = ignoreThreadLine ? withoutThreadLine(reference.particel) : reference.particel;
    const std::string b = ignoreThreadLine ? withoutThreadLine(variant.particel) : variant.particel;
    expect(a == b, what + " changed the particel");
}

// The comparison must notice a single changed sample.
void checkComparatorSeesOneSample(const Render& reference)
{
    SF_INFO info;
    std::vector<int> a = samples(reference.audio, info);
    expect(!a.empty(), "could not read the reference sound file");
    if (a.empty()) return;
    std::vector<int> b = a;
    b[b.size() / 2] += 1 << 8; // one 24-bit step
    const AudioDifference d = compareSamples(a, b, 8);
    expect(d.differing == 1 && d.largest == 1 && d.firstDiffering == (long long) (b.size() / 2),
           "the sample comparison missed a one-step change in one sample");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::cerr << "usage: CmodRenderParityTests <cmod> <project.dissco>\n";
        return 2;
    }
    const fs::path cmod = fs::absolute(argv[1]);
    const fs::path project = fs::absolute(argv[2]);
    // Don't let the caller's settings pick the reference's renderer.
    for (const char* name : {"LASS_PIPELINE", "DISSCO_PROFILE", "LASS_THREADS",
                             "DISSCO_DETERMINISTIC_RENDER"})
        setEnvironment(name, "");

    const Render reference = render(cmod, project, "reference", 1, {});
    checkComparatorSeesOneSample(reference);

    const Render threads = render(cmod, project, "4-threads", 4, {});
    expectSame(reference, threads, "rendering with 4 threads", true);

    const Render profiled = render(cmod, project, "profiled", 1, {{"DISSCO_PROFILE", "1"}});
    expectSame(reference, profiled, "DISSCO_PROFILE=1", false);
    expect(profiled.log.find("DISSCO_PROFILE:") != std::string::npos,
           "DISSCO_PROFILE=1 printed no profile");

    // In CUDA builds with a usable GPU the reference used it; this forces the
    // CPU. Elsewhere both use the CPU.
    const Render cpu = render(cmod, project, "cpu", 1, {{"LASS_PIPELINE", "cpu"}});
    expectSame(reference, cpu, "LASS_PIPELINE=cpu", false);
    const bool onGpu = reference.log.find("Partials render on the GPU") != std::string::npos;
    std::cerr << (onGpu ? "reference rendered on the GPU; compared with the CPU\n"
                        : "reference rendered on the CPU\n");
    std::vector<const Render*> renders = {&reference, &threads, &profiled, &cpu};

    // When the GPU fails or a sound doesn't fit, that sound renders on the
    // CPU: the music must stay the same, and the GPU must not be tried in
    // vain. Only with a GPU (the reference used it). -- Tony Chai, 2026
    Render stops, oom, small;
    if (onGpu) {
        const std::string onGpuLine = "Rendered partials on the GPU";
        const int gpuSounds = count(reference.log, onGpuLine);
        expect(gpuSounds >= 3, "only " + std::to_string(gpuSounds)
                                   + " sound(s) rendered on the GPU; the checks below need 3");

        // A GPU that stops working after 2 sounds (a reset or a timeout):
        // the rest render on the CPU without trying it again.
        stops = render(cmod, project, "gpu-stops", 1, {{"LASS_GPUFAST_TEST_FAIL_AFTER", "2"}});
        expectSame(reference, stops, "a GPU that stops working", false);
        expect(count(stops.log, onGpuLine) == 2,
               "after the GPU stopped working, " + std::to_string(count(stops.log, onGpuLine))
                   + " sounds rendered on it instead of 2");
        expect(count(stops.log, "gpu-fast: CUDA error") == 1,
               "the GPU was tried " + std::to_string(count(stops.log, "gpu-fast: CUDA error"))
                   + " times after it stopped working instead of once");
        expect(count(stops.log, "the GPU stopped working") == 1,
               "the GPU stopping was not reported exactly once");

        // One failed allocation sends only its own sound to the CPU.
        oom = render(cmod, project, "gpu-oom", 1, {{"LASS_GPUFAST_TEST_OOM_ONCE", "1"}});
        expectSame(reference, oom, "a failed GPU allocation", false);
        expect(count(oom.log, onGpuLine) == gpuSounds - 1,
               "after one failed allocation " + std::to_string(count(oom.log, onGpuLine)) + " of "
                   + std::to_string(gpuSounds) + " sounds rendered on the GPU instead of all but one");
        expect(count(oom.log, "the GPU stopped working") == 0,
               "a failed allocation was taken for a GPU that stopped working");

        // A 1 MB budget: the sounds over it render on the CPU.
        small = render(cmod, project, "gpu-budget", 1,
                       {{"LASS_GPUFAST_MAX_MB", "1"}, {"LASS_GPUFAST_PROFILE", "1"}});
        expectSame(reference, small, "LASS_GPUFAST_MAX_MB=1", false);
        const int over = count(small.log, "over the GPU memory budget");
        expect(over >= 1, "no sound was over a 1 MB GPU memory budget");
        expect(over + count(small.log, onGpuLine) == gpuSounds,
               "with a 1 MB budget, sounds neither over it nor on the GPU");
        renders.insert(renders.end(), {&stops, &oom, &small});
    }

    for (const Render* r : renders)
        fs::remove_all(r->folder);

    if (failures > 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cerr << "all render parity checks passed\n";
    return 0;
}
