// SPDX-License-Identifier: GPL-2.0-or-later
#include "BiquadCuda.h"
#include "../SampleComparison.h"
#include "BiQuadFilter.h"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace {

using lass_cuda_test::kAbsoluteTolerance;
using lass_cuda_test::SampleComparison;

std::vector<float> makeInput(std::size_t count, float phase) {
    std::vector<float> samples(count);
    for (std::size_t i = 0; i < count; ++i)
        samples[i] = 0.3f * std::sin(static_cast<float>(i) * 0.019f + phase)
                   + (i % 311 == 0 ? 0.8f : 0.0f);
    return samples;
}

bool checkBackend(std::string_view name, const std::vector<float>& input,
                  lass_cuda::BiquadCoefficients c,
                  double absoluteTolerance = kAbsoluteTolerance) {
    std::vector<float> gpu(input.size());
    if (!lass_cuda::filterBiquad(input.data(), gpu.data(), input.size(), c)) {
        std::cerr << name << " FAIL loading or running the CUDA backend\n";
        return false;
    }
    float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;
    SampleComparison comparison(name, absoluteTolerance);
    for (std::size_t i = 0; i < input.size(); ++i) {
        const float expected = c.b0 * input[i] + c.b1 * x1 + c.b2 * x2
                             - c.a1 * y1 - c.a2 * y2;
        comparison.add(expected, gpu[i]);
        x2 = x1; x1 = input[i];
        y2 = y1; y1 = expected;
    }
    return comparison.report();
}

bool checkMultitrack(const std::vector<float>& first,
                     const std::vector<float>& second) {
    MultiTrack input;
    for (const auto* samples : {&first, &second}) {
        if (samples == &second)
            input.add(new Track(new SoundSample(0, 44100)));
        auto wave = std::make_unique<SoundSample>(samples->size(), 48000);
        for (std::size_t i = 0; i < samples->size(); ++i)
            (*wave)[i] = (*samples)[i];
        input.add(new Track(wave.release()));
    }

    BiQuadFilter filter(0, 0.0f, 2000.0f, 48000.0f, 1.0f);
    const auto callsBefore = lass_cuda::successfulFilterCalls();
    std::unique_ptr<MultiTrack> actual(&filter.do_filter_MultiTrack(input));
    if (lass_cuda::successfulFilterCalls() - callsBefore != 2) {
        std::cerr << "Multitrack test FAIL expected two completed GPU channels\n";
        return false;
    }
    if (actual->size() != 3) {
        std::cerr << "Multitrack test FAIL output channel count differs from the input\n";
        return false;
    }
    const char* channelNames[] = {"multitrack_channel_0", "multitrack_empty", "multitrack_channel_2"};
    bool passed = true;
    for (int channel = 0; channel < input.size(); ++channel) {
        BiQuadFilter reference(0, 0.0f, 2000.0f, 48000.0f, 1.0f);
        SoundSample& wave = input.get(channel)->getWave();
        SoundSample& result = actual->get(channel)->getWave();
        const char* name = channelNames[channel];
        if (result.getSampleCount() != wave.getSampleCount() ||
            result.getSamplingRate() != wave.getSamplingRate()) {
            std::cerr << name << " FAIL output sample count or sample rate differs\n";
            passed = false;
            continue;
        }
        if (wave.getSampleCount() == 0) continue;
        SampleComparison comparison(name);
        for (m_sample_count_type i = 0; i < wave.getSampleCount(); ++i)
            comparison.add(reference.do_filter(wave[i]), result[i]);
        if (!comparison.report()) passed = false;
    }
    return passed;
}

} // namespace

int main() {
    if (!lass_cuda::hasUsableGpu()) {
        std::cout << "No usable CUDA device; GPU test skipped\n";
        return 77;
    }
    const auto first = makeInput(65539, 0.0f); // includes a short final chunk
    const auto second = makeInput(130067, 0.7f);
    const lass_cuda::BiquadCoefficients probe{0.2f, 0.1f, 0.05f, -0.4f, 0.12f};
    // This near-unit-pole case amplifies float rounding across chunks.
    const lass_cuda::BiquadCoefficients nearPole{
        0.001f, 0.002f, 0.001f, -1.98f, 0.9801f};
    const bool moderatePassed = checkBackend("moderate_feedback", first, probe);
    const bool repeatedPolePassed = checkBackend("repeated_pole", second,
                                                {0.1f, 0.05f, 0.02f, -1.8f, 0.81f});
    const bool nearPolePassed = checkBackend("near_unit_pole", first, nearPole, 0.001);
    const bool longPassed = checkBackend("long_near_unit_pole", makeInput(1048583, 0.2f),
                                         nearPole, 0.001);
    const bool multitrackPassed = checkMultitrack(first, second);
    return moderatePassed && repeatedPolePassed && nearPolePassed && longPassed && multitrackPassed ? 0 : 1;
}
