// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>

// The calibrated warp mesh spans a +/-1 tangent square. Permit vertical
// reversal by swapping texture endpoints. Leave other FOVs, texture
// arrays, quads and mixed layers on the general compositor.
namespace pacific {
inline bool directView(const HxComposeView &v) {
    constexpr float a=0.7853981633974483f,eps=0.000001f;
    auto &f=v.fov;
    return v.swapchain && v.swapchain->arraySize==1 && !v.arraySlice &&
        std::abs(f.angleLeft+a)<=eps && std::abs(f.angleRight-a)<=eps &&
        std::abs(std::abs(f.angleUp)-a)<=eps && std::abs(f.angleUp+f.angleDown)<=eps;
}
inline bool directPair(const PacificLayers &p) {
    return p.count==1 && !p.items[0].quad &&
        directView(p.items[0].views[0]) && directView(p.items[0].views[1]);
}
inline void directCrop(const HxComposeView &v,float (&uv)[4]) {
    auto &r=v.rect;
    float w=v.swapchain->width,h=v.swapchain->height;
    bool flip=v.fov.angleUp<v.fov.angleDown;
    uv[0]=r.offset.x/w;
    uv[1]=(r.offset.y+(flip?r.extent.height:0))/h;
    uv[2]=r.extent.width/w;
    uv[3]=(flip?-r.extent.height:r.extent.height)/h;
}
}
