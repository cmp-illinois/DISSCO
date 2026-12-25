// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef LASS_CUDA_BIQUAD_CUDA_H
#define LASS_CUDA_BIQUAD_CUDA_H

#include "../CudaRuntime.h"

#include <cstddef>
#include <cstdint>

namespace lass_cuda {

// Coefficients are normalized by a0, as in BiQuadFilter::do_filter.
struct BiquadCoefficients {
    float b0, b1, b2, a1, a2;
};

struct BiquadChannel {
    const float* input;
    float* output;
    std::size_t count;
};

// Number of nonempty channels completed on the GPU in this process. Benchmarks
// use this to verify that the CUDA-enabled build processed every channel.
std::uint64_t successfulFilterCalls();

// Returns false if no usable CUDA device exists or any CUDA operation fails.
// The caller may then recompute the entire channel on the CPU. Input and
// output are distinct host buffers of count floats; no filter state is kept.
bool filterBiquad(const float* input, float* output, std::size_t count,
                  BiquadCoefficients coefficients);

// Process independent channels with zero initial history. Empty channels are
// skipped. On failure, discard the outputs before rerunning on the CPU.
bool filterBiquadChannels(const BiquadChannel* channels, std::size_t channelCount,
                         BiquadCoefficients coefficients);

} // namespace lass_cuda

#endif
