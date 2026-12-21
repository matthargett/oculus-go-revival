# Timing gamepad input during stereo rendering

This optional Android 14 RAM lab experiment tests a Linux input event
through one actual Vulkan stereo pair. The device is synthetic. Results
exclude controller scanning, wireless transport, sensor filtering and
panel light output.

## Setup

Use a fresh private copy of platform/pacific/linux44 for each trial.
Invoke `python3 -B stage.py LAB_TREE` before building the normal activity
RAM image. This adds one internal BUS_VIRTUAL gamepad in the private
Android device tree. It checks the device major, sysfs path, event name
and node before allowing the Android system to read that single device.
The setup unlinks the uinput control node before starting Android. A
worker drops to shell and responds to two fixed markers with predetermined
key sequences. It has no path to physical controller nodes.

Build against the same environment as the Prism Vulkan client with
its matching frame history runtime. The game marker is injected into
temporary copies, including the copy of clients.sh. An example of the
one-submit client options follows.

```sh
export PACIFIC_APP_HZ=36 PACIFIC_VK_REPLAY=1 PACIFIC_WARP_UNIFORMS=1
export PACIFIC_VK_SPARE_REPLAY=1 PACIFIC_VK_RESOLVE=both PACIFIC_VK_INTERLEAVE=0
export XR_RENDER_WIDTH=640 XR_DETAIL=1 XR_BEAM_LOD=1 XR_SHADOW_CULL=1 XR_GPU=0
export PACIFIC_PANEL_NATIVE=1
python3 -B probe-build.py /tmp/prism-gamepad.apk
```

Use this APK as the Vulkan client in two consecutive windows. These
are local launcher and game tests. Do not include the marker client
in a user build. After generating each ordinary Vulkan sampling script,
run `python3 -B scene-sample.py SCRIPT ref` for the first window and
`python3 -B scene-sample.py SCRIPT boost` for the second. The script
checks foreground focus before triggering a fixed 96-tap sequence.
If the worker is unavailable, the script labels its 64 framework
injections separately. Do not combine the two populations.

Save each app and runtime log as ref.log or boost.log and the corresponding
script output as timeline-ref or timeline-boost. Gzipped files also work.
The sampling scripts must include the exact Vulkan layer in LAYER and
the repeated SurfaceFlinger latency dumps between SF_BEGIN and SF_END.

```sh
python3 -B test_scene_timing.py
python3 -B scene_timing.py RUN_DIRECTORY ref --csv ref.csv
python3 -B scene_timing.py RUN_DIRECTORY boost --csv boost.csv
```

## Measurement

Every four D-pad presses switch between ordinary looper dispatch and
one additional input queue check after both swapchain waits. A key
can arrive before the extra poll. The drain column records the policy
and from_drain records whether the poll actually delivered the event.

The marker changes the ceramic glaze via the previously unused w
component of eye[0]. Both eyes use the same constant, pose time and
key state. No new passes, draws or mid-pair samples are added.
The app logs the event, dispatch and final uniform selection timestamps,
plus the number of successfully submitted projection pairs. This one
session, single-layer runtime increments its source counter at the same
boundary. Rejecting out-of-window publications guards against counter drift.

The parser checks that the Linux input write bracket contains the
[NDK event timestamp](https://developer.android.com/ndk/reference/group/input#akeyevent_geteventtime)
and that publication occurs between the app's sample and its frame return.
It requires the first posted frame for that pair to follow a different
source ID. It then matches acquire and present times against the same
SurfaceFlinger layer. No nearest-frame assignment is used. All intervals
are on CLOCK_MONOTONIC. Keep the headset awake and use separate logs
for each application process.

## Launcher variant

For a separate boot, pass `--launcher` to stage.py. Use the
[launcher probe](INPUT-TIMING.md) and substitute sample-uinput for
sample-home. Run `python3 -B uinput_timing.py RUN_DIRECTORY`.
The script requires 24 unique kernel write brackets, the synthetic
device IDs and a producer frame ID for every input.

On Lineage 21, [EventHub](https://github.com/LineageOS/android_frameworks_native/blob/lineage-21.0/services/inputflinger/reader/EventHub.cpp#L714-L722)
treats this device as internal. The [keyboard mapper](https://github.com/LineageOS/android_frameworks_native/blob/lineage-21.0/services/inputflinger/reader/mapper/KeyboardInputMapper.cpp#L238-L243)
defaults internal keys to rotation-aware. In landscape, Linux RIGHT
and LEFT became Android UP and DOWN. The test uses the delivered key
codes in both eyes. No physical controller mappings are changed.

## Device result

The two measured 72 Hz runs on the Go mapped all 192 Linux writes to
the first present of the affected stereo pair. The same signed Prism
client alternated groups of four actions in each window. Values below
are Linux write start to layer present in ms, median / p95.

| Warp thread | Regular poll | Additional pre-draw poll |
| --- | ---: | ---: |
| CFS nice −10 | 115.97 / 131.53 | 88.45 / 101.67 |
| FIFO 1 | 116.59 / 129.98 | 87.59 / 107.13 |

The second polling opportunity helped under either scheduler policy.
The two scheduler policies ran in a fixed order. Do not infer a
physical controller or panel response from these intervals.
