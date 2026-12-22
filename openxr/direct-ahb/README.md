# Direct Android hardware buffer probe

This arm64 NativeActivity tests whether an independent GLES context or
Vulkan device can write **the actual waited image** of an OpenXR GLES
swapchain. It uses the Khronos Android loader and the out-of-process
Pacific Monado service. No runtime is bundled.

The app tests six invalid calls, keeps the first Android buffer ID for
each slot, rejects changes and duplicate IDs, and submits two packed
1280×1440 projection subimages. In the verification run it reads six RGBA
pixels per frame through the original GLES names after the independent
producer writes. In the timing run it omits readback. It clears each
new slot before handing it off. Two native sync transfers order the
producers every frame. Vulkan imports the exact RGBA8 AHB once per slot,
renders using a single graphics pass, and returns foreign ownership in
GENERAL before GLES releases the image. A per-slot fence protects reuse of
command buffers and semaphores. An already-signaled Vulkan sync_fd (-1)
requires no EGL wait and is counted separately.

## Run

Build both Monado artifacts with
[`PACIFIC_DIRECT_AHB=1`](../../platform/pacific/monado/service/DIRECT-AHB.md).
The guest used for the device trials also enabled PACIFIC_RECOVERY,
PACIFIC_CLIENT_TIMING, PACIFIC_EVENT_BATCH, PACIFIC_PROJECTION,
PACIFIC_VK_CUBE and PACIFIC_SUBIMAGE. The last flag isolates both eyes
during distortion. Use an ephemeral Android 14 Pacific activity guest.
Never install this test as a replacement system service.

From this directory, provide the same ANDROID_NDK_HOME, ANDROID_JAR
(API 34), BUILD_TOOLS and JAVA_HOME as the service. Set KHR_LOADER to
the arm64 libopenxr_loader.so from the Khronos 1.1.65 Android AAR
(hash checked by the builder), OPENXR_INCLUDE to the include directory
containing openxr/openxr.h, and OUT to an absolute private directory
with the guest.keystore test signer.

```sh
bash build.sh "$OUT"
for vk in 0 1; do
    name=direct
    if test "$vk" = 1; then name=direct-vk; fi
    for check in 1 0; do
        kind=check
        if test "$check" = 0; then kind=time; fi
        sed -e "s/^vk=0$/vk=$vk/" -e "s/^check=1$/check=$check/" run.sh >"$OUT/$name-$kind"
    done
done
```

Stage direct.apk as /data/local/tmp/apks/direct.apk in a clean guest.
For GLES, run direct-check then direct-time in mode 43 after vote72 and
service startup. For Vulkan, run direct-vk-check then direct-vk-time.
Capture each step's log separately and keep the Android screencap file
/data/local/tmp/direct.raw from the verification step before the next
check or shutdown. The driver scripts expect the activity guest's shell
UID and bounded test window. Reject stale APKs by using a fresh guest.

```sh
python3 -B test_verify.py
python3 -B verify.py gl direct-check.log gl.raw direct-time.log
python3 -B verify.py vk direct-vk-check.log vk.raw direct-vk-time.log
```

The upper stripe count is one on cyan (left) and two on yellow (right).
A lower marker alternates every 12 frames. Both eyes must report the same
phase, sampled inside the swatches at 54 calibrated panel locations.
The verifier also checks the logged first 26 aliased frames, including
both phases on each slot, and periodic subsequent samples. Keep the Go
stationary. Unexpected head motion can shift the panel coordinates.
A single compositor capture cannot prove all frames scanned out or
measure motion-to-photon latency. App FPS covers a simple clear and
marker pass. Use the service presentation audit on the timing window
to measure delivered source changes and compositor cadence separately.
This test does not run Chromium, WebGPU shaders or browser IPC.

## Optional matched-clock sequence

To investigate frequency scaling, use the [short 315 MHz worker](../../platform/pacific/linux44/BATTERY-LIMITS.md)
in a fresh guest with `--direct-ahb-trial` and the same APK. Generate
the four bounded script variants on the host.

```sh
for trial in vk-check vk-time gl-time vk-repeat; do
    sed "s/^trial=off$/trial=$trial/" run.sh >"$OUT/direct-$trial"
done
```

After vote72 and service startup, run all four in that order without
other workloads. The first starts the guarded interval. The last emits
its stop marker on exit. Collect each script's log and SurfaceFlinger
timeline, the first step's screencap, and the worker's kernel messages
from before start until restoration. Verify Vulkan pixels using the
normal checker and inspect each timing log with
`verify.log_report(text, mode, 0)`. Compare only the logged score windows
and check each against the frequency samples. Record both app FPS and
matched presents. Different CPU and GPU thermal histories may still
affect the comparison.

For a shorter single-window trial, leave any preceding verification
step unmarked (`trial=off`). Instead of the four marked steps, use
`sed 's/^trial=off$/trial=vk-only/' run.sh` for the timed Vulkan step
alone. This defers the start marker until the first Monado surface poll
during warmup and writes stop on exit. Check that the frequency settled
before scoring. The same activation window and hard deadline apply.
Run any comparison scripts with `trial=off` after checking restoration.
A guard rejection records the failing reading in the kernel log.
Avoid changing power limits to extend a rejected run.
