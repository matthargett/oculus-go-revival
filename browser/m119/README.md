# Chromium 119 OpenXR on Android 7.1

For the Android 14 guest use the [current browser hardware
probe](../pacific/README.md) and [compatibility results](../../docs/pacific-xr-product.md).
This directory covers the older Android 7.1 target.

This experimental source port adds an opt-in **SurfaceTexture** transport for
immersive WebXR on Android 7.0 and 7.1. It targets ChromePublic ARM64 and
the [Pacific XR runtime](../../openxr/runtime/README.md). It keeps the normal
OpenXR loader and runtime broker, so multiple APKs can use the same runtime.
The port has host checks and a separate headset test of the Android graphics
path. No complete Chromium APK was built or installed. Keep Carmel installed.

## Reproduce without syncing Chromium

From this directory use Python 3, curl and patch. For `--compile`, also set
`ANDROID_JAR` to the API 25 platform jar, set `ANDROID_NDK_HOME`, and put
JDK 17 and a C++17 host compiler on PATH. The checks ran with NDK r30.

```sh
python3 check.py --fetch --compile
# Or use an existing, unmodified M119 checkout with its OpenXR dependency.
python3 check.py --src /path/to/chromium/src --compile
```

The checker verifies [52 file hashes](pins.sha256) covering about 1 MB
of sources. It applies [startup.patch](startup.patch), [surface.patch](surface.patch) and
[transport.patch](transport.patch) to temporary copies in order. Omit
`--compile` for source and patch checks alone.

* Chromium [pins](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/DEPS#1784)
  OpenXR SDK 1.0.27 and [builds the loader from source](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/third_party/openxr/BUILD.gn#141).
  The [broker query](https://github.com/KhronosGroup/OpenXR-SDK/blob/58a00cf85c39ad5ec4dc43a769624e420c06179a/src/loader/android_utilities.cpp#L254)
  uses the ordinary overload, but the [JNI constructor](https://github.com/KhronosGroup/OpenXR-SDK/blob/58a00cf85c39ad5ec4dc43a769624e420c06179a/src/external/android-jni-wrappers/wrap/android.content.cpp#L45)
  also resolves the Android O Bundle overload eagerly. The patch defers
  that lookup until the Bundle overload is actually called. The checker
  compares both ARM64 objects against API 25's ContentResolver signatures.
* [XrHostActivity](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/components/webxr/android/java/src/org/chromium/components/webxr/XrHostActivity.java#53)
  puts the session callback inside a [Java assertion](https://docs.oracle.com/javase/specs/jls/se17/html/jls-14.html#jls-14.10).
  Disabled assertions skip the call. The patch always calls it and asserts
  the result. The checker compiles the original and patched activity with
  a stub coordinator and checks the call's position in the bytecode.

## Presentation surface

M119 [passes the host Activity to OpenXR](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/components/webxr/android/openxr_platform_helper_android.cc#46).
The second patch adds `public Surface goXrSurface()` for an opt-in runtime
such as PacificXR. M119's [method keep rule](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/build/android/chromium_annotations.flags#26)
protects the JNI entry point. The UI thread publishes the SurfaceView's
surface through a volatile field while resumed and clears it on pause,
surface loss or destruction. The XR thread can read the field without
walking the view tree. The view retains ownership.

The [host test](test/SurfaceCycle.java) runs the API 25 Activity bytecode
with fake Android views. It checks both callback orders, pause/resume,
surface replacement and teardown, with a separate thread reading each
result. It cannot verify a real window or VrApi. The runtime polls for
changes at `xrPollEvent`. This leaves a race with teardown during a frame
that requires device testing and coordination before general use.
The Activity surface belongs to the headset compositor. It is separate
from the WebGL frame queue described below.

## Mailbox transport on Nougat

Upstream M119 [registers OpenXR only for shared buffers](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/components/webxr/android/openxr_device_provider.cc#42).
The [hardware buffer API starts at 26](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/base/android/android_hardware_buffer_compat.cc#60).
On API 24 and 25, `--openxr-surface-texture` allows the provider to register
after initializing the OpenXR loader. With no switch, the original gate
remains. On newer Android the switch has no effect. The code does not
assume hardware buffers exist, change kernel interfaces, or load a driver
from a browser-writable path.

1. The Android platform helper gives the GLES binding a fresh
   [mailbox bridge](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/components/webxr/mailbox_to_surface_bridge_impl.cc)
   for each presentation. The binding creates a SurfaceTexture on the XR
   GL thread and registers its Java Surface. The existing Viz factory
   receives the GPU surface tracker ID and binds one producer context.
   Windows retains its existing factory signature.
2. Blink uses [SUBMIT_AS_MAILBOX_HOLDER](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/third_party/blink/renderer/platform/graphics/gpu/xr_frame_transport.cc)
   and retains the WebGL image until transfer completes. The bridge
   waits on the verified sync token, imports a 2D shared image into the
   command buffer, draws and swaps. The binding resizes the producer and
   queue together on the next submission when the layer size changes.
   A 4096-pixel cap on each axis bounds this experimental path. It covers
   the Go's 2048×1024 pair and common supersampling settings.
3. One frame stays outstanding. On frame availability the XR thread
   latches the image and passes its actual transform to the external OES
   shader. The draw covers the whole double-wide OpenXR texture. The
   [two projection rectangles](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/device/vr/openxr/openxr_api_wrapper.cc#905)
   use normal FOVs. This adds two GPU draws without a CPU pixel copy.
4. The compositor releases the waiting pose only after the matching image
   arrives. It sends one transfer and one render reply on submission.
   Missing frames end with zero layers and no mailbox replies as specified
   by [Mojo](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/device/vr/public/mojom/vr_service.mojom).
   A failed transfer, context loss or two-second frame timeout drains the
   outstanding reply with failure and ends the presentation. A stale
   callback cannot be reused as a new pose. A ten-second timeout bounds
   context creation after the OpenXR session starts.

## Validation boundaries

With `--compile`, the checker extracts 13 patched methods verbatim and
compiles them both for the host and for Kryo ARM64 API 25. It runs the
host binary with [test doubles](test/transport.cc) for GL, Mojo, timers and
the OpenXR session. The test checks 600 transfers, frame ID wrap, producer
resize, stale and duplicate input, missing frames, 11 failures and the
shared-image draw. Source-order checks cover other wiring. The harness
cannot validate all Chromium headers, GN dependencies, real IPC, driver
behavior or frame pacing.

The [headset fixture](../../openxr/host/README.md) uses the patched Java
Activity. Pass `--export-host /path/to/new/fixture` to the checker to export
that Activity and its annotation. A separate EGL producer in a second
Android process delivered 600 timestamp-matched stereo frames through a
SurfaceTexture to one 2048×1024 GL_RGBA8 swapchain. The consumer used the
reported UV transform and two projection rectangles. These results
exercise the Android graphics primitives independently of Chromium's
mailbox service and Blink.

## Build target for a separate Linux checkout

Use the [M119 checkout steps](../README.md#build-public-chromium-for-comparison)
through `gclient runhooks`, with tag `119.0.6045.193` at
`baf84c2d246a45577b7ddd2b8d8d2e2cf36e12e2`. The [build flags](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/device/vr/buildflags/buildflags.gni#15)
include Android ARM64. [ChromePublic](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/chrome/android/BUILD.gn#2496)
inherits the [default minimum SDK 24](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/build/config/android/config.gni#70).
From the disposable Chromium `src` tree, point `PORT` to this directory.

```sh
python3 "$PORT/check.py" --src . &&
patch -f -F0 -p1 -i "$PORT/startup.patch" &&
patch -f -F0 -p1 -i "$PORT/surface.patch" &&
patch -f -F0 -p1 -i "$PORT/transport.patch" &&
gn gen out/Go119 --args='target_os="android" target_cpu="arm64" is_debug=false is_component_build=false symbol_level=0 enable_vr=true enable_openxr=true pacific_vr_only=true' &&
autoninja -C out/Go119 chrome_public_apk
aapt dump badging out/Go119/apks/ChromePublic.apk | grep -E '^(package|sdkVersion|native-code)'
```

[OpenXR defaults off on Android](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/device/vr/public/cpp/features.cc#58).
The [runtime switch](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/content/public/common/content_switches.cc#935)
`--force-webxr-runtime=openxr` selects the [provider ahead of Cardboard](https://chromium.googlesource.com/chromium/src/+/119.0.6045.193/chrome/browser/vr/chrome_xr_integration_client.cc#149).
Use isolated local test pages. Keep Carmel installed separately.

The target inherits M119's Android ARM64 NDK level 24. The optional
`pacific_vr_only=true` GN argument puts
`com.samsung.android.vr.application.mode=vr_only` in the application
manifest. This affects the entire APK, including the 2D chrome. Omit it
for a control build. The metadata alone does not guarantee refresh rate
or thread scheduling.

## Browser acceptance test

Install the separate API 25 broker and runtime first. With the
[loopback test server](../README.md) and reverse port ready, use the
generated launcher from the Linux build tree.

```sh
out/Go119/bin/chrome_public_apk install
out/Go119/bin/chrome_public_apk launch --args='--enable-features=OpenXR --force-webxr-runtime=openxr --openxr-surface-texture' http://127.0.0.1:8123/
```

Verify the switches on `chrome://version`. Start an immersive session with
a user gesture. Check the permission prompt, runtime negotiation, upright
content, correct eye order, tracking, input, framebuffer scaling, pause,
return and a second session. Confirm that stopping the GPU process ends
presentation and allows a clean restart. Compare against a launch without
the SurfaceTexture switch. This browser-level test is outstanding.
