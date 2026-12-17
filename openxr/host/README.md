# Android 7.1 cross-process SurfaceTexture and OpenXR check

This diagnostic runs Chromium M119's patched Java XrHostActivity with a
[test coordinator](XrSessionCoordinator.java) and a separate Android GPU
service. It tests whether an ARM64 API 25 process can send a stereo
frame into a second process that presents it through Pacific XR. It uses
the OpenXR broker and the public Android Surface and SurfaceTexture APIs.

## Reproduce

Keep the [runtime and loader](../runtime/README.md) build environment.
Install the broker and runtime first. The host uses the same local test
signing key as the loader APK. From the repository root, run

```sh
export PORT="$PWD/browser/m119"
work=$(mktemp -d)
export M119_SRC="$work/fixture"
python3 "$PORT/check.py" --fetch --compile --export-host "$M119_SRC"
openxr/host/m119-loader.sh
HOST_LOADER="$PWD/openxr/host/build/m119/libopenxr_loader.so" openxr/host/build.sh
adb install -r openxr/host/build/hostcheck.apk
adb shell am start -W -n org.gorevival.hostcheck/org.chromium.components.webxr.XrHostActivity
sleep 3
adb exec-out screencap -p > "$work/host.png"
sleep 10
adb logcat -d -v threadtime -s PacificTest PacificXR OpenXR-Loader AndroidRuntime > "$work/host.log"
python3 openxr/host/verify.py "$work/host.log"
```

Run with the headset awake. The test closes after 600 frames. Verify
the red tick above the left ring, green tick above the right ring and
grid below the horizon. Try interrupting another run by launching a
different app and check that the host shuts down without a timeout.
Remove the test with `adb uninstall org.gorevival.hostcheck`.

The optional [loader build](m119-loader.sh) uses the [pinned SDK
1.0.27](https://github.com/KhronosGroup/OpenXR-SDK/tree/58a00cf85c39ad5ec4dc43a769624e420c06179a)
from M119's DEPS. It verifies the archive and applies the OpenXR JNI
parts of [startup.patch](../../browser/m119/startup.patch) to a private
copy. This delays a lookup of the API 26 ContentResolver overload.
NDK r30's libc++ rejects jnipp's basic_string of unsigned short. The
script uses a vector of jchar for its length-delimited NewString
arguments and retains the UTF-16 conversion. It builds a standalone
shared library using CMake and Ninja. Omit HOST_LOADER to test the
loader from ../loader/build instead.

## What crosses the boundary

1. The loader receives the application context. Instance creation receives
   the Activity, which exposes a resumed compositor Surface to VrApi.
   As in M119, the GLES binding has a current display and context with
   null config. The single color-attachment swapchain has two side-by-side
   view rectangles.
2. The XR thread creates a [SurfaceTexture](FramePipe.java). It sends
   the producer Surface and test shaders once to an unexported
   [service](GpuProducer.java) in the :gpu process. Only the view
   parameters and a monotonic timestamp are sent for each subsequent
   frame. No GL texture name crosses Binder.
3. The service draws both eyes into an EGL window, tags the swap with
   eglPresentationTimeANDROID and swaps once. The XR thread allows just
   one outstanding request. It waits up to 500 ms for frame availability
   on a separate HandlerThread, calls updateTexImage, checks that the
   timestamp matches the requested view pair, then draws the external
   texture with its full UV matrix into the acquired OpenXR image.
4. A [diagnostic readback](pipe.h) checks both colored markers at 69%
   of the GL image height on frames 1, 300 and 600. This intentionally
   synchronizes the GPU three times. The test measures correctness.
   The coordinator waits up to 750 ms for XR shutdown to release VrApi
   receivers before Android cleans up the Activity.

## Go results

On Android 7.1.1 the SDK 1.0.27 build ran with different consumer and
producer process IDs. All 600 swaps matched their timestamp and all
600 stereo submissions reached VrApi. The 2048×1024 texture had a
vertical UV scale of −1 and offset of 1. The compositor sampled the
left and right halves. All three readbacks returned left RGB
(242, 51, 31) and right RGB (20, 242, 97). Both markers appeared above
their rings in the display capture.

The fixture draws a diagnostic scene. Chromium's GPU command buffer,
WebGL mailbox synchronization, the browser's frame acknowledgments and
its context-loss handling still require a full browser test. A passing
host run does not demonstrate an immersive WebXR session in Chromium.

## Optional on-device WebGL producer

Build the [WebView variant](webgl/) with the same Activity fixture, SDK
and loader. The APK has a separate package name. It loads a single local
HTML asset in a private Android process. No INTERNET permission, file
access, content URLs, JavaScript interface or external navigation is
needed. The launch Activity accepts no URL.

```sh
HOST_LOADER="$PWD/openxr/host/build/m119/libopenxr_loader.so" openxr/host/build.sh webgl
adb install -r openxr/host/build/webglcheck.apk
adb shell am start -W -n org.gorevival.webglcheck/org.chromium.components.webxr.XrHostActivity
# After the app closes on its own, preserve the startup messages too.
adb logcat -d -v threadtime -s PacificTest PacificXR AndroidRuntime chromium > "$work/webgl.log"
python3 openxr/host/verify.py --webgl "$work/webgl.log"
adb uninstall org.gorevival.webglcheck
```

The [WebView service](webgl/GpuProducer.java) creates a hardware-accelerated
Presentation on a private 2048×1024 VirtualDisplay. The XR process supplies
its SurfaceTexture as the display output. Each request sends both eyes'
OpenXR tangent bounds, rotation, position and a common sequence number.
The service imports the existing test shaders into the [local
page](webgl/assets/probe.html). JavaScript receives poses through
evaluateJavascript and issues real WebGL draws in a page animation frame.
The local callback fixture exposes only the two test views. It leaves
`navigator.xr` untouched and does not implement the WebXR standard.

Android chooses virtual-display timestamps. The page stamps each eye in
a small peripheral patch using three four-bit color channels. The consumer
checks both patches by GL readback and skips blank and out-of-order
images. It waits up to eight seconds for startup, then up to two seconds
per request. Each accepted image uses the corresponding requested pose.
The 600-frame run includes many synchronization points and may take
considerably longer than the EGL test. It cannot demonstrate low latency,
a working Chromium M119 GPU mailbox, or an immersive session in a browser.

On the Go's Android 7.1.1 WebView (Chromium 61.0.3163.98), the page
obtained WebGL 2.0 in a hardware-accelerated 2048×1024 view. The first
virtual-display buffer was blank and the sequence check discarded it.
All 600 JavaScript requests produced matching stereo frames and 600 VrApi
submissions. Frames 1, 300 and 600 had the same marker colors as the EGL
test. Log timestamps between the first and last stereo checks spanned
30.376 s, about 19.7 accepted frames per second. That includes the page
callback, virtual display and diagnostic readbacks. It is unsuitable for
estimating the performance of the direct Chromium mailbox path.
