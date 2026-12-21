# SPDX-License-Identifier: GPL-3.0-only
"""Check the Android 14 adapter with the same registry as the runtime."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
TEST = r"""
#include <cassert>
#include "enum-errors.h"
int main() {
    using namespace pacific;
    constexpr auto v10=XR_MAKE_VERSION(1,0,0),v11=XR_MAKE_VERSION(1,1,0);
    for (uint32_t n : {0u, 15u, 0x7fffffffu, 0xffffffffu}) {
        assert(viewType(n,v11)==XR_ERROR_VALIDATION_FAILURE);
        assert(spaceType(n,true)==XR_ERROR_VALIDATION_FAILURE);
        assert(spaceType(n,false)==XR_ERROR_VALIDATION_FAILURE);
    }
    assert(viewType(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,v11)==XR_SUCCESS);
    assert(viewType(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_MONO,v10)==XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED);
    assert(viewType(XR_VIEW_CONFIGURATION_TYPE_SECONDARY_MONO_FIRST_PERSON_OBSERVER_MSFT,v11)==XR_ERROR_VALIDATION_FAILURE);
    assert(viewType(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO,v10)==XR_ERROR_VALIDATION_FAILURE);
    assert(viewType(XR_VIEW_CONFIGURATION_TYPE_PRIMARY_QUAD_VARJO,v11)==XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED);
    assert(spaceType(XR_REFERENCE_SPACE_TYPE_VIEW,false)==XR_SUCCESS);
    assert(spaceType(XR_REFERENCE_SPACE_TYPE_LOCAL,false)==XR_SUCCESS);
    assert(spaceType(XR_REFERENCE_SPACE_TYPE_STAGE,true)==XR_ERROR_REFERENCE_SPACE_UNSUPPORTED);
    assert(spaceType(XR_REFERENCE_SPACE_TYPE_UNBOUNDED_MSFT,false)==XR_ERROR_REFERENCE_SPACE_UNSUPPORTED);
    assert(spaceType(XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR,false)==XR_ERROR_REFERENCE_SPACE_UNSUPPORTED);
    assert(spaceType(XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR,true)==XR_SUCCESS);
}
"""


class EnumErrorTest(unittest.TestCase):
    @unittest.skipUnless('HYPERXR' in os.environ, 'requires HyperXR OpenXR headers')
    def test_type_errors(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'check'
            headers = Path(os.environ['HYPERXR']) / 'include'
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-I', HERE,
                            '-I', headers, '-include', 'initializer_list', '-O2',
                            '-Wall', '-Wextra', '-Werror', '-x', 'c++', '-', '-o', exe],
                           input=TEST, text=True, check=True)
            subprocess.run([exe], check=True)
