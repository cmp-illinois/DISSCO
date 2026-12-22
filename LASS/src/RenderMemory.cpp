/**
 * @file RenderMemory.cpp
 * See RenderMemory.h. -- Tony Chai, 2026
 */
#include "RenderMemory.h"

#include "Types.h"

#include <algorithm>
#include <functional>
#include <iomanip>
#include <sstream>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#else
#include <fstream>
#endif

namespace render_memory {

int threadsRunning(int projectThreads, bool gpu)
{
    return gpu && projectThreads > 1 ? 2 * projectThreads : projectThreads;
}

int places(int threads)
{
    // Bug fix: this was always 20. A thread takes its place before it starts
    // rendering, so with more than 20 threads the others had nothing to do.
    // Up to 10 threads it is still 20. -- Tony Chai, 2026
    return std::max(20, 2 * threads);
}

std::uint64_t bytesNeeded(const std::deque<std::uint64_t>& sampleCounts,
                          int threads, int channels, bool amplitudeTracks)
{
    const std::size_t held = std::min<std::size_t>(sampleCounts.size(), places(threads));
    std::vector<std::uint64_t> longestFirst(sampleCounts.end() - held, sampleCounts.end());
    std::sort(longestFirst.begin(), longestFirst.end(), std::greater<>());

    // A finished sound is one track per channel. While it renders there are
    // two of those (the sound so far and the partial being added) and up to
    // two single tracks (that partial before and after its reverb).
    std::uint64_t samples = 0;
    for (std::size_t i = 0; i < held; i++) {
        const bool rendering = i < static_cast<std::size_t>(threads);
        samples += longestFirst[i] * (rendering ? 2 * channels + 2 : channels);
    }
    return samples * sizeof(m_sample_type) * (amplitudeTracks ? 2 : 1);
}

std::uint64_t bytesAvailable()
{
#if defined(_WIN32)
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? status.ullAvailPhys : 0;
#elif defined(__APPLE__)
    vm_statistics64_data_t pages;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t pageSize = 0;
    const mach_port_t host = mach_host_self();
    if (host_page_size(host, &pageSize) != KERN_SUCCESS
        || host_statistics64(host, HOST_VM_INFO64,
                             reinterpret_cast<host_info64_t>(&pages), &count) != KERN_SUCCESS)
        return 0;
    // Inactive pages are given to whichever program asks next.
    return (static_cast<std::uint64_t>(pages.free_count) + pages.inactive_count) * pageSize;
#else
    std::ifstream info("/proc/meminfo");
    std::string name;
    std::uint64_t kilobytes = 0;
    std::string rest;
    while (info >> name >> kilobytes && std::getline(info, rest))
        if (name == "MemAvailable:")
            return kilobytes * 1024;
    return 0;
#endif
}

std::string warning(const std::deque<std::uint64_t>& sampleCounts,
                    int projectThreads, int channels, bool amplitudeTracks,
                    std::uint64_t pieceBytes, std::uint64_t available, bool gpu)
{
    auto needed = [&](int count) {
        return bytesNeeded(sampleCounts, threadsRunning(count, gpu), channels, amplitudeTracks)
               + pieceBytes;
    };
    if (available == 0 || needed(projectThreads) <= available)
        return "";

    int fits = projectThreads - 1;
    while (fits > 0 && needed(fits) > available)
        fits--;

    auto gigabytes = [](std::uint64_t bytes) {
        std::ostringstream text;
        text << std::fixed << std::setprecision(1) << bytes / 1e9 << " GB";
        return text.str();
    };
    std::ostringstream text;
    text << "Warning: there may not be enough free memory to render this piece with "
         << projectThreads << (projectThreads == 1 ? " thread" : " threads") << ". It may need about "
         << gigabytes(needed(projectThreads)) << ", and about " << gigabytes(available)
         << " was free when it started.\n"
         << "Suggestion: If the computer gets slow or the piece doesn't finish, ";
    if (fits > 0)
        text << "set Number of Threads to " << fits << " or less, or close other programs.\n";
    else
        text << "close other programs, or use a lower Sample Rate.\n";
    return text.str();
}

} // namespace render_memory
