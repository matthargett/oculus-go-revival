// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace prism {
inline Frame eyeData(const Frame& src,unsigned e){
    Frame dst=src;
    dst.opts[3]=float(e);
    // WebGPU UV.y is zero on the top row of the Vulkan image.
    // Prism's GLES WGSL interpolates down to up. Reverse the endpoints
    // so that the ray at the first row points up, as in native Vulkan.
    // Leave sampling coordinates untouched for all three passes.
    for(unsigned view=0;view<2;++view){
        dst.tan[view][2]=src.tan[view][3];
        dst.tan[view][3]=src.tan[view][2];
    }
    return dst;
}
} // namespace prism
