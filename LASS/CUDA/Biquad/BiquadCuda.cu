// SPDX-License-Identifier: GPL-2.0-or-later
#include "BiquadCuda.h"
#include "../CudaRuntime.cuh"

#include <cub/block/block_load.cuh>
#include <cub/block/block_scan.cuh>
#include <cub/block/block_store.cuh>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <new>
#include <vector>

namespace lass_cuda {
namespace {

constexpr int kTileThreads = 128;
constexpr int kSliceSamples = 8;
constexpr int kTileSamples = kTileThreads * kSliceSamples;
constexpr std::size_t kBatchSamples = 16 * 1024 * 1024;
std::atomic<std::uint64_t> completedFilters{0};

struct State {
    double previous, previous2;
};

struct Matrix {
    double m00, m01, m10, m11;
};

struct Transition {
    Matrix matrix;
    State offset;
};

struct Tile {
    std::size_t start, channelStart;
    int count;
};

struct ChannelTiles {
    std::size_t begin, end;
};

using Load = cub::BlockLoad<float, kTileThreads, kSliceSamples, cub::BLOCK_LOAD_WARP_TRANSPOSE>;
using Store = cub::BlockStore<float, kTileThreads, kSliceSamples, cub::BLOCK_STORE_WARP_TRANSPOSE>;
using Scan = cub::BlockScan<Transition, kTileThreads>;

__host__ __device__ Matrix multiply(Matrix left, Matrix right) {
    return {left.m00 * right.m00 + left.m01 * right.m10,
            left.m00 * right.m01 + left.m01 * right.m11,
            left.m10 * right.m00 + left.m11 * right.m10,
            left.m10 * right.m01 + left.m11 * right.m11};
}

__device__ State advance(Matrix matrix, State state, State offset) {
    return {matrix.m00 * state.previous + matrix.m01 * state.previous2 + offset.previous,
            matrix.m10 * state.previous + matrix.m11 * state.previous2 + offset.previous2};
}

struct Compose {
    __device__ Transition operator()(Transition earlier, Transition later) const {
        return {multiply(later.matrix, earlier.matrix),
                advance(later.matrix, earlier.offset, later.offset)};
    }
};

template <bool saveSamples>
__device__ State filterSlice(float (&samples)[kSliceSamples], const float* input,
                             Tile tile, BiquadCoefficients c, State initial) {
    const auto first = static_cast<int>(threadIdx.x) * kSliceSamples;
    const int remaining = tile.count - first;
    if (remaining <= 0) return initial;
    const auto start = tile.start + first;
    const auto preceding = start - tile.channelStart;
    float x1 = preceding > 0 ? input[start - 1] : 0.0f;
    float x2 = preceding > 1 ? input[start - 2] : 0.0f;
    float y1 = static_cast<float>(initial.previous);
    float y2 = static_cast<float>(initial.previous2);

    #pragma unroll
    for (int i = 0; i < kSliceSamples; ++i) {
        if (i >= remaining) break;
        const float x = samples[i];
        const float y = c.b0 * x + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        if constexpr (saveSamples) samples[i] = y;
    }
    return {y1, y2};
}

// The scan finds the offset added by the samples before each slice when the
// tile starts from zero history. Full tiles share the same matrix.
__global__ void summarizeTiles(const float* input, const Tile* tiles, BiquadCoefficients c,
                               Matrix sliceMatrix, State* tileStates, State* sliceOffsets) {
    union Storage {
        Load::TempStorage load;
        Scan::TempStorage scan;
    };
    __shared__ Storage storage;

    const Tile tile = tiles[blockIdx.x];
    float samples[kSliceSamples];
    Load(storage.load).Load(input + tile.start, samples, tile.count, 0.0f);
    __syncthreads();
    const State local = filterSlice<false>(samples, input, tile, c, {0.0, 0.0});
    const Transition identity{{1.0, 0.0, 0.0, 1.0}, {0.0, 0.0}};
    Transition prefix, aggregate;
    Scan(storage.scan).ExclusiveScan({sliceMatrix, local}, prefix, identity, Compose{}, aggregate);
    const auto slice = static_cast<std::size_t>(blockIdx.x) * kTileThreads + threadIdx.x;
    sliceOffsets[slice] = prefix.offset;
    if (threadIdx.x == 0) tileStates[blockIdx.x] = aggregate.offset;
}

// Only tile boundaries are sequential within a channel. At most the final
// tile is partial, and there is no tile whose start depends on its end.
__global__ void scanTileStates(const ChannelTiles* channelTiles, std::size_t channelCount,
                               Matrix tileMatrix, State* tileStates) {
    const auto channel = static_cast<std::size_t>(blockIdx.x) * blockDim.x + threadIdx.x;
    if (channel >= channelCount) return;
    const ChannelTiles range = channelTiles[channel];
    State state{0.0, 0.0};
    for (auto tile = range.begin; tile < range.end; ++tile) {
        const State offset = tileStates[tile];
        tileStates[tile] = state;
        state = advance(tileMatrix, state, offset);
    }
}

__global__ void filterTiles(const float* input, float* output, const Tile* tiles,
                            BiquadCoefficients c, const Matrix* prefixes,
                            const State* tileStates, const State* sliceOffsets) {
    union Storage {
        Load::TempStorage load;
        Store::TempStorage store;
    };
    __shared__ Storage storage;

    const Tile tile = tiles[blockIdx.x];
    const auto slice = static_cast<std::size_t>(blockIdx.x) * kTileThreads + threadIdx.x;
    float samples[kSliceSamples];
    Load(storage.load).Load(input + tile.start, samples, tile.count, 0.0f);
    __syncthreads();
    const State initial = advance(prefixes[threadIdx.x], tileStates[blockIdx.x], sliceOffsets[slice]);
    filterSlice<true>(samples, input, tile, c, initial);
    Store(storage.store).Store(output + tile.start, samples, tile.count);
}

using PrefixMatrices = std::array<Matrix, kTileThreads + 1>;

bool buildMatrices(BiquadCoefficients c, PrefixMatrices& prefixes) {
    const Matrix sample{-static_cast<double>(c.a1), -static_cast<double>(c.a2), 1.0, 0.0};
    const Matrix identity{1.0, 0.0, 0.0, 1.0};
    Matrix slice = identity;
    for (int i = 0; i < kSliceSamples; ++i) slice = multiply(sample, slice);
    prefixes.front() = identity;
    for (std::size_t i = 1; i < prefixes.size(); ++i) {
        const Matrix matrix = multiply(slice, prefixes[i - 1]);
        if (!(std::isfinite(matrix.m00) && std::isfinite(matrix.m01) &&
              std::isfinite(matrix.m10) && std::isfinite(matrix.m11))) return false;
        prefixes[i] = matrix;
    }
    return true;
}

bool runBatch(const BiquadChannel* channels, std::size_t channelCount,
              BiquadCoefficients coefficients, const PrefixMatrices& prefixes,
              std::size_t gridLimit) {
    constexpr auto maxFloats = std::numeric_limits<std::size_t>::max() / sizeof(float);
    std::vector<Tile> tiles;
    std::vector<ChannelTiles> ranges;
    ranges.reserve(channelCount);
    std::size_t samples = 0;
    for (std::size_t channel = 0; channel < channelCount; ++channel) {
        const auto count = channels[channel].count;
        if (count > maxFloats - samples) return false;
        const auto firstTile = tiles.size();
        for (std::size_t start = 0; start < count;) {
            const auto width = std::min<std::size_t>(kTileSamples, count - start);
            tiles.push_back({samples + start, samples, static_cast<int>(width)});
            start += width;
        }
        ranges.push_back({firstTile, tiles.size()});
        samples += count;
    }
    const auto scanBlocks = 1 + (channelCount - 1) / kTileThreads;
    if (tiles.size() > gridLimit || scanBlocks > gridLimit ||
        tiles.size() > std::numeric_limits<std::size_t>::max() / kTileThreads) return false;

    DeviceWorkspace workspace;
    const auto inputRegion = workspace.reserve<float>(samples);
    const auto outputRegion = workspace.reserve<float>(samples);
    const auto tileRegion = workspace.reserve<Tile>(tiles.size());
    const auto rangeRegion = workspace.reserve<ChannelTiles>(ranges.size());
    const auto tileStateRegion = workspace.reserve<State>(tiles.size());
    const auto sliceRegion = workspace.reserve<State>(tiles.size() * kTileThreads);
    const auto matrixRegion = workspace.reserve<Matrix>(kTileThreads);
    CudaStream stream;
    if (!workspace.allocate() || !stream.create()) return false;

    auto* deviceInput = workspace.get(inputRegion);
    auto* deviceOutput = workspace.get(outputRegion);
    auto* deviceTiles = workspace.get(tileRegion);
    auto* deviceRanges = workspace.get(rangeRegion);
    auto* deviceTileStates = workspace.get(tileStateRegion);
    auto* deviceSliceOffsets = workspace.get(sliceRegion);
    auto* devicePrefixes = workspace.get(matrixRegion);
    const auto cudaStream = stream.get();
    if (cudaMemcpyAsync(deviceTiles, tiles.data(), tiles.size() * sizeof(Tile),
                        cudaMemcpyHostToDevice, cudaStream) != cudaSuccess ||
        cudaMemcpyAsync(deviceRanges, ranges.data(), ranges.size() * sizeof(ChannelTiles),
                        cudaMemcpyHostToDevice, cudaStream) != cudaSuccess ||
        cudaMemcpyAsync(devicePrefixes, prefixes.data(), kTileThreads * sizeof(Matrix),
                        cudaMemcpyHostToDevice, cudaStream) != cudaSuccess) return false;

    std::size_t offset = 0;
    for (std::size_t channel = 0; channel < channelCount; ++channel) {
        const auto& data = channels[channel];
        if (cudaMemcpyAsync(deviceInput + offset, data.input, data.count * sizeof(float),
                            cudaMemcpyHostToDevice, cudaStream) != cudaSuccess) return false;
        offset += data.count;
    }

    const auto blocks = static_cast<unsigned int>(tiles.size());
    summarizeTiles<<<blocks, kTileThreads, 0, cudaStream>>>(
        deviceInput, deviceTiles, coefficients, prefixes[1], deviceTileStates, deviceSliceOffsets);
    if (cudaGetLastError() != cudaSuccess) return false;
    scanTileStates<<<static_cast<unsigned int>(scanBlocks), kTileThreads, 0, cudaStream>>>(
        deviceRanges, channelCount, prefixes.back(), deviceTileStates);
    if (cudaGetLastError() != cudaSuccess) return false;
    filterTiles<<<blocks, kTileThreads, 0, cudaStream>>>(
        deviceInput, deviceOutput, deviceTiles, coefficients, devicePrefixes,
        deviceTileStates, deviceSliceOffsets);
    if (cudaGetLastError() != cudaSuccess) return false;

    offset = 0;
    for (std::size_t channel = 0; channel < channelCount; ++channel) {
        const auto& data = channels[channel];
        if (cudaMemcpyAsync(data.output, deviceOutput + offset, data.count * sizeof(float),
                            cudaMemcpyDeviceToHost, cudaStream) != cudaSuccess) return false;
        offset += data.count;
    }
    return cudaStreamSynchronize(cudaStream) == cudaSuccess;
}

} // namespace

std::uint64_t successfulFilterCalls() {
    return completedFilters.load(std::memory_order_relaxed);
}

bool filterBiquadChannels(const BiquadChannel* channels, std::size_t channelCount,
                         BiquadCoefficients coefficients) try {
    if (channelCount == 0) return true;
    if (!channels) return false;

    std::vector<BiquadChannel> nonempty;
    nonempty.reserve(channelCount);
    for (std::size_t i = 0; i < channelCount; ++i) {
        if (channels[i].count == 0) continue;
        if (!channels[i].input || !channels[i].output) return false;
        nonempty.push_back(channels[i]);
    }
    if (nonempty.empty()) return true;
    if (!hasUsableGpu()) return false;

    int device;
    cudaDeviceProp properties{};
    PrefixMatrices prefixes;
    if (cudaGetDevice(&device) != cudaSuccess ||
        cudaGetDeviceProperties(&properties, device) != cudaSuccess ||
        !buildMatrices(coefficients, prefixes)) return false;

    const auto gridLimit = static_cast<std::size_t>(properties.maxGridSize[0]);
    for (std::size_t first = 0; first < nonempty.size();) {
        auto end = first + 1;
        auto count = nonempty[first].count;
        // Keep multichannel scratch bounded. A single longer channel still
        // runs together so its history carries through the entire channel.
        while (end < nonempty.size() && count < kBatchSamples &&
               nonempty[end].count <= kBatchSamples - count) {
            count += nonempty[end].count;
            ++end;
        }
        if (!runBatch(nonempty.data() + first, end - first, coefficients, prefixes, gridLimit))
            return false;
        first = end;
    }
    completedFilters.fetch_add(nonempty.size(), std::memory_order_relaxed);
    return true;
} catch (const std::bad_alloc&) {
    return false;
}

bool filterBiquad(const float* input, float* output, std::size_t count,
                  BiquadCoefficients coefficients) {
    const BiquadChannel channel{input, output, count};
    return filterBiquadChannels(&channel, 1, coefficients);
}

} // namespace lass_cuda
