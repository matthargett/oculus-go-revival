# SPDX-License-Identifier: GPL-3.0-only
"""Verify single-mode FB rate dispatch and enumerate semantics."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
TEST = r"""
#include <cassert>
#include <cmath>
#include <cstring>
#include <openxr/openxr.h>
#define LOG(...) ((void)0)
struct XrInstance_T { struct { float refreshHz; } cfg; bool enabled; };
struct XrSession_T { XrInstance instance; };
static auto asSession(XrSession h) { return h; }
static auto asInstance(XrInstance h) { return h; }
static bool extEnabled(XrInstance i, const char *name) {
    return i->enabled && !strcmp(name, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
}
#include "display-rate.h"
int main() {
    XrInstance_T inst{{72},false};
    XrSession_T session{&inst};
    PFN_xrVoidFunction fn=nullptr;
    float rates[2]={-1,-1};
    uint32_t count=0;
    assert(!rateEntry(&inst,"xrGetDisplayRefreshRateFB",&fn));
    assert(readDisplayRate(&session,rates)==XR_ERROR_FUNCTION_UNSUPPORTED);
    assert(readDisplayRate(nullptr,rates)==XR_ERROR_HANDLE_INVALID);
    inst.enabled=true;
    assert(!rateEntry(&inst,"xrGetDisplayRefreshRate",&fn));
    assert(rateEntry(&inst,"xrGetDisplayRefreshRateFB",&fn));
    assert(reinterpret_cast<PFN_xrGetDisplayRefreshRateFB>(fn)==readDisplayRate);
    assert(rateEntry(&inst,"xrEnumerateDisplayRefreshRatesFB",&fn));
    assert(reinterpret_cast<PFN_xrEnumerateDisplayRefreshRatesFB>(fn)==listDisplayRates);
    assert(rateEntry(&inst,"xrRequestDisplayRefreshRateFB",&fn));
    assert(reinterpret_cast<PFN_xrRequestDisplayRefreshRateFB>(fn)==requestDisplayRate);
    assert(listDisplayRates(&session,0,&count,nullptr)==XR_SUCCESS && count==1);
    assert(listDisplayRates(&session,2,&count,rates)==XR_SUCCESS && count==1);
    assert(rates[0]==72 && rates[1]==-1);
    assert(listDisplayRates(&session,1,&count,nullptr)==XR_ERROR_VALIDATION_FAILURE);
    assert(listDisplayRates(&session,0,nullptr,nullptr)==XR_ERROR_VALIDATION_FAILURE);
    assert(readDisplayRate(&session,nullptr)==XR_ERROR_VALIDATION_FAILURE);
    assert(requestDisplayRate(&session,0)==XR_SUCCESS);
    assert(requestDisplayRate(&session,72)==XR_SUCCESS);
    assert(requestDisplayRate(&session,36)==XR_ERROR_DISPLAY_REFRESH_RATE_UNSUPPORTED_FB);
    assert(requestDisplayRate(&session,NAN)==XR_ERROR_DISPLAY_REFRESH_RATE_UNSUPPORTED_FB);
    inst.cfg.refreshHz=60;
    assert(readDisplayRate(&session,rates)==XR_SUCCESS && rates[0]==60);
}
"""

class DisplayRateTest(unittest.TestCase):
    @unittest.skipUnless('HYPERXR' in os.environ, 'requires HyperXR OpenXR headers')
    def test_fixed_rate(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'rate'
            headers = Path(os.environ['HYPERXR']) / 'include'
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-I', HERE,
                            '-I', headers, '-x', 'c++', '-', '-o', exe],
                           input=TEST, text=True, check=True)
            subprocess.run([exe], check=True)
