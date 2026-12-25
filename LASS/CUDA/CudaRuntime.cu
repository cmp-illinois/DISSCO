// SPDX-License-Identifier: GPL-2.0-or-later
#include "CudaRuntime.h"

#include <cuda_runtime.h>

namespace lass_cuda {

bool hasUsableGpu() {
    int deviceCount = 0;
    if (cudaGetDeviceCount(&deviceCount) != cudaSuccess) return false;
    for (int device = 0; device < deviceCount; ++device) {
        int computeMode = cudaComputeModeProhibited;
        if (cudaDeviceGetAttribute(&computeMode, cudaDevAttrComputeMode, device)
                != cudaSuccess || computeMode == cudaComputeModeProhibited)
            continue;
        if (cudaSetDevice(device) == cudaSuccess && cudaFree(nullptr) == cudaSuccess)
            return true;
    }
    return false;
}

} // namespace lass_cuda
