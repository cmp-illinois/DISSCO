// SPDX-License-Identifier: GPL-2.0-or-later
#include "LPCombFilter.h"
#include "Reverb.h"

#ifdef LASS_BENCH_WITH_CUDA
#include "LPCombCuda.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr m_rate_type kRate = 48000;
constexpr double kPi = 3.14159265358979323846;

struct Workload {
    const char* name;
    std::string_view suite;
    int seconds;
    int channels;
    bool quick;
    bool large = false;
};

constexpr Workload kWorkloads[] = {
    {"filter_1s_1ch", "filter", 1, 1, true},
    {"filter_4s_2ch", "filter", 4, 2, false},
    {"filter_12s_4ch", "filter", 12, 4, false},
    {"filter_32s_8ch", "filter", 32, 8, false},
    {"reverb_1s_1ch", "reverb", 1, 1, true},
    {"reverb_4s_2ch", "reverb", 4, 2, false},
    {"reverb_8s_4ch", "reverb", 8, 4, false},
    {"filter_1s_8ch", "filter", 1, 8, false, true},
    {"filter_8s_32ch", "filter", 8, 32, false, true},
    {"filter_64s_2ch", "filter", 64, 2, false, true},
    {"filter_256s_2ch", "filter", 256, 2, false, true},
    {"filter_128s_16ch", "filter", 128, 16, false, true},
    {"reverb_16s_8ch", "reverb", 16, 8, false, true},
    {"reverb_32s_8ch", "reverb", 32, 8, false, true},
};

class FilterBank {
public:
    FilterBank() {
        constexpr long delays[] = {2400, 2688, 2928, 3264, 3456, 3744};
        for (std::size_t i = 0; i < filters_.size(); ++i) {
            filters_[i] = std::make_unique<LPCombFilter>(0.46f + 0.018f * i, delays[i], 0.08f);
            bank_[i] = filters_[i].get();
        }
    }

    std::unique_ptr<MultiTrack> process(MultiTrack& input) {
        const auto count = input.get(0)->getWave().getSampleCount();
        auto output = std::make_unique<MultiTrack>(input.size(), count, kRate);
        for (int channel = 0; channel < input.size(); ++channel) {
            auto& in = input.get(channel)->getWave();
            auto& out = output->get(channel)->getWave();
            LPCombFilter::do_filter_bank_buffer(bank_.data(), bank_.size(), &in[0], &out[0], count);
            for (auto& filter : filters_) filter->reset();
        }
        return output;
    }

private:
    std::array<std::unique_ptr<LPCombFilter>, REVERB_NUM_COMB_FILTERS> filters_;
    std::array<LPCombFilter*, REVERB_NUM_COMB_FILTERS> bank_;
};

double sampledMagnitude(MultiTrack& output, const Workload& workload, m_sample_count_type count) {
    if (output.size() != workload.channels)
        throw std::runtime_error("Unexpected output channel count");
    double magnitude = 0.0;
    for (auto* track : output) {
        auto& wave = track->getWave();
        if (wave.getSampleCount() != count || wave.getSamplingRate() != kRate)
            throw std::runtime_error("Unexpected output sample count or rate");
        const auto step = std::max<m_sample_count_type>(1, count / 256);
        for (m_sample_count_type sample = 0; sample < count; sample += step)
            magnitude += std::abs(static_cast<double>(wave[sample]));
    }
    if (!std::isfinite(magnitude) || magnitude == 0.0)
        throw std::runtime_error("Unexpected silent or non-finite benchmark output");
    return magnitude;
}

void runWorkload(const Workload& workload, int repetitions) {
    const auto count = static_cast<m_sample_count_type>(workload.seconds) * kRate;
    MultiTrack input(workload.channels, count, kRate);
    for (int channel = 0; channel < input.size(); ++channel) {
        auto& wave = input.get(channel)->getWave();
        for (m_sample_count_type i = 0; i < count; ++i) {
            const auto time = static_cast<double>(i) / kRate;
            wave[i] = static_cast<float>(0.35 * std::sin(2.0 * kPi * 311.0 * time + 0.2 * channel) +
                                         0.15 * std::sin(2.0 * kPi * 1019.0 * time));
        }
    }

    FilterBank bank;
    Reverb reverb(0.5f, kRate);
    std::vector<double> timings;
    timings.reserve(repetitions);
    double magnitude = 0.0;
    for (int iteration = -1; iteration < repetitions; ++iteration) {
#ifdef LASS_BENCH_WITH_CUDA
        const auto callsBefore = lass_cuda::successfulLPCombCalls();
#endif
        const auto start = std::chrono::steady_clock::now();
        auto output = workload.suite == "filter"
            ? bank.process(input)
            : std::unique_ptr<MultiTrack>(&reverb.do_reverb_MultiTrack(input));
        const auto stop = std::chrono::steady_clock::now();
#ifdef LASS_BENCH_WITH_CUDA
        if (lass_cuda::successfulLPCombCalls() - callsBefore != static_cast<std::uint64_t>(workload.channels))
            throw std::runtime_error(std::string(workload.name) + " fell back to CPU comb filtering");
#endif
        magnitude = sampledMagnitude(*output, workload, count);
        if (iteration >= 0)
            timings.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    }
    std::sort(timings.begin(), timings.end());
    const auto middle = timings.size() / 2;
    const auto median = timings.size() % 2 == 0
        ? (timings[middle - 1] + timings[middle]) / 2.0
        : timings[middle];

#ifdef LASS_BENCH_WITH_CUDA
    constexpr const char* backend = "cuda";
#else
    constexpr const char* backend = "cpu";
#endif
    std::cout << workload.name << ',' << workload.suite << ',' << workload.seconds << ','
              << workload.channels << ",0," << count << ',' << backend << ',' << repetitions << ','
              << std::fixed << std::setprecision(3) << median << ','
              << std::setprecision(6) << magnitude << '\n' << std::flush;
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::string_view suite = "all";
        int repetitions = 3;
        bool quick = false;
        bool large = false;
        for (int i = 1; i < argc; ++i) {
            const std::string_view option = argv[i];
            if (option == "--quick") {
                quick = true;
            } else if (option == "--large") {
                large = true;
            } else if (option.starts_with("--suite=")) {
                suite = option.substr(8);
                if (suite != "all" && suite != "filter" && suite != "reverb")
                    throw std::invalid_argument("Expected --suite=all, filter, or reverb");
            } else if (option.starts_with("--repetitions=")) {
                const auto count = option.substr(14);
                if (count.empty() || count.find_first_not_of("0123456789") != count.npos)
                    throw std::invalid_argument("--repetitions must be a positive integer");
                const auto parsed = std::stol(std::string(count));
                if (parsed < 1 || parsed > 100)
                    throw std::invalid_argument("--repetitions must be between 1 and 100");
                repetitions = static_cast<int>(parsed);
            } else {
                throw std::invalid_argument("Unknown option " + std::string(option));
            }
        }
        if (quick && large) throw std::invalid_argument("Choose one of --quick and --large");

#ifdef LASS_BENCH_WITH_CUDA
        if (!lass_cuda::hasUsableGpu()) throw std::runtime_error("No usable CUDA device");
#endif
        Track::setAmplitudeTracking(false);
        std::cout << "case,suite,seconds,channels,partials,samples_per_channel,"
                     "backend,repetitions,median_ms,sampled_magnitude\n";
        for (const auto& workload : kWorkloads) {
            if (workload.large && !large) continue;
            if ((suite == "all" || suite == workload.suite) && (!quick || workload.quick))
                runWorkload(workload, repetitions);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "LPComb benchmark failed. " << error.what() << '\n';
        return 1;
    }
}
