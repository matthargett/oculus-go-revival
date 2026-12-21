# SPDX-License-Identifier: GPL-3.0-only
"""Check every layer count vector, including zero layers, twice."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
TEST = r"""
#include <cassert>
static unsigned emitted;
#define LOG(...) ++emitted
#include "layer-trace.h"
int main() {
    PacificLayerTrace trace{};
    bool used[20349]{};
    XrCompositionLayerBaseHeader elements[5]{};
    elements[0].type=XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    elements[1].type=XR_TYPE_COMPOSITION_LAYER_QUAD;
    elements[2].type=XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR;
    elements[3].type=XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR;
    elements[4].type=XR_TYPE_COMPOSITION_LAYER_CUBE_KHR;
    const XrCompositionLayerBaseHeader* layers[16];
    XrFrameEndInfo frame{};
    frame.layers=layers;
    for(unsigned p=0;p<=16;++p)
    for(unsigned q=0;q+p<=16;++q)
    for(unsigned c=0;c+q+p<=16;++c)
    for(unsigned e=0;e+c+q+p<=16;++e)
    for(unsigned b=0;b+e+c+q+p<=16;++b) {
        unsigned counts[]={p,q,c,e,b};
        unsigned key=trace.rank(counts);
        assert(key<20349 && !used[key]);
        used[key]=true;
        frame.layerCount=0;
        for(unsigned l=0;l<5;++l)
            for(unsigned i=0;i<counts[l];++i)layers[frame.layerCount++]=&elements[l];
        unsigned before=emitted;
        trace.submitted(&frame);
        trace.submitted(&frame);
        assert(emitted==before+1);
    }
    assert(emitted==20349);
    frame.layerCount=17;
    trace.submitted(&frame);
    assert(emitted==20349);
}
"""


class LayerTraceTest(unittest.TestCase):
    @unittest.skipUnless('HYPERXR' in os.environ, 'requires HyperXR OpenXR headers')
    def test_all_combinations(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'check'
            headers = Path(os.environ['HYPERXR']) / 'include'
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-I', HERE,
                            '-I', headers, '-O2', '-Wall', '-Wextra', '-Werror',
                            '-x', 'c++', '-', '-o', exe], input=TEST, text=True, check=True)
            subprocess.run([exe], check=True)
