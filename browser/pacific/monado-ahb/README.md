# Import a waited Monado atlas into Chromium

**Experimental, trusted local content only. Disabled by default.** The
installed M162 binary does not contain this patch. The goal is to eliminate
the GLES redraw from a side-by-side WebGPU mailbox into another full-size
OpenXR texture. Blink still resolves the eyes and copies its two array
layers into that mailbox. This change does not implement multiview.

## Check and build

Start with Chromium `b8b3d567f935b5119cf60ac377e3b9cfcc8bc657` and
its dependencies. From this directory, with SRC pointing to that checkout,
run the following before applying the patch.

```sh
python3 -B verify.py "$SRC" --ndk "$ANDROID_NDK_HOME"
git -C "$SRC" apply --check "$PWD/chromium.patch"
git -C "$SRC" apply "$PWD/chromium.patch"
autoninja -C "$SRC/out/Android" chrome_public_apk
```

Use an arm64 Android output directory configured for OpenXR and Dawn.
Use `--headers /path/to/openxr` if openxr.h and openxr_platform_defines.h
are outside the checkout. The verifier hashes the input files and applies
the patch to private copies. It checks the extracted lifecycle methods with
the NDK arm64 compiler, actual AHB and Khronos declarations, then executes
the same methods with mocked GL, runtime and GPU interfaces on the host.
It does not compile Chromium or test GPU execution.

Apply the [companion layout changes](../monado-ahb-layout/README.md) in the same build.

## Runtime contract

Enable `--enable-webxr-monado-ahb` in a controlled lab build with a matching
runtime advertising the private `XR_MNDX_android_hardware_buffer` experiment.
The browser negotiates the extension at instance creation. After successful
`xrWaitSwapchainImage`, it asks
`xrGetSwapchainAHardwareBufferMNDX(XrSwapchain, uint32_t, AHardwareBuffer**)`
for the exact waited index. The runtime returns one acquired reference on
success, null on failure. A cache hit releases the extra reference. On the
first import, the slot owns one reference and Chromium clones a separate
one for the GPU service. Slot teardown and context loss reset that cache.

Only one named, visible, full-size stereo left/right WebGPU projection
qualifies. The base swapchain can hold a browser overlay and never
qualifies. Require a matching GPU-service and Dawn change for the
`OpenXrMonadoAtlas` label and usage before enabling this switch. The
stock Android Dawn representation imports with undefined layouts and
can return the Vulkan texture in its last usage layout. A native fence
alone cannot establish the required Vulkan GENERAL layout and FOREIGN
queue ownership on both sides. The packed mailbox needs CopyDst or
RenderAttachment. The runtime allocation does not guarantee storage
binding support.
Reject overlay, opacity changes, raster access, static, forced mono,
multi-layer and scaled cases. Check RGBA8, dimensions, one layer, sampled
and color-output usage and no protected content. The runtime must additionally
verify single-sample, single-face, single-mip and the allocation lifetime.
The browser clears the waited image before first export because imported
AHB backings are treated as initialized. Each acquisition issues a native
EGL fence into SharedImage via BackingWasExternallyUpdated. A producer
sync token and GPU fence protect the return path. Before ending an
export, check the pending Mojo frame ID, named layer and waited slot.
Check again before installing its producer wait, including a local
64-bit generation for deferred callbacks across frame ID wraparound.
Duplicate submissions and stale missing-frame notifications cannot
consume an outstanding direct frame. The local generation protects
deferred callbacks only. The renderer still uses a 16-bit wire ID. After ServerWait, skip
the identity draw. The runtime must insert and flush its EGL native
completion fence even when no draw followed the wait. Preserve the normal
release, projection Y inversion metadata and OpenXR layer commit.

Before export, failed eligibility or synchronous import failure selects
private storage. After export, late ineligibility rejects the direct frame
and disables this path for the layer. A failed producer fence ends the
presentation instead of releasing an unverified frame for display. Once the binding imports a runtime
image, a transition to an overlay or hidden WebXR exits the presentation
before any UI draw. Clearing a slot or switching back to private storage
cannot revoke an old renderer mailbox. The binding is destroyed at session
teardown. Context loss and replacing an outstanding direct layer
also terminate the presentation. Exercise this exit in addition to ordinary initial overlay use. Web content must not be able to
retain access across runtime reuse. Audit GPU service revocation, process
loss, abandoned frames and cross-origin lifetime before deployment.
Asynchronous GPU-service import failure still needs device testing.

## Acceptance evidence still required

Run matched off/on captures at native resolution. Look for
`WebXR Monado atlas imported slot` and the `xr` trace event
`WebXR.MonadoAtlasDirect`. Count direct events against actual completed
frames. A function lookup or an import alone is insufficient. Verify
alternating eye IDs and motion through the compositor, alpha, sRGB and
vertical orientation. Exercise a late overlay, scale change, context
loss, pause, resume and session teardown. Check AHB and FD counts for
growth, then repeat the one-minute uninstrumented test. Compare the GPU
queue on OpenXrRenderLoop and the new acquire-fence overhead. The old
draw cost is a candidate saving, not a measured result for this patch.
