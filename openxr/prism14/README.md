# Prism 14 live OpenXR display diagnostic

For unmodified arm64 NativeActivity clients, see the [Android 14
compatibility results](../../docs/pacific-xr-product.md). A runtime-owned
child SurfaceView can supply the display when goXrSurface is absent.
The runtime still executes in the application process. Keep the generated
GPL-3.0 implementation confined to evaluation pending distribution review.
Use PACIFIC_GL_SRGB=1 for the optional sRGB GLES path. Add
PACIFIC_GL_SRGB_AUDIT=1 only when checking stored and displayed colors.
The readbacks affect frame timing.

This local ARM64 test routes three NativeActivity Prism builds through the
stock Khronos Android loader and runtime broker into Android SurfaceFlinger.
It requires an already running Android 14 framework, working package manager,
foreground Activity windows, app-accessible GPU drivers and a real display.
It needs neither Play Services nor VrApi. It does not boot the OS.

For opt-in lens correction and a dedicated presentation thread on the
three Prism clients, see [rotational reprojection](LENS.md). The scope
below describes the default build.

## Scope

* The OpenXR implementation adapts the revival runtime and pinned HyperXR.
  It accepts one opaque stereo projection and one session. The fixed viewer
  uses LOCAL with 63.5 mm IPD and a 90 degree vertical field of view. Its
  poses have valid bits. Orientation and position tracking are reported
  unavailable. This test models a display fixed to the viewer. It omits
  sensor input, motion controllers, lens correction, and timewarp.
  The [optional BMI055 experiment](MOTION.md) adds a separate build for
  supervised head orientation. The default build needs no sensor service.
* By default clients use 1280 x 1440 per eye in quality(), including the
  multilayer scene, lighting and resolve. An [opt-in scaling experiment](scaling/README.md)
  reduces scene and lighting resolution while keeping the same eye output.
  Both modes disable foveation. The renderer and shaders come from
  openxr/scene. Only the optional shadow rejection test changes shaders. The builds add a public window
  getter on a NativeActivity subclass and package visibility declarations.
  The Vulkan client links system libvulkan. The shared runtime and loader
  run in each app process. Each eye has a separate swapchain.
  Use three images by default or two with `PACIFIC_EYE_BUFFERS=2`.
  See [window timing and memory cost](../../docs/pacific-queue.md).
* Each API 34 demo uses a single fullscreen Activity with
  [noHistory](https://developer.android.com/guide/topics/manifest/activity-element#nohist).
  When another fullscreen app takes over, Android finishes the previous
  demo. Its native shutdown releases the XR swapchains and scratch images.
  Reopening the icon starts the scene again. The process can stay cached.
  The original Android 7.1 clients and Cinema retain their own policies.
* GLES and Dawn require GL_OVR_multiview2 and window-capable EGL. Dawn uses
  the existing WGSL and Dawn OpenGL ES compatibility backend, with the
  project's multiview bridge and EGLImage imports. Vulkan requires real
  Vulkan 1.1, multiview and Android WSI. The compositor samples images
  on the app queue, waits on reusable fences and signals a presentation
  semaphore associated with each window image. Device-idle waits occur only
  on teardown. The window is rotated clockwise when portrait.
* This is an experiment with the three supplied clients. It does not establish
  OpenXR conformance, Android XR certification, optical accuracy, motion
  latency, frame rate, physical scanout, media decode or audio functionality.

See [optional frame timing](timing/README.md) to compare XR pacing, client
rendering and presentation costs on the RAM guest.

## Host build

Copy this source directory to a private writable build directory. The builds
read the local revival tree and write only in the copy. No dependency is
downloaded. Use absolute paths for all environment variables.

* Set REPO to the revival checkout matching inputs.sha256 and HYPERXR to
  native/openxr-runtime from HyperXR f96071c921aa3a7baa212721297f18f16db4bb24.
  Set ANDROID_NDK_HOME (r30), JAVA_HOME (JDK 17), BUILD_TOOLS (34),
  ANDROID_JAR (the local SDK 25 stubs suffice) and SHADER_TOOLS (directory
  containing glslc and spirv-val). Use a host C++17 compiler, Bash, Python 3,
  zip, unzip, shasum and cmp. Native code and APK manifests target API 34.
* Set KHR_LOADER to jni/arm64-v8a/libopenxr_loader.so extracted from the
  Khronos OpenXR Android 1.1.65 AAR. Set BROKER_APK to the signed package in
  openxr/loader/build/broker.apk if elsewhere. The hashes are checked.
* Set DAWN_BUILD to the directory containing arm64-v8a/libwebgpu_dawn.a,
  dawn-headers/include and dawn-license.txt as prepared by the revival
  openxr/scene/dawn build for release v20261215.210404. Default is
  openxr/scene/build/dawn. The Dawn archive retains its release flags.
* The debug APKs reuse the local openxr/runtime/build and openxr/scene/build
  debug.keystore files. When absent a local debug key is generated in the
  build copy. Keep it private and reuse it for updates.

    here=$PWD
    (cd "$REPO" && shasum -a 256 -c "$here/inputs.sha256")
    ./build.sh
    ./clients.sh
    ./verify.sh

The host verifier checks all four signed APKs and the broker, stock loader
bytes, source identity, ARM64 dependencies, exported entry points and
compositor SPIR-V. It tests RGB verification against eight combinations of
image orientation, coordinate origin and channel order, plus a single corrupt
bit, swapped eyes, blank buffers and wrong dimensions.

## On the temporary guest

Use the integration checkout matching `inputs.sha256`. It includes the
runtime and Dawn changes from #35 and #37. The temporary RAM guest shares
its transport with recovery. Do not use an unqualified host install or
target the stock OS. Push the five APKs to the private guest staging
directory over authenticated PACIFICRAM ADB. In the guest shell runner,
after third-party app startup, use the following commands. The runner
must have dropped privileges to UID 2000.

    set -eu
    export PATH=/system/bin
    test "$(toybox id -u)" = 2000
    test "$(toybox uname -r)" = 4.4.302-pacific
    test "$(getprop ro.build.version.sdk)" = 34
    cd /data/local/tmp/apks
    for f in broker pacificxr14-check prism14-full-gles prism14-full-vulkan prism14-full-dawn
    do
        cmd package install -r --user 0 --abi arm64-v8a "$PWD/$f.apk"
    done
    cmd activity start -W --user 0 -n org.gorevival.xr14.gles/org.gorevival.xr14.PrismSurface

Repeat with `vulkan` and `dawn`. Keep a separate log for each managed
process, starting just before launch. On the host run
`python3 result.py gles path/to/log` with the corresponding client name.
The check requires the named process, matching per-eye hashes and at least
four successful posts. Run `python3 test_result.py` to check rejection of
corrupted or mixed-session evidence.

## Interpreting the logs

Default clients log eye=1280x1440 source=1280x1440 and FFR=0. The runtime
checks its first projection frame. XR_RGB compares all 3,686,400 pixels of
the two released XR images with the composed Android window buffer, accounting
for portrait rotation, GL row order and Vulkan BGRA. Each eye must be over
half lit, over 0.1% of pixels must differ between eyes, and RGB mismatches
must be zero. The hash iterates upright row-major 0x00BBGGRR words with
32-bit FNV-1a style XOR then multiply. Alpha is ignored. A skip, readback
failure or missing log leaves this check unproven. Vulkan readback requires
window TRANSFER_SRC support. The one-time 28.125 MiB staging buffer and
synchronization perturb startup.

Look for SF post after XR_RGB and advancing stereo counts. SF post follows
successful eglSwapBuffers or vkQueuePresentKHR. A matching window buffer
does not independently verify the display after SurfaceFlinger composition.
The readback compares the two resolved eye images with the presentation
buffer. It does not read intermediate lighting textures. Verify the display
separately via screencap, panel evidence and a through-lens check.

## Licensing

The new runtime and diagnostic code follow GPL-3.0-only with HyperXR
(COPYING). The reused revival sources carry the repository MIT notice
(LICENSE-revival). The upstream Khronos loader, signed broker and Dawn
archive are separate inputs. Keep local build outputs, signing keys, any
device captures and vendor libraries out of the source tree.
