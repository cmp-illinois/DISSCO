// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace lass_cuda {

// Check the driver and select an accessible device for the calling thread.
bool hasUsableGpu();

} // namespace lass_cuda
