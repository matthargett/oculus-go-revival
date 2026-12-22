# SPDX-License-Identifier: MIT
"""Compile the actual private entry point with inert AHardwareBuffer references."""
from pathlib import Path
import subprocess
import tempfile
import unittest


class DirectTest(unittest.TestCase):
    def test_waited_reference(self):
        text = Path(__file__).with_name("direct-ahb.patch").read_text()
        code = "\n".join(row[1:] for row in text.splitlines() if row.startswith("+"))
        start = code.rindex("XRAPI_ATTR XrResult XRAPI_CALL\noxr_xrGetSwapchainAHardwareBufferMNDX(")
        getter = code[start:code.index("\n}", start) + 2]
        fixture = r"""
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
typedef int XrResult;
typedef struct { int refs; } AHardwareBuffer;
static void AHardwareBuffer_acquire(AHardwareBuffer *p) { ++p->refs; }
struct images { AHardwareBuffer *android_images[2]; };
struct swap { uint32_t image_count; };
typedef struct oxr_swapchain {
    struct swap *swapchain;
    struct images *android_gl;
    struct { int yes, index; } inflight;
    struct { int state; } images[2];
    int enabled, lost;
} *XrSwapchain;
struct oxr_logger {int dummy;};
enum { XR_SUCCESS, XR_ERROR_VALIDATION_FAILURE, XR_ERROR_INDEX_OUT_OF_RANGE,
    XR_ERROR_CALL_ORDER_INVALID, XR_ERROR_FEATURE_UNSUPPORTED, DISABLED, LOST, BAD_HANDLE };
#define XRAPI_ATTR
#define XRAPI_CALL
#define XRT_MAX_SWAPCHAIN_IMAGES 2
#define OXR_IMAGE_STATE_WAITED 3
#define OXR_TRACE_MARKER()
#define OXR_VERIFY_SWAPCHAIN_AND_INIT_LOG(l, s, dst, name) \
    do { (void)(l); if (!(s)) return BAD_HANDLE; dst = s; } while(0)
#define OXR_VERIFY_SESSION_NOT_LOST(l, sess) if (sc->lost) return LOST
#define OXR_VERIFY_EXTENSION(l, inst, name) if (!sc->enabled) return DISABLED
"""
        check = r"""
#define GET oxr_xrGetSwapchainAHardwareBufferMNDX
#define REJECT(h, i, code) do { \
    out=&a; assert(GET(h, i, &out)==code); assert(out==NULL); \
    assert(a.refs==1 && b.refs==1); } while(0)
int main(void)
{
    AHardwareBuffer a={1}, b={1}, *out=NULL;
    struct images gl={{&a,&b}};
    struct swap x={2};
    struct oxr_swapchain sc={.swapchain=&x,.android_gl=&gl};
    assert(GET(&sc, 0, NULL)==XR_ERROR_VALIDATION_FAILURE);
    REJECT(NULL, 0, BAD_HANDLE);
    REJECT(&sc, 0, DISABLED);
    sc.enabled=1;
    sc.lost=1;
    REJECT(&sc, 0, LOST);
    sc.lost=0;
    REJECT(&sc, UINT32_MAX, XR_ERROR_INDEX_OUT_OF_RANGE);
    x.image_count=1;
    REJECT(&sc, 1, XR_ERROR_INDEX_OUT_OF_RANGE);
    x.image_count=2;
    REJECT(&sc, 1, XR_ERROR_CALL_ORDER_INVALID);
    sc.inflight.yes=1;
    sc.inflight.index=1;
    REJECT(&sc, 1, XR_ERROR_CALL_ORDER_INVALID);
    sc.images[1].state=OXR_IMAGE_STATE_WAITED;
    REJECT(&sc, 0, XR_ERROR_CALL_ORDER_INVALID);
    sc.android_gl=NULL;
    REJECT(&sc, 1, XR_ERROR_FEATURE_UNSUPPORTED);
    sc.android_gl=&gl;
    gl.android_images[1]=NULL;
    REJECT(&sc, 1, XR_ERROR_FEATURE_UNSUPPORTED);
    gl.android_images[1]=&b;
    for (int i=0;i<2;++i) {
        assert(GET(&sc,1,&out)==XR_SUCCESS && out==&b);
        assert(a.refs==1 && b.refs==2);
        --out->refs;
    }
    sc.inflight.yes=0;
    REJECT(&sc, 1, XR_ERROR_CALL_ORDER_INVALID);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            out = str(Path(td) / "probe")
            subprocess.run(["cc", "-x", "c", "-std=c11", "-Wall", "-Wextra",
                            "-Werror", "-", "-o", out], check=True,
                           input=fixture + getter + check, text=True)
            subprocess.run([out], check=True)


if __name__ == "__main__":
    unittest.main()
