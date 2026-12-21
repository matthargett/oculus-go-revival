# One shared presentable image on Android 14

This app tests two Vulkan WSI modes using a normal SurfaceView. It neither
loads OpenXR nor calls undocumented presentation APIs. Installation and the
debug signing key use the [graphics probe prerequisites](../README.md).

```sh
bash build.sh
python3 -B test_report.py
adb install -r shared.apk
```

Run each mode in its own process. Replace demand with continuous on the
second pass. Keep the headset stationary and off the user's face.
Capture the GoShared log through the end marker before stopping the app.

```sh
adb shell am force-stop org.gorevival.xr14.shared
adb shell am start -W -n org.gorevival.xr14.shared/.Probe --es mode demand
```

The [Khronos WSI specification](https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html)
defines two shared modes. Request a single RGBA8 image and check shared
usage via vkGetPhysicalDeviceSurfaceCapabilities2KHR. Acquire once and
transition from undefined to VK_IMAGE_LAYOUT_SHARED_PRESENT_KHR. Keep this
layout for the rest of the run. Both modes render 72 times at nominal
60 Hz with a black background and two small independent color codes.
Demand mode requests a present after every update. Continuous mode requests
only the initial present. Check vkGetSwapchainStatusKHR after each update.
The destination is a diagnostic window, with no claim of stereo tracking.

When the shared usage mask includes TRANSFER_SRC, compare both pixel codes
including alpha against the expected result after every write. Each match
requires both locations to be correct. A missing readback path produces
a null count. A count below 72 means the image failed a readback. Timing
starts before queue submission and ends when the host observes its fence.
It includes readback commands when supported. This is a correctness probe.
It cannot measure panel visibility, tearing, or input latency.

## Layer observations

The guest supervisor captures the Android log in fw-start. Isolate a
single launch into FILE.log. Collect multiple overlapping ring snapshots
on the same SurfaceView. From a guest shell, log the following block
repeatedly at approximately 0.45 s intervals, including a final sample
after the end marker. Save the resulting records as FILE.timeline.

```sh
layer=$(dumpsys SurfaceFlinger --list | grep '^SurfaceView.*xr14.shared.*BLAST' | tail -1)
if test -n "$layer"; then
    echo "LAYER=$layer"
    echo SF_BEGIN
    dumpsys SurfaceFlinger --latency "$layer"
    echo SF_END
fi
```

Analyze either stream or both on the host. Layer history also supports
the adjacent cap probe's SurfaceView.

```sh
python3 -B report.py --log FILE.log --timeline FILE.timeline
```

Android can repeat a shared buffer with identical desired and ready
timestamps. The script counts unique valid presentation timestamps,
groups repeated desired/ready values and rejects non-overlapping snapshots.
Neither the number of reported presents nor the number of unique timestamp
pairs proves the number of distinct panel images.

## Pacific, Android 14 on Linux 4.4.302

The active mode was 72 Hz. Both runs used one shared image with usage
mask 159 and matched both codes on all 72 GPU readbacks. [Demand](demand.json)
produced 72 distinct desired/ready pairs from 72 presents.
[Continuous](continuous.json) produced 276 display records over 3.824 s
from just one present. All 276 shared the same desired/ready pair.
This makes the normal per-buffer join ambiguous for continuous mode.
A panel-facing counter or optical measurement is needed to identify
individual updates and detect tearing.
