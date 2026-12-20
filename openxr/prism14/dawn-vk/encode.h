// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "prism.h"
#include <dawn/webgpu_cpp.h>
#include <utility>

namespace prism {
wgpu::CommandBuffer encodeFrame();
bool drawEncoded(const Frame&, const uint32_t indices[2], wgpu::CommandBuffer);
} // namespace prism
