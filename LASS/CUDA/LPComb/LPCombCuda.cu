// SPDX-License-Identifier: GPL-2.0-or-later
#include "LPCombCuda.h"
#include "../CudaRuntime.cuh"

#include <cub/block/block_scan.cuh>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <new>
#include <vector>

namespace lass_cuda {
namespace {

constexpr int kCombThreads = 128;
constexpr int kMixThreads = 256;
std::atomic<std::uint64_t> completedBanks{0};

struct DeviceComb {
    std::size_t offset, delay, cursor;
    float gain, lowPassGain, lowPassState;
};

// A run of delayed samples maps an incoming low-pass state to scale * state + offset.
struct Affine {
    float scale, offset;
};

struct Compose {
    __device__ Affine operator()(Affine earlier, Affine later) const {
        return {later.scale * earlier.scale, later.scale * earlier.offset + later.offset};
    }
};

using CombScan = cub::BlockScan<Affine, kCombThreads>;

__device__ std::size_t ringIndex(std::size_t index, DeviceComb filter) {
    const auto position = filter.cursor + index;
    return position < filter.delay ? position : position - filter.delay;
}

__global__ void processCombs(const float* input, float* outputs, std::size_t count,
                             float* histories, DeviceComb* filters, bool cacheHistory) {
    extern __shared__ float sharedHistory[];
    __shared__ CombScan::TempStorage scanStorage;
    __shared__ float lastLowPassState;

    const DeviceComb filter = filters[blockIdx.x];
    float* const deviceHistory = histories + filter.offset;
    float* const history = cacheHistory ? sharedHistory : deviceHistory;
    if (cacheHistory) {
        for (std::size_t i = threadIdx.x; i < filter.delay; i += blockDim.x)
            history[i] = deviceHistory[i];
        __syncthreads();
    }
    float* output = outputs + static_cast<std::size_t>(blockIdx.x) * count;
    float incoming = filter.lowPassState;
    for (std::size_t start = 0; start < count;) {
        const auto remaining = count - start;
        const auto width = filter.delay < remaining ? filter.delay : remaining;
        const auto itemsPerThread = 1 + (width - 1) / kCombThreads;
        const auto first = threadIdx.x * itemsPerThread;
        const auto end = first + itemsPerThread < width ? first + itemsPerThread : width;

        // The delayed outputs are already known. Write them in contiguous
        // warp-sized groups before replacing the ring entries with feedback.
        for (std::size_t i = threadIdx.x; i < width; i += blockDim.x)
            output[start + i] = history[ringIndex(i, filter)];

        // These delayed samples are already in the ring. A scan provides
        // the low-pass state entering each thread's consecutive slice.
        Affine summary{1.0f, 0.0f};
        for (auto i = first; i < end; ++i) {
            summary.offset = history[ringIndex(i, filter)] + filter.lowPassGain * summary.offset;
            summary.scale *= filter.lowPassGain;
        }
        Affine prefix;
        CombScan(scanStorage).ExclusiveScan(summary, prefix, Affine{1.0f, 0.0f}, Compose{});
        __syncthreads();

        float state = prefix.scale * incoming + prefix.offset;
        for (auto i = first; i < end; ++i) {
            const auto index = ringIndex(i, filter);
            const float delayed = history[index];
            state = delayed + filter.lowPassGain * state;
            history[index] = input[start + i] + filter.gain * state;
        }
        if (first < end && end == width) lastLowPassState = state;
        __syncthreads();
        incoming = lastLowPassState;
        __syncthreads();

        // Each full window advances by one complete turn of the delay line.
        start += width;
    }
    if (cacheHistory) {
        for (std::size_t i = threadIdx.x; i < filter.delay; i += blockDim.x)
            deviceHistory[i] = history[i];
    }
    if (threadIdx.x == 0) filters[blockIdx.x].lowPassState = incoming;
}

__global__ void averageCombs(const float* inputs, float* output, std::size_t count,
                             std::size_t filterCount) {
    const auto sample = static_cast<std::size_t>(blockIdx.x) * blockDim.x + threadIdx.x;
    if (sample >= count) return;
    float sum = inputs[sample];
    for (std::size_t filter = 1; filter < filterCount; ++filter)
        sum += inputs[filter * count + sample];
    output[sample] = sum / static_cast<float>(filterCount);
}

} // namespace

std::uint64_t successfulLPCombCalls() {
    return completedBanks.load(std::memory_order_relaxed);
}

bool filterLPCombBank(const float* input, float* output, std::size_t count,
                     LPCombState* filters, std::size_t filterCount) try {
    constexpr auto maxFloats = std::numeric_limits<std::size_t>::max() / sizeof(float);
    if (count == 0) return true;
    if (!input || !output || !filters || filterCount == 0 || count > maxFloats / filterCount ||
        filterCount > std::numeric_limits<std::size_t>::max() / sizeof(DeviceComb) ||
        !hasUsableGpu()) return false;

    int device;
    cudaDeviceProp properties{};
    if (cudaGetDevice(&device) != cudaSuccess ||
        cudaGetDeviceProperties(&properties, device) != cudaSuccess) return false;
    const auto mixBlocks = 1 + (count - 1) / kMixThreads;
    const auto gridLimit = static_cast<std::size_t>(properties.maxGridSize[0]);
    if (filterCount > gridLimit || mixBlocks > gridLimit) return false;

    std::vector<DeviceComb> parameters;
    parameters.reserve(filterCount);
    std::size_t historySize = 0;
    std::size_t longestDelay = 0;
    for (std::size_t i = 0; i < filterCount; ++i) {
        const auto& filter = filters[i];
        if (!filter.delayLine || filter.cursor >= filter.delay || filter.delay > maxFloats - historySize ||
            !std::isfinite(filter.lowPassState) ||
            !(std::abs(filter.gain) + std::abs(filter.lowPassGain) < 1.0f)) return false;
        parameters.push_back({historySize, filter.delay, filter.cursor, filter.gain,
                              filter.lowPassGain, filter.lowPassState});
        historySize += filter.delay;
        longestDelay = std::max(longestDelay, filter.delay);
    }
    std::vector<float> histories(historySize);
    for (std::size_t i = 0; i < filterCount; ++i)
        std::copy_n(filters[i].delayLine, filters[i].delay, histories.data() + parameters[i].offset);

    DeviceWorkspace workspace;
    const auto inputRegion = workspace.reserve<float>(count);
    const auto outputRegion = workspace.reserve<float>(count);
    const auto combRegion = workspace.reserve<float>(count * filterCount);
    const auto historyRegion = workspace.reserve<float>(historySize);
    const auto parameterRegion = workspace.reserve<DeviceComb>(filterCount);
    CudaStream stream;
    if (!workspace.allocate() || !stream.create()) return false;

    auto* deviceInput = workspace.get(inputRegion);
    auto* deviceOutput = workspace.get(outputRegion);
    auto* deviceCombs = workspace.get(combRegion);
    auto* deviceHistories = workspace.get(historyRegion);
    auto* deviceParameters = workspace.get(parameterRegion);

    const auto sampleBytes = count * sizeof(float);
    const auto historyBytes = historySize * sizeof(float);
    const auto parameterBytes = filterCount * sizeof(DeviceComb);
    if (cudaMemcpyAsync(deviceInput, input, sampleBytes, cudaMemcpyHostToDevice,
                        stream.get()) != cudaSuccess ||
        cudaMemcpyAsync(deviceHistories, histories.data(), historyBytes, cudaMemcpyHostToDevice,
                        stream.get()) != cudaSuccess ||
        cudaMemcpyAsync(deviceParameters, parameters.data(), parameterBytes, cudaMemcpyHostToDevice,
                        stream.get()) != cudaSuccess) return false;

    const auto delayBytes = longestDelay * sizeof(float);
    constexpr auto scanBytes = sizeof(CombScan::TempStorage) + 256;
    const bool cacheHistory = properties.sharedMemPerBlock >= scanBytes &&
                              delayBytes <= properties.sharedMemPerBlock - scanBytes;
    const auto sharedBytes = cacheHistory ? delayBytes : 0;
    processCombs<<<static_cast<unsigned int>(filterCount), kCombThreads, sharedBytes, stream.get()>>>(
        deviceInput, deviceCombs, count, deviceHistories, deviceParameters, cacheHistory);
    if (cudaGetLastError() != cudaSuccess) return false;
    averageCombs<<<static_cast<unsigned int>(mixBlocks), kMixThreads, 0, stream.get()>>>(
        deviceCombs, deviceOutput, count, filterCount);
    if (cudaGetLastError() != cudaSuccess ||
        cudaMemcpyAsync(output, deviceOutput, sampleBytes, cudaMemcpyDeviceToHost,
                        stream.get()) != cudaSuccess ||
        cudaMemcpyAsync(histories.data(), deviceHistories, historyBytes, cudaMemcpyDeviceToHost,
                        stream.get()) != cudaSuccess ||
        cudaMemcpyAsync(parameters.data(), deviceParameters, parameterBytes, cudaMemcpyDeviceToHost,
                        stream.get()) != cudaSuccess ||
        cudaStreamSynchronize(stream.get()) != cudaSuccess) return false;

    for (std::size_t i = 0; i < filterCount; ++i) {
        auto& filter = filters[i];
        std::copy_n(histories.data() + parameters[i].offset, filter.delay, filter.delayLine);
        filter.cursor = (filter.cursor + count % filter.delay) % filter.delay;
        filter.lowPassState = parameters[i].lowPassState;
    }
    completedBanks.fetch_add(1, std::memory_order_relaxed);
    return true;
} catch (const std::bad_alloc&) {
    return false;
}

} // namespace lass_cuda
