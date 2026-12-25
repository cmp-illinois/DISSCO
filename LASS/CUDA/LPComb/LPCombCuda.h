// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "../CudaRuntime.h"

#include <cstddef>
#include <cstdint>

namespace lass_cuda {

struct LPCombState {
    float gain;
    float lowPassGain;
    float lowPassState;
    float* delayLine;
    std::size_t delay;
    std::size_t cursor; // Oldest entry and next write position in the delay line.
};

// Process one input channel through a bank of independent combs and average
// their outputs. Filter state is updated only after all CUDA work succeeds.
// Input, output, and the delay lines are distinct host buffers. On failure the
// caller can rerun from the original state and overwrite the output buffer.
bool filterLPCombBank(const float* input, float* output, std::size_t count,
                     LPCombState* filters, std::size_t filterCount);

std::uint64_t successfulLPCombCalls();

} // namespace lass_cuda
