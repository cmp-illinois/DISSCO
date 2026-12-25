// SPDX-License-Identifier: GPL-2.0-or-later
#include "../SampleComparison.h"
#include "LPCombFilter.h"
#include "Reverb.h"

#ifdef LASS_TEST_LPCOMB_WITH_CUDA
#include "LPCombCuda.h"
#endif

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {

using lass_cuda_test::SampleComparison;
constexpr m_rate_type kRate = 48000;

#ifdef LASS_TEST_LPCOMB_WITH_CUDA
constexpr bool kExpectGpu = true;
#else
constexpr bool kExpectGpu = false;
#endif

std::uint64_t gpuCalls() {
#ifdef LASS_TEST_LPCOMB_WITH_CUDA
    return lass_cuda::successfulLPCombCalls();
#else
    return 0;
#endif
}

bool checkGpuCalls(const char* name, std::uint64_t before, std::uint64_t expected) {
    const auto completed = gpuCalls() - before;
    if (completed == expected) return true;
    std::cerr << name << " expected " << expected << " CUDA bank calls, got " << completed << '\n';
    return false;
}

float inputSample(m_sample_count_type index, float phase) {
    return 0.25f * std::sin(static_cast<float>(index) * 0.02f + phase) +
           (index % 197 == 0 ? 0.75f : 0.0f);
}

#ifdef LASS_TEST_LPCOMB_WITH_CUDA
bool checkKernel(const char* name, long delay, float gain, float lowPassGain, long count) {
    std::vector<float> input(count, 0.0f), output(count), history(delay, 0.0f);
    input.front() = 1.0f;
    lass_cuda::LPCombState state{gain, lowPassGain, 0.0f, history.data(), history.size(), 0};
    if (!lass_cuda::filterLPCombBank(input.data(), output.data(), input.size(), &state, 1)) {
        std::cerr << name << " could not complete the CUDA kernel\n";
        return false;
    }

    LPCombFilter cpu(gain, delay, lowPassGain);
    SampleComparison comparison(name);
    for (long i = 0; i < count; ++i)
        comparison.add(cpu.do_filter(input[i]), output[i]);
    return comparison.report();
}
#endif

bool checkStreamingBank() {
    constexpr long delays[] = {129, 255, 512, 2400, 2677, 3744};
    std::array<std::unique_ptr<LPCombFilter>, std::size(delays)> cpu, actual;
    std::array<LPCombFilter*, std::size(delays)> bank;
    for (std::size_t i = 0; i < bank.size(); ++i) {
        const float gain = i == 0 ? 0.025f : 0.48f;
        const float lowPass = i == 0 ? 0.97f : (i == 1 ? -0.23f : 0.1f);
        cpu[i] = std::make_unique<LPCombFilter>(gain, delays[i], lowPass);
        actual[i] = std::make_unique<LPCombFilter>(gain, delays[i], lowPass);
        bank[i] = actual[i].get();
    }

    struct Buffer {
        const char* name;
        long count;
        bool eligible;
    };
    constexpr Buffer buffers[] = {
        {"stream_cpu_warmup", 313, false},
        {"stream_below_threshold", 32767, false},
        {"stream_at_threshold", 32768, true},
        {"stream_second_long_buffer", 48007, true},
        {"stream_cpu_continuation", 5671, false},
    };
    LPCombFilter::do_filter_bank_buffer(bank.data(), bank.size(), nullptr, nullptr, 0);
    long offset = 0;
    bool passed = true;
    for (const auto& buffer : buffers) {
        std::vector<float> input(buffer.count), output(buffer.count);
        for (long i = 0; i < buffer.count; ++i) input[i] = inputSample(offset + i, 0.3f);
        const auto before = gpuCalls();
        LPCombFilter::do_filter_bank_buffer(bank.data(), bank.size(), input.data(),
                                            output.data(), buffer.count);
        const bool backendPassed = checkGpuCalls(buffer.name, before, kExpectGpu && buffer.eligible);
        SampleComparison comparison(buffer.name);
        for (long i = 0; i < buffer.count; ++i) {
            float sum = cpu.front()->do_filter(input[i]);
            for (std::size_t filter = 1; filter < cpu.size(); ++filter)
                sum += cpu[filter]->do_filter(input[i]);
            comparison.add(sum / static_cast<float>(cpu.size()), output[i]);
        }
        if (!comparison.report() || !backendPassed) passed = false;
        offset += buffer.count;
    }
    return passed;
}

bool checkReverb() {
    constexpr long count = 48007;
    constexpr int channels = 2;
    Track::setAmplitudeTracking(false);
    MultiTrack input(channels, count, kRate);
    for (int channel = 0; channel < channels; ++channel) {
        auto& wave = input.get(channel)->getWave();
        for (long i = 0; i < count; ++i) wave[i] = inputSample(i, 0.6f * channel);
    }

    Reverb actual(0.5f, kRate);
    Reverb cpu(0.5f, kRate);
    for (auto* reverb : {&actual, &cpu}) {
        reverb->getEnvelope()->setPoint(0, {0.0f, 0.2f});
        reverb->getEnvelope()->setPoint(1, {1.0f, 0.8f});
    }
    SoundSample empty(0, kRate);
    std::unique_ptr<SoundSample> emptyResult(actual.do_reverb_SoundSample(&empty));
    if (emptyResult->getSampleCount() != 0 || emptyResult->getSamplingRate() != kRate)
        return false;

    const auto before = gpuCalls();
    std::unique_ptr<MultiTrack> output(&actual.do_reverb_MultiTrack(input));
    if (!checkGpuCalls("reverb_multitrack", before, kExpectGpu ? channels : 0) ||
        output->size() != channels) return false;
    bool passed = true;
    for (int channel = 0; channel < channels; ++channel) {
        auto& track = *output->get(channel);
        auto& wave = input.get(channel)->getWave();
        auto& observed = track.getWave();
        if (track.hasAmp() || observed.getSampleCount() != count || observed.getSamplingRate() != kRate)
            return false;
        SampleComparison comparison("reverb_channel_" + std::to_string(channel));
        for (long i = 0; i < count; ++i) {
#ifdef __APPLE__
            const float position = static_cast<float>(i) * (1.0f / count);
#else
            const float position = static_cast<float>(i) / count;
#endif
            comparison.add(cpu.do_reverb(wave[i], position), observed[i]);
        }
        if (!comparison.report()) passed = false;
        cpu.reset();
    }
    return passed;
}

} // namespace

int main() {
#ifdef LASS_TEST_LPCOMB_WITH_CUDA
    if (!lass_cuda::hasUsableGpu()) {
        std::cout << "No usable CUDA device. GPU test skipped\n";
        return 77;
    }
    const bool shortDelayPassed = checkKernel("impulse_delay_1", 1, 0.4f, 0.3f, 29);
    const bool longDelayPassed = checkKernel("impulse_near_unit_lowpass", 257, 0.02f, 0.97f, 1804);
    const bool globalDelayPassed = checkKernel("impulse_large_delay", 20011, 0.4f, 0.3f, 40029);
#else
    const bool shortDelayPassed = true;
    const bool longDelayPassed = true;
    const bool globalDelayPassed = true;
#endif
    const bool bankPassed = checkStreamingBank();
    const bool reverbPassed = checkReverb();
    return shortDelayPassed && longDelayPassed && globalDelayPassed && bankPassed && reverbPassed ? 0 : 1;
}
