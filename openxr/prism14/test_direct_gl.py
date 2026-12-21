# SPDX-License-Identifier: GPL-3.0-only
"""Single projection routing, eye crop and vertical inversion."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE=Path(__file__).resolve().parent
TEST=r"""
#include <cassert>
#include <cmath>
struct Swap { unsigned arraySize; int width, height; };
struct Vec { int x, y; };
struct Extent { int width, height; };
struct HxComposeView {
    Swap *swapchain;
    unsigned arraySlice;
    struct { Vec offset; Extent extent; } rect;
    struct {float angleLeft,angleRight,angleUp,angleDown;} fov;
};
struct PacificLayers {
    unsigned count;
    struct { bool quad; HxComposeView views[2]; } items[2];
};
#include "direct-gl.h"
int main() {
    Swap chain{1,2560,1440};
    PacificLayers batch{};
    auto &item=batch.items[0];
    constexpr float a=0.7853981633974483f;
    batch.count=1;
    assert(!pacific::directPair(batch));
    for(int e=0;e<2;++e) {
        auto &v=item.views[e];
        v.swapchain=&chain;
        v.rect={{1280*e+8,16},{1264,1408}};
        v.fov={-a,a,e?-a:a,e?a:-a};
        float uv[4];
        pacific::directCrop(v,uv);
        for(int j=0;j<=100;++j) {
            float t=j*0.01f;
            float input=2.f*t-1.f;
            // Compare against ordered.frag's angular mapping.
            float u=(input-tanf(v.fov.angleLeft))/(tanf(v.fov.angleRight)-tanf(v.fov.angleLeft));
            float w=(input-tanf(v.fov.angleDown))/(tanf(v.fov.angleUp)-tanf(v.fov.angleDown));
            assert(fabsf((uv[0]+uv[2]*t)*2560-(v.rect.offset.x+u*1264))<0.001f);
            assert(fabsf((uv[1]+uv[3]*t)*1440-(16+w*1408))<0.001f);
        }
    }
    assert(pacific::directPair(batch));
    item.quad=true;
    assert(!pacific::directPair(batch));
    item.quad=false;
    batch.count=2;
    assert(!pacific::directPair(batch));
    batch.count=1;
    chain.arraySize=2;
    assert(!pacific::directPair(batch));
    chain.arraySize=1;
    item.views[0].fov.angleRight=a*.9f;
    assert(!pacific::directPair(batch));
    item.views[0].fov.angleRight=NAN;
    assert(!pacific::directPair(batch));
}
"""


class DirectGLTest(unittest.TestCase):
    def test_crop_and_route(self):
        with tempfile.TemporaryDirectory() as folder:
            exe=Path(folder)/'check'
            subprocess.run([os.environ.get('CXX','c++'), '-std=c++17', '-I', HERE,
                            '-O2', '-Wall', '-Wextra', '-Werror', '-x', 'c++', '-', '-o', exe],
                           input=TEST, text=True, check=True)
            subprocess.run([exe], check=True)
