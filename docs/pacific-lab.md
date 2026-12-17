# Pacific XR hardware notes

One Oculus Go running Android 7.1.1, Linux 3.18.31, Adreno 530. These are
development results. The Android 14 work is [a board and kernel audit](../platform/pacific/).
Keep boot, signing keys, proprietary libraries, APKs, films, device logs
and Bluetooth captures private.

## Using this branch

Install the [API 25 loader and broker](../openxr/loader/), [Pacific XR](../openxr/runtime/),
then [Prism](../openxr/scene/), [Prism Dawn](../openxr/scene/dawn/),
[Cinema](../govr/cinema/) and the [launcher](../govr/launcher/).
Private builds need the [application-local Marlin client](../vulkan/marlin/app/).
The launcher looks up each installed app by component. The optional
[Sony bridge](../input/SERVICE.md) runs under Magisk and owns PS while
enabled. No change of Android HOME is required.

The headset can operate without a working gamepad. In the launcher,
Volume Down advances and Volume Up opens. Hold Volume Down to recenter.
A tracked Go remote or optional gaze dwell can select a card. A Bluetooth
keyboard and mouse are useful for [full-screen Android apps](../input/).
Avoid forwarding Android mouse events into VR Shell.

## What the hardware showed

* A pairing entry alone did not establish a working HID link. A DS4
  rejected its saved link key with HCI status 0x06, then the replacement
  pairing timed out at user confirmation. A fresh confirmed bond opened
  the HID channels for 054c:05c4. Android registered the virtual pad and
  the bridge received full reports. Test reconnect separately.
* A DualSense 054c:0ce6 sent buttons and gyro through stock hidraw. One
  HID feature ioctl reported EIO even though the device switched to full
  reports. A separate Bluetooth test read features 09, 20 and 05 and sent
  sequenced interrupt output. The peer still closed interrupt and control
  before HCI reason 0x13. In one trace the last input preceded the first
  disconnect request by about 11 ms. The Bluetooth timing experiment was
  reverted. A kernel input driver alone cannot keep those channels open.
* A keyboard-source Android key event reached the launcher even when
  VrApi consumed the corresponding native gamepad press. Setting
  `VRAPI_EAT_NATIVE_GAMEPAD_EVENTS` to zero fixed delivery. With the
  synthetic pad, all four target packages reached focus after Cross and
  PS returned to the launcher. Left stick and Cross also opened Dawn.
  The motion pointer tracks relative rotation. Position is unmeasured.
  Keep virtual force feedback disabled on the stock kernel due to the
  [observed teardown panic](../input/GAMEPAD.md).
* Private Vulkan reports 1.1.87 and supports core multiview. Check the
  core feature chain as well as extension names. The [attachment clear
  reproducer](../vulkan/marlin/) and the dEQP multiview clears exercise
  different combinations. Prism uses full-coverage draws. A native EGL
  fence capability probe succeeded despite the missing extension string.
  Vulkan signals a binary semaphore, exports a sync fd, and EGL queues a
  server wait. The fallback waits for individual submitted images.
* [Cinema](../govr/cinema/) selected 60 Hz for HEVC 1080p30 full
  top/bottom and 72 Hz for HEVC 24 fps half SBS. The Vulkan theater
  foveates its background, leaving the original video surface separate.
  Two 28-second DTS-HD MA excerpts prepared locally with stereo AAC and
  byte-preserved compressed video. This costs cache space and preparation
  time. No lossless passthrough or subjective audio evaluation was verified.

## Frame pacing on the same scene

Use [the collector and report generator](../openxr/scene/bench/).
Each full-rate run covers at least 60 seconds after warm-up. Both eyes
use a shared 512² nonlinear density function resolved into separate
1024² images. The optical effect is fixed in the view. No fragment-density
map, eye tracking or optical timing equipment was used. Dawn uses WGSL,
Tint, its GLES backend and a scoped multiview adapter.

| Renderer | Hz | Returns/s | p99 ms | Stale/s | Early/s | Tears/s | Sampled GPU MHz |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 60 | 59.858 | 17.158 | 0 | 59.883 | 0 | 315 |
| GLES | 60 | 59.857 | 17.138 | 0 | 0 | 0 | 315 |
| Dawn | 60 | 59.858 | 17.155 | 0.550 | 0 | 0 | 315 |
| Vulkan | 72 | 71.804 | 14.325 | 0.361 | 42.417 | 0.014 | 315 |
| GLES | 72 | 71.820 | 14.352 | 0 | 71.931 | 0 | 315 |
| Dawn | 72 | 71.804 | 14.966 | 0.333 | 66.472 | 0 | 401.8 |
| Vulkan, interval 2 | 72 | 35.910 | 28.369 | 0 | 107.818 | 0 | 315 |

The half-rate sample lasted 36.758 s. All 1,320 intervals were within
1.5 times the two-refresh target. The early counter can exceed panel
rate at interval 2. Treat it as raw runtime telemetry. The timewarp
latency field returned zero, so no measured warp latency is available.
VrApi controlled asynchronous timewarp throughout. These numbers measure
application returns from SubmitFrame2. Native cadence, scanout, motion to
photon and input latency are distinct measurements.

Dawn was within 5% in returned fps at both settings. It had a higher GPU
clock sample and higher CPU costs at 72 Hz. In approximately ten seconds
the XR thread incurred 10,994,624 branch misses and 8,158,453 L1D refills
in Dawn, versus 4,613,459 and 5,837,505 in Vulkan. User-mode render-thread
counts exclude the compositor and other threads. The branch total was
unavailable. KGSL counters are GPU-wide and several channels produced
questionable readings. No defensible tile residency or register spill
counts were available. The runs used the sync-fd runtime before the
later ordered-layer and validation changes. The final runtime received
separate launch and CTS checks. One run per setting cannot establish
a thermal or latency guarantee.

## Diagnostic coverage

| Harness | Device result |
| --- | --- |
| [OpenXR CTS 1.1.65.0](../openxr/cts/) | Pixel Vulkan2 and GLES each 25/26, stock Vulkan2 22/26 |
| [Android 10 r16 Vulkan dEQP](../vulkan/marlin/cts/) | 41/41 focused, 196 multiview passes and 128 unsupported, 29 feature passes and 2 unsupported |
| [Dawn](../openxr/scene/dawn/) on both backends | Per backend, 33 selected native tests, two local checks, 46 GPUWeb cases with 604 passing subcases |
| [Ordered layers](../openxr/layer-test/) | GLES displayed 16 including eye-specific markers and alpha blending. Requesting 17 returned XR_ERROR_LAYER_LIMIT_EXCEEDED |

For the wider OpenXR selection, run `./run.sh Vulkan2 pacific.txt` or
`./run.sh OpenGLES pacific.txt` from openxr/cts after installing the
corresponding harness. The selector includes overlapping filters and
some names that match no standalone case in this build. Count distinct
executed cases. The controller interaction case stopped at a static sRGB
swapchain request. Stock Vulkan also failed xrLocateSpace, xrLocateSpaces
and xrLocateViews on mutable-image requirements. A seated travel test
kept VIEW orientation tracked with position valid and untracked. STAGE
matched LOCAL with bounds unavailable. Simulated input focus loss and
recovery left stereo rendering active.

The loaders, test APK packaging and native fixtures are adapted for API
25. Selections overlap. None of these results establish certification,
full browser compatibility, or support for cameras, positional tracking
or world anchors.
