// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cuda_runtime.h>

#include <cstddef>
#include <limits>

namespace lass_cuda {

template <typename T>
class DeviceBuffer {
public:
    DeviceBuffer() = default;
    DeviceBuffer(const DeviceBuffer&) = delete;
    DeviceBuffer& operator=(const DeviceBuffer&) = delete;
    ~DeviceBuffer() { if (data_) cudaFree(data_); }

    bool allocate(std::size_t count) {
        return cudaMalloc(reinterpret_cast<void**>(&data_), count * sizeof(T))
            == cudaSuccess;
    }
    T* get() const { return data_; }

private:
    T* data_ = nullptr;
};

// Reserve aligned regions before making a single device allocation.
class DeviceWorkspace {
public:
    template <typename T>
    struct Region { std::size_t offset; };

    template <typename T>
    Region<T> reserve(std::size_t count) {
        const auto padding = (alignof(T) - size_ % alignof(T)) % alignof(T);
        constexpr auto maxBytes = std::numeric_limits<std::size_t>::max();
        if (padding > maxBytes - size_ || count > (maxBytes - size_ - padding) / sizeof(T)) {
            fits_ = false;
            return {0};
        }
        const auto offset = size_ + padding;
        size_ = offset + count * sizeof(T);
        return {offset};
    }

    bool allocate() { return fits_ && storage_.allocate(size_); }

    template <typename T>
    T* get(Region<T> region) const {
        return reinterpret_cast<T*>(storage_.get() + region.offset);
    }

private:
    DeviceBuffer<unsigned char> storage_;
    std::size_t size_ = 0;
    bool fits_ = true;
};

class CudaStream {
public:
    CudaStream() = default;
    CudaStream(const CudaStream&) = delete;
    CudaStream& operator=(const CudaStream&) = delete;
    ~CudaStream() {
        if (stream_) {
            cudaStreamSynchronize(stream_);
            cudaStreamDestroy(stream_);
        }
    }

    bool create() {
        return cudaStreamCreateWithFlags(&stream_, cudaStreamNonBlocking)
            == cudaSuccess;
    }
    cudaStream_t get() const { return stream_; }

private:
    cudaStream_t stream_ = nullptr;
};

} // namespace lass_cuda
