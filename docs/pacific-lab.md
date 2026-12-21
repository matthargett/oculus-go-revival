# Pacific XR hardware notes

Start with [the standalone XR target and hardware evidence](pacific-xr-product.md)
for the Android 14 compatibility work, current Chromium, unmodified
Khronos clients and the proposed route to a separate compositor.

One Oculus Go running Android 7.1.1, Linux 3.18.31, Adreno 530. These are
development results. The [kernel port](../platform/pacific/linux44/)
now runs a temporary Android 14 environment with authenticated USB ADB.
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
Volume Down advances and a short Volume Up press opens. Hold Volume Down
to recenter. For a saved DS4 try PS once. If its light goes out, hold
Volume Up on the launcher for one second and release it, then hold
Share + PS on the pad until it flashes rapidly. Stay in the launcher
while it requests a connection. This does not accept new pairings.
A tracked Go remote or optional gaze dwell can select a card. A Bluetooth
keyboard and mouse are useful for [full-screen Android apps](../input/).
Avoid forwarding Android mouse events into VR Shell.

## What the hardware showed

* A pairing entry alone did not establish a working HID link. A DS4
  rejected its saved link key with HCI status 0x06, then the replacement
  pairing timed out at user confirmation. A fresh confirmed bond opened
  the HID channels for 054c:05c4. Android registered the virtual pad and
  the bridge received full reports. PS alone sometimes produced no radio
  request. Initiating the connection from the headset while the pad was
  rapidly flashing worked again, including with Wi-Fi restored. The new
  launcher command found the live link and showed the connected banner.
  Reconnecting from a cold boot using the volume button remains untested.
* The Go negotiated Bluetooth HID sniff subrating after the first 30 s.
  This DS4 then produced half-second gaps. A removable [interop table
  override](../input/SERVICE.md#ds4-report-gaps-on-pacific) changed the
  observed subrating from 768/48 slots to 48/48. In consecutive roughly
  one-minute captures, the original 776 intervals averaged 12.98 reports/s
  with p95 493.9 ms and max 525 ms. With the rule, 2,070 intervals gave
  34.52 reports/s with p95 56.7 ms and max 61.7 ms. A repeat gave p95
  31.9 ms. These measure incoming HCI reports. They exclude rendering
  and display latency. The change is specific to the tested address prefix
  and may increase power use. The installed Magisk copy matched the live
  configuration. Boot persistence remains unverified.
* Physical DS4 navigation, launch and PS return worked. The wearer saw
  the pointer track with lag before the polling change. Keep it still for
  one second after clicking the touchpad to recenter. A brush does not
  recenter. The 2D mouse worker checks foreground focus independently.
  D-pad and stick hold their selection until a deliberate turn. There
  is no physical position tracking. The final motion filter showed a peak
  quaternion component span of about 0.0004 in stationary minute samples.
  In a separate 2,347-report replay with deliberately seeded bias, peak
  drift fell from 18.27° to 0.62°. A clean start remained near 0.11°.
  An on-headset comparison by the wearer after tuning remains open.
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

## WebGL and OpenXR on Android 7.1

The [M119 port](../browser/m119/) registers an XR-thread SurfaceTexture
as a Viz target. It keeps the API 25 broker, handles one WebGL mailbox
per outstanding pose and copies the external texture with its Android UV
matrix into a packed stereo image. It is opt-in on Nougat. The checker
validated all 52 pinned source files, compiled selected production methods
for ARM64 and exercised 600 simulated transfers plus error cases on the
host. A complete ChromePublic build still needs an x86-64 Linux checkout.
The Mac had about 24 GiB free. The full browser, permission flow, GPU
process loss and actual Blink mailbox delivery remain unverified.

The [hardware probes](../openxr/host/) used the patched Activity and
the M119-pinned OpenXR 1.0.27 loader with the JNI fix. They used separate
processes for presentation and production. Each sent 600 accepted stereo
frames through one 2048×1024 image. The OES transform inverted Y. Both
eyes had the expected upright, distinct markers at frames 1, 300 and 600.

* The EGL producer completed 600 swaps, matched by timestamp.
* The installed WebView 61 rendered a local JavaScript page using WebGL 2.
  The consumer rejected an initial blank buffer and checked the frame
  sequence in both eyes on every submission. The 599 intervals from
  sample 1 to sample 600 took 30.376 s, about 19.72 accepted frames/s.
  This includes JavaScript callbacks, a virtual display and synchronous
  validation readbacks. It measures the diagnostic path. The fixture
  leaves navigator.xr untouched.

The two Android paths worked on the original Go kernel and OS. Neither
requires an AHardwareBuffer allocation. The browser build is a separate
test of that transport in Chromium.

## Prism sampling and the 60 Hz limit

The checkerboard changed abruptly during pitch even at the center of an
eye. A point sample could cross a distant tile seam in a fraction of a
degree. [Prism](../openxr/scene/) now integrates checker coverage over
the pixel footprint, including in reflections. Each eye keeps a central
region of 1:1 sampling around its own forward ray. The six-tap SSGI
gather runs at scene resolution. Vulkan, GLES and Dawn use the same
sampling rule. The defaults are 384² shaded, 1024² submitted and a 10%
central span. Peripheral detail is still reduced.

In a 90° FoV model, stepping pitch by 0.005° across the twelfth floor
boundary near 9.06° changed center coverage by up to 100 percentage
points with point sampling. With the filter the maximum step was 4.52
points at 1024². This isolates checker coverage before lighting, head
motion prediction and optics. It needs a wearer check.

### Three-minute Pixel Vulkan trials

**Full shading reached 448² per eye.** At 464², stale frames rose
from 0.450/s to 1.039/s. No uniformly supersampled
size tested came close to sustaining 60 Hz. Each half of the physical
panel is 1280×1440 before masking and distortion. Fully shading that
rectangle yielded 8.75 stereo returns/s. At 1536² it fell to 6.98/s.

**Foveated output reached 1824² per eye with a fixed 320² scene.** At
1840² the stale rate rose from 0.567/s to 0.750/s. A 1536² output
provided more margin at 0.228/s. The app keeps a smaller 1024² output
to spend more samples on the scene itself.

One stationary Go, Android 7.1.1, Adreno 530, VrApi at 60 Hz, interval
one, dual lights, volumetric shadows, reflections and SSGI. Each row
uses [the quiet collector](../openxr/scene/bench/SWEEP.md) with a
10-second warm-up and at least 180 seconds of whole 60-return batches.
The GPU column is the median of periodic busy readings. Window and slot
percentages come from submission timestamps. Stale/s is sampled from
VrApi. The gate requires at least 59.4 stereo returns/s, 99% of windows
and estimated slots on target, at most 0.6 stale/s and zero sampled
tears or throttling. It cannot count unique physical scanouts.

| API | Shaded | Submitted | Seconds | Stereo/s | p99 ms | Windows % | Slots % | Stale/s | GPU busy % | Result |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Pixel VK | 448×448 | 448×448 | 180.43 | 59.858 | 17.058 | 100.000 | 100.000 | 0.450 | 74 | pass |
| Pixel VK | 464×464 | 464×464 | 180.43 | 59.858 | 17.024 | 100.000 | 100.000 | 1.039 | 79 | miss |
| Pixel VK | 320×320 | 1536×1536 | 180.43 | 59.858 | 17.060 | 100.000 | 100.000 | 0.228 | 72 | pass |
| Pixel VK | 320×320 | 1792×1792 | 180.43 | 59.858 | 17.057 | 100.000 | 100.000 | 0.550 | 83 | pass |
| Pixel VK | 320×320 | 1824×1824 | 180.44 | 59.852 | 17.047 | 99.444 | 99.991 | 0.567 | 83 | pass |
| Pixel VK | 320×320 | 1840×1840 | 180.43 | 59.858 | 17.018 | 100.000 | 100.000 | 0.750 | 85 | miss |

At 320² the requested 16% central span is capped at 160 output pixels.
This stresses texture import, resolve and presentation. It adds samples
near the optical axis at the expense of the periphery. Uniform
supersampling would require shading every output pixel above native
resolution. These are observed cutoffs on one headset. Near the limit,
thermal state and scheduling can change which sizes pass.

### Short checks

The fully shaded panel and above-panel tests saturated the GPU. Both
ran at a median 99% busy. All three default builds showed stereo
images in Android screen captures at different animation times. The
other rows test startup, submitted extents and the revised defaults.
Short trials cannot establish a sustained pass.

| API | Shaded | Submitted | Seconds | Stereo/s | p99 ms | Windows % | Slots % | Stale/s | GPU busy % | Result |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Dawn | 384×384 | 1024×1024 | 16.04 | 59.858 | 16.982 | 100.000 | 100.000 | 0.125 | 67 | short pass |
| GLES | 384×384 | 1024×1024 | 16.04 | 59.858 | 17.014 | 100.000 | 100.000 | 0.000 | 79 | short pass |
| Pixel VK | 448×448 | 448×448 | 24.06 | 59.858 | 16.962 | 100.000 | 100.000 | 0.625 | 73 | short miss |
| Pixel VK | 1280×1440 | 1280×1440 | 20.58 | 8.745 | 117.356 | 0.000 | 14.610 | 44.000 | 99 | short miss |
| Pixel VK | 1536×1536 | 1536×1536 | 25.78 | 6.983 | 150.798 | 0.000 | 11.666 | 33.333 | 99 | short miss |
| Pixel VK | 384×384 | 1024×1024 | 16.04 | 59.858 | 17.068 | 100.000 | 100.000 | 0.125 | 68 | short pass |
| Pixel VK | 320×320 | 1664×1664 | 25.06 | 59.858 | 17.061 | 100.000 | 100.000 | 0.360 | 76 | short pass |
| Pixel VK | 320×320 | 1792×1792 | 24.06 | 59.858 | 17.017 | 100.000 | 100.000 | 0.583 | 84 | short pass |
| Pixel VK | 320×320 | 1808×1808 | 16.04 | 59.857 | 17.050 | 100.000 | 100.000 | 0.562 | 82 | short pass |

The first 1808² attempt failed before rendering. The original importer
rounded height to 32 rows. The Go returned a 1856-pixel stride and
exactly 1808 rows. An [allocation sweep](../vulkan/marlin/app/README.md#check-gralloc-geometry)
found the requested height at every square size from 320 to 2048 in
16-pixel steps. After correcting that check, all six shared images at
1808² imported. The earlier successful 32-aligned trials used identical
geometry. Only the metadata check changed.

To repeat from `openxr/scene/bench`, vary the eye size and keep
`--inner 0` for full shading or `--inner 320 --center 16` for a fixed
scene budget. Use a separate directory for each run.

```sh
python3 -B sweep.py --quiet --api pixel --eye 1824 --inner 320 --center 16 --seconds 180 --out runs/resolve-1824
python3 -B sweep.py --quiet --api pixel --eye 448 --inner 0 --seconds 180 --out runs/uniform-448
python3 -B summarize.py runs/resolve-1824 runs/uniform-448
```


## Earlier Prism measurements with two directional lights

The first dual-light [Prism](../openxr/scene/) build renders amber and blue lights,
moving penumbrae and a one-bounce reflection with direct lighting and
shadowing on its receiver. Four rounded shadow volumes affect the view
ray in fog. Screen-space indirect light uses three opposed pairs of
samples within one eye. These are real-time approximations. Each image
uses an application-side multiview pass and a nonlinear 320²-to-1024²
resolve. Dawn uses its GLES backend. The original table below uses a
different shader and higher input resolution.

The first Vulkan lighting experiment at 512² ran near 42 fps on the
72 Hz panel. Evaluating the two constant directions separately reached
62–63 fps in a short test before adding SSGI. At 384² we saw 72 returns/s
alongside 72 stale frames/s. Skipping distant SSGI and reducing the inner
size improved pacing. This trades peripheral detail for time. The center
keeps the output texel spacing. Check straight edges and moving highlights
in the headset before choosing a default for another scene.

Each full-rate sample below covers at least 60 seconds after warmup.
Run the [collector](../openxr/scene/bench/) with `--inner 320 --lighting`.
The long column counts app return intervals over 1.5 refresh periods.
The half-rate row normally exceeds that threshold. Stale and tear rates
come from VrApi. These counters and the app intervals measure different
parts of presentation. Clocks are samples, not locked settings.

| Renderer | Hz | Returns/s | p99 ms | Stale/s | Tears/s | Long | GPU MHz |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 60 | 59.858 | 17.216 | 1.050 | 0.000 | 0 | 401.8 |
| GLES | 60 | 59.858 | 17.241 | 0.000 | 0.000 | 0 | 315 |
| Dawn | 60 | 59.858 | 17.289 | 0.000 | 0.000 | 1 | 401.8 |
| Vulkan | 72 | 71.821 | 14.413 | 0.694 | 0.000 | 0 | 510 |
| GLES | 72 | 71.821 | 14.457 | 0.708 | 0.000 | 0 | 401.8–510 |
| Dawn | 72 | 71.804 | 14.409 | 1.764 | 0.000 | 1 | 510 |
| Vulkan, interval 2 | 72 | 35.910 | 28.286 | 0.000 | 0.000 | 1320 | 315 |

The Dawn app met the 5% target in returned fps at both refresh rates.
At 72 Hz its render thread counted 2.390 billion cycles, 11,055,793
branch misses and 8,473,994 L1D refills in about ten seconds. Vulkan
counted 1.159 billion cycles, 4,786,138 misses and 5,992,743 refills.
At the same refresh rate Dawn reported more stale frames than Vulkan.
Neither result establishes equal GPU cost, latency, thermal headroom or
register spills. Asynchronous timewarp remained active in every run.

## Original Prism baseline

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

## Pacific kernel 4.4.302

The [kernel port](../platform/pacific/linux44/) builds an ARM64
Image.gz-dtb from the LineageOS 21 Marlin tree and the original Oculus
sources. The [RAM diagnostic](../platform/pacific/linux44/PROBE.md)
reached a static ARM64 init on an EVT headset. The first four temporary tests
left both 64 MiB boot partitions byte-identical by SHA-256. Android
7.1.1 returned on slot B with Linux 3.18.31.

### Prebuilt LineageOS 21 on the Go

The [Sailfish recovery lab](../platform/pacific/linux44/LINEAGE.md)
started Android 14 init and secure USB ADB on 4.4.302-pacific. The shell
reported API 34, aarch64 and UID 2000. Neither UFS storage nor Google
services were required. The recovery return timer and both raw boot
partition hashes were checked after every trial. Three early graphics
boots reset prematurely when the deferrable watchdog timer slipped past
the bark deadline. The Pacific timer fix leaves the watchdog enabled.

The [read-only framework test](../platform/pacific/linux44/FRAMEWORK-LOOP.md)
reuses the signed March 17, 2024 Sailfish system image. The compressed
volume held 2,204 files and all 32 APEX payloads mounted. A separate
[graphics volume](../platform/pacific/linux44/ALLOCATOR.md) supplied the
HIDL allocator, mapper and Adreno drivers. Android 14 allocated two
independent 1280×1440 RGBA8 images with stride 1280. GLES 3.2 reported
six multiview views. Direct and multiview draws, including an imported
two-layer AHardwareBuffer, passed 14,745,600 pixel comparisons. Vulkan
1.1.87 reported multiview and external Android hardware buffer support.
No emulation layer was needed for these views.

#### APK rendering and panel readback

The [API 34 renderer test](../platform/pacific/linux44/app/APP-PROCESS.md)
read each APK through the real framework and loaded its ARM64 renderer
into a separate process with Android 14 system graphics dispatch.
Pixel and GLES used the existing APKs. Dawn needed an EGL robust-access
retry on Adreno V@384.0. In the earlier compatibility test, the stock Go
EGL stack used V@393.0. Driver versions are specific to the API and build.

| APK renderer | Left / right first-frame hash | Different pixels out of 1,843,200 |
| --- | --- | ---: |
| Vulkan | ffec19fc / 266057f9 | 521,125 |
| GLES | 550b0c9c / 1628876d | 521,230 |
| Dawn GLES | ff35989d / ad4d466c | 521,229 |

Each eye changed at one second and reproduced its original hash at time
zero. Each exported 2560×1440 PPM matched its independent reference
byte for byte. The [panel test](../platform/pacific/linux44/PRISM-PANEL.md)
displayed those captures, with and without the factory RGB mesh, at
both rates. All 12 combinations passed four independent eye/link
challenges and returned to baseline. Across 540 intervals per mode
the measured ranges were 16,673–16,713 µs and 13,916–13,929 µs. Both
links were verified with hardware signatures. These timings measure
refresh of a staged still, with no application pacing or optical latency
inference.

On **Android 7.1.1** three separate [instrumented APKs](../openxr/scene/full-eyes/README.md)
submitted through OpenXR with a 64 mm baseline. Both full-size eye images
matched their own lighting output with zero mean RGB error. On **Android
14** the APKs ran through a command-mode host. Activity Manager and an
XR compositor still need integration. No live Android 14 XR session,
timewarp, audio or movie playback is implied.

#### Android 14 service startup

The [managed startup test](../platform/pacific/linux44/ZYGOTE.md)
preloaded 17,299 classes and forked a real system server as UID 1000.
The APEX daemon reported 32 successful package mounts, with 24 initial
mounts still busy. An earlier run published the activated property even
when all 32 failed, so check the mount records. The display-disabled boot
registered 25 services including installd and activity_task. SurfaceFlinger
waited for IComposer 2.1. The shell could not reach Activity Manager.

The [composer profile](../platform/pacific/linux44/COMPOSER.md)
brought up hardware composer, both SurfaceFlinger interfaces, Zygote and
the system server. The primary display was on at 1440×2560, with one
72 Hz mode and a reported 13,888,888 ns period. SurfaceFlinger reported
scheduling permission errors. It did not expose the 60 Hz mode verified
by direct scanout. The [BLAST layer test](../platform/pacific/linux44/stereo/README.md)
rotated all three APK reference frames clockwise at 1:1 and recaptured
the Android display. All 11,059,200 RGB positions across six eyes matched.
The verifier also rejected a deliberately mismatched frame.

The initial package scan waited for precompiled files on the other
system partition. Disabling that copy request in the temporary guest,
preparing RAM directories and starting idmap2d let Package Manager
scan 165 system packages and reconcile 145. BatteryService then stopped
the system server because IHealth was absent.

The [health profile](../platform/pacific/linux44/HEALTH-LAB.md)
registered the signed IHealth 2.0 service. The main fuel gauge was
deliberately absent. The charge level from this profile cannot be trusted.
Preparing the three rollback directories fixed a RollbackStore exception.
The Go registered 92 Binder services including Activity Manager, Package
Manager and Window Manager. The physical display query returned 1440×2560.
Although Package Manager listed 133 packages for user 0, all three
installer requests failed in storage preallocation. Storage Manager did
not yet have its PackageManagerInternal reference. A separate test
placing verified packages under /data/app before system startup also
failed. The scanner collected their certificates and discarded all three
because it found no prior settings entries.

The [ART profile](../platform/pacific/linux44/ART-SERVICE.md) supplied
the classpaths to artd and prevented a trim request on the fresh tmpfs.
The framework reached 106 services, but ART reported 49 failed and 23
skipped optimization results. Streaming the Vulkan APK yielded an
application UID before post-install crashed on an uninitialized
permission controller. GLES committed without confirmation. The system
server died before Dawn could install. Both readiness flags were false.
In a separate isolated network trial, netd waited at least 40 seconds
for `bpf.progs_loaded`. The guest still lacked vold, storaged and lmkd.

#### App and media services in a RAM guest

The next image included the verified Lineage service programs, BPF
objects and the signed module index. The real BPF loader completed and
netd, storaged, lmkd and statsd started. ART reported 49 performed, 23
skipped and zero failed. The private volume service supports only user
zero and the temporary filesystem. It never manages Go partitions.

The shell saw 203 services on one run. Both Activity Manager readiness
flags turned true and Package Manager installed the Khronos broker,
the local runtime and all three Prism clients. That boot still failed.
The Android 14 permission service needed working app process isolation,
and the package list alone could not establish that apps could run.

| Failure on this guest | What changed |
| --- | --- |
| Test harness assumed a phone partition, Wi-Fi display lacked Wi-Fi Direct | Omit the phone block-device declaration and disable the forced display override in the private properties |
| Activity Manager could not read the installed modules | Include the verified 8,615-byte ModuleMetadata APK |
| User directories vanished before app startup | Add [six scoped attributes](../platform/pacific/linux44/TMPFS-XATTR.md) to the private tmpfs mount and mirror user data and profiles |
| Zygote suggested a missing CPU accounting option | The preceding message showed a read-only cgroup2 mount. Allow per-UID groups there and keep sysfs read-only |
| Shell rendered successfully but Settings could not create EGL contexts | Give the temporary [activity profile](../platform/pacific/linux44/ACTIVITIES.md) access to KGSL, ION and ashmem |
| SystemUI restarted on thread priority changes | Restore the inherited nice limit in Zygote |

#### Audio tests and limits

The donor provides 32-bit software audio factories alongside ARM64
AudioFlinger. The guest published audio policy, AAudio, the extractor,
metrics, media.player and the software codec store. A MediaCodec probe
decoded 12 HEVC frames including the expected pixel values and PTS, and
48,128 stereo PCM frames from a 48 kHz AAC fixture. The measured tone
was 1,000.33 Hz. See the [media profile](../platform/pacific/linux44/SOFTWARE-MEDIA.md).
These were synthetic streams on software decoders.

Separate DSP boots identified 251 DAIs, four codecs and 15 platforms.
Twenty-four Q6 names collide in a 32-byte buffer. Binding by hardware node
confirmed MM5, SLIMBUS_6_RX (16396) and tasha_rx4, then stopped before
codec probe. The machine defaults to one channel while the stock Go
headphone path selects two.

The disconnected low-latency stream timed out on its first 5 ms write.
A separate Q6ASM memory round trip returned 960 silent stereo frames over
a prefilled buffer. The 2.127 ms between log markers excludes Android
mixing, hardware routing and transducers. No physical sink participated.
See the [reproduction steps](../platform/pacific/linux44/avcs/asm/README.md).

#### Reaching Android boot completion

On the activity profile the software KeyMint provider registered under
UID 1017. Keystore2 started, and the normal lock settings service completed
first-user initialization. Keys and app storage were temporary. The Go's
physical keystore and boot control were absent. The RAM-only volume
follows Lineage's unencrypted and inactive-checkpoint branches. Rejecting
the latter call caused a reboot with reason `Checkpoint commit failed`.

The next image reached phase 1000, sys.boot_completed=1 and mBooted=true.
This did not guarantee the user had unlocked. ART had exited normally
after initial dex optimization. Framework clients subsequently waited
on artd, and the foreground watchdog reported a wait on the user data
preparation lock after 65 seconds. The activity profile now keeps a
bounded supervisor for clean exits of the signed ART service.

The remote submix test found all three synthetic markers with correlation
1.0 and a constant 4,096-frame displacement. Write-to-read intervals were
119.646, 152.524 and 153.675 ms. The actual buffer was 4,104 frames at
48 kHz. Android reported performance mode 0 and one underrun. The host
saw a timeout after the probe printed all three results. These measurements
include the software capture path and do not demonstrate low-latency
output or a speaker route.

#### Getting past the launcher and into OpenXR

The active boot tests use a temporary AOSP-derived user and the normal
package manager. They never import the stock Android user's credentials
or storage. The recovery transport has a separate service manager. All
application commands run in the guest as the Android shell UID.

| Check | Observation on the Go |
| --- | --- |
| User unlock | A null internal volume UUID arrived with no Binder output slot. Fixing that case let user 0 reach RUNNING_UNLOCKED and finish the boot broadcast. |
| First NativeActivity | Android reported a successful launch while NativeActivity crashed in getObbDir. Setting EXTERNAL_STORAGE in Zygote fixed the unmounted-volume fallback without exposing media. |
| Lineage HOME | Publishing the AppWidget feature started AppWidgetService. Boot 149 displayed QuickstepLauncher and registered 216 Binder services in one sample. |
| XR discovery | The official installable broker found the service and library. It returned an empty cursor with no runtime selected. All three apps exited with XR_ERROR_RUNTIME_UNAVAILABLE. The [optional default](../openxr/prism14/DEFAULT-RUNTIME.md) handles an empty guest using the loader's standard fallback. |
| MediaProvider | A separate exception came from storing user.uuid on a database file. The [opt-in mount](../platform/pacific/linux44/TMPFS-XATTR.md) accepts that file attribute up to 36 bytes. |

Android composition and panel output are separate tests. Boot 148 logged
562 atomic validation errors even though SurfaceFlinger could return
layers. The [pipe-width fix](../platform/pacific/linux44/COMPOSER.md)
eliminated those errors on boot 149. The next failure was a wait for
a future display commit. Retire fences repeatedly showed 13/12, then
14/13 after a ten-second timeout. KGSL reported a possible deadlock.

A regular MediaPlayer Activity completed the 1,021 ms AAC asset. The
[Cinema probe](../platform/pacific/linux44/cinema/README.md) also fed
180 stereo HEVC frames and 288,768 decoded PCM frames on boot 149. Only
six texture updates arrived while the display stalled. The independent
[stereo loopback](../platform/pacific/linux44/latency/README.md) detected
all 64 markers, yet the 960-frame window had 155 underruns. The speaker
path remains separate. The [shared boost regulator](../platform/pacific/linux44/avcs/passive/README.md)
had one software user in this guest. Both board revisions use that rail
for the display backlight and audio.

#### Three live OpenXR Activities

On RAM boot 150 the normal Package Manager installed the Khronos
installable broker, the optional system default in the Pacific runtime,
and three ARM64 diagnostic clients. Activity Manager cold-started all
three under user 0. They use the normal Khronos loader and the original
Prism scenes. All three negotiated the runtime, acquired a window and
reached FOCUSED. None used VrApi. The fixed seated projection used
63.5 mm IPD and 1280×1440 per eye with software foveation off.

| Client | Android cold start | XR frame 1 mismatched RGB positions | Later capture, differing L/R positions | MDSS completions/s |
| --- | ---: | ---: | ---: | ---: |
| GLES | 3,871 ms | 0 of 3,686,400 | 638,276 | 13.2 |
| Vulkan | 2,286 ms | 0 of 3,686,400 | 699,516 | 12.6 |
| Dawn with GLES | 2,730 ms | 0 of 3,686,400 | 650,622 | 12.3 |

The first comparison uses released eye images and the corresponding
window buffer. The [later captures](../openxr/prism14/CAPTURE.md) came
from SurfaceFlinger during animation. All three were 2560×1440, with
75 positive parallax matches and no reversed matches per capture.
Duplicated and swapped eyes failed on all three. The [fence adjustment](../platform/pacific/linux44/PRESENT.md)
eliminated ten-second waits in the retained log. Four invalid present
fence warnings remained. Dawn logged 600 posts. The MDSS samples include
startup, so they cannot establish sustained app rates. The configured
panel rate was 72 Hz. No optical latency, calibrated tracking, lens
distortion or asynchronous timewarp result follows from this test.

The motion reader was reachable but stayed in calibration. The runtime
reported tracked=0. A later movie install timed out under GPU load and
the package remained frozen, despite a successful shell start status.
An audio timing command in the same run hit its deadline without a result.

#### Low-latency playback registration

The Go registered MultiMedia5 with 42 controls and a single unopened
playback PCM on RAM boot 151. The [frontend check](../platform/pacific/linux44/avcs/frontend/README.md)
verified the channel map and volume control, rejected capture and
unregistered the card at 7.039 seconds. The DSP then shut down cleanly.
There was no connected backend.

The [wired route](../platform/pacific/linux44/avcs/wired/README.md)
requires SLIMBUS_6_RX and codec slots 146 then 147. The phone machine
driver also powers lineouts during setup. The [allocation fix](../platform/pacific/linux44/avcs/wired/slots/README.md)
avoids freeing one slice of a shared channel table when setup fails.
It passed 58 injected failures offline. It does not isolate the
amplifiers, validate the jack or apply the Go calibration. The display
shares the boost supply with the speakers.

RAM boot 154 verified the [Q6 receive channel map](../platform/pacific/linux44/avcs/q6map/README.md).
MultiMedia5 and the Q6 device for SLIMBUS_6_RX registered with 43 controls.
The local driver configuration started at zero, accepted 146 then 147
and matched the expected map byte for byte. Both disconnected PCMs
remained unopened. The registration released the Q6 state on teardown.
This tests the Linux setter. It sends no channel map or audio to the DSP.

The [passive amplifier check](../platform/pacific/linux44/avcs/passive/README.md)
in boot 156 found both enable pins configured as inputs at 3.32, 6.33
and 24.40 seconds. That gives no measured logic level and cannot confirm
speaker isolation. The sound card and LPASS were disabled for that
isolated image. A pre-existing stuck MDSS clock warning occurred before
the first sample. The probe returned to the original Android installation
at the end of its timer.

#### Normal Android media and display policy

Boot 152 kept the same compositor fixes and omitted the IMU. All seven
Cinema starts reached an end-of-stream result. The test uses a
six-second 30 fps Big Buck Bunny excerpt, software HEVC decoding and
a 48 kHz stereo AAC track. The 768×216 test frame has 320×180 active
pixels per eye with padding. This is a playback and routing check,
separate from the full-resolution Prism results.

The guest offered just one physical display mode, 72 Hz. Its default
60 Hz policy allowed apps 36 Hz. With the following commands **in the
RAM guest only**, the Android render rate and each app's refresh
reading changed to 72 Hz. The panel never changed mode. The current
hardware composer cannot fulfill Cinema's 60 Hz request for 30 fps.

```sh
cmd settings --user 0 put system peak_refresh_rate 72.0
cmd settings --user 0 put system min_refresh_rate 72.0
```

TextureView updated 178 times at 36 Hz and 180 times at 72 Hz with
the 3,072-frame streaming buffer. The full predecode control at 72 Hz
updated 161 times. Runs differed in warm-up state. The [direct path](../platform/pacific/linux44/cinema/DIRECT.md)
delivered 180 unique callbacks at both 2,048 and 3,072 frames. The closest grayscale match for one
SurfaceFlinger capture was source frame 118. Adjacent frames scored
similarly at 192×54. The correct eye
assignments had mean gray errors of 5.80 and 5.84 against 7.48 and
7.22 for reversed assignments.

| Direct SurfaceView | Negotiated audio buffer | Underruns before drain | Late releases | Median estimated queue tail |
| --- | --- | ---: | ---: | ---: |
| First trial | 3,072 | 0 | 0 | 118.3 ms |
| Smaller trial | 2,048 | 0 | 0 | 97.0 ms |
| First handoff from Dawn | 2,048 → 3,072 | 3 | 0 | 118.5 ms |
| Second handoff from Dawn | 3,072 | 0 | 19 | 118.3 ms |

Each run drained 288,768 stereo frames. The movie's software primary
granted AudioTrack low-latency mode. Each isolated direct trial had
one gap above 50 ms between codec-reported render timestamps. The
late count includes releases more than 33.333 ms behind the audio clock. All 142 retained per-frame records from the streaming TextureView
trial had render timestamps equal to the scheduled targets. In 140 the
callback arrived before that time. After the second handoff the p95
absolute difference between codec and audio timestamps reached 87 ms.
Matching every callback does not guarantee uniform presentation.
The Android diagnostic has no hardware PCM output or microphone route.
Neither timestamp alignment nor the estimated tail measures sound at
the ear.

The separate REMOTE_SUBMIX timing harness got normal mode. Both
comparisons matched all 64 markers per trial with zero underruns
and zero marker gaps. These times include both writing and reading.

| AudioTrack frames | Median | p95 |
| ---: | ---: | ---: |
| 4,104 control A | 159.196 ms | 179.290 ms |
| 2,048 | 117.337 ms | 118.094 ms |
| 4,104 control B | 155.887 ms | 176.781 ms |
| 3,072 | 134.685 ms | 135.456 ms |

#### Where Prism spends its frame time

On the same boot the guest reported 214 services after the app tests.
All three [instrumented clients](../openxr/prism14/timing/README.md)
used the standard loader again, saw the 72 Hz app rate and repeated
the exact RGB comparison at 1280×1440 per eye. Measured submissions
were 13.38 fps on GLES, 12.62 on Vulkan and 12.52 on Dawn using GLES.
KGSL reached 652.8 MHz with almost continuous GPU work. In Vulkan the
scene alone cost 70.85 ms on the GPU. The 77.55 ms presentation call
overlapped most of that work. The XR frame wait took 4 µs. Eliminating
the CPU wait alone cannot recover the 16.67 ms budget at 60 fps.
These are short runs. Two invalid present-fence warnings remained.

#### Reopen Cinema from the Prism apps

On boot 153, Android went to sleep during package setup. The early
Cinema command reported success with no focused window. The IMU
stream, previously close to 1 kHz per sensor, stopped after sleep.
The reader exited and the runtime reported peer=0 and tracked=0 on
wake. The [launcher test](../openxr/prism14/CAPTURE.md#launching-from-a-clean-guest)
now includes a temporary screen timeout option. Boot 155 verified the
change and restoration in the disposable user.

The working procedure was to wake the guest, resolve each installed
launcher component with MAIN + LAUNCHER and pass that component to
Activity Manager. No playback parameters were supplied. A package-only
request for Cinema failed to resolve. This tests launcher intents and
app focus. It does not exercise selecting a tile with a controller.

* [Cinema](../platform/pacific/linux44/cinema/README.md) used the
  3,072-frame direct streaming path on both launches, including the
  handoff from Dawn. Each run had zero reported audio underruns before
  drain and zero late releases. Both delivered 180 unique HEVC callbacks
  and drained 288,768 stereo frames. Both had two gaps over 50 ms
  between codec-reported render timestamps. The closest match was
  source frame 71 in the correct order.
* Vulkan and Dawn cold-started in 1,550 and 1,773 ms. GLES was already
  running when its launcher intent arrived after the first movie.
  Both cold launches passed the complete checker. For GLES the strict
  check lacked Android's Displayed event. The previous cold run on
  boot 150 passed. This time an independent check confirmed successful
  loader negotiation, focus, frame submission and zero mismatched RGB
  positions. The same GLES window had focus before and after capture.
* All three later captures showed positive foreground disparity, with
  70 matches on GLES, 77 on Vulkan and 73 on Dawn. None reversed.
  Duplicated and swapped controls failed for each. This run also
  recorded 43 invalid present-fence warnings around startup and sleep.
  These results do not establish seamless display suspend or resume.

#### Memory pressure during launcher handoffs

Boot 155 changed the temporary user's 60-second timeout to five minutes
and restored it before reboot. User 0 was unlocked, the framework was
booted and 214 services were registered. The IMU reader delivered samples
but reset several times. It did not finish calibration. GLES and Vulkan
passed the full eye checks with 76 and 67 positive blocks respectively
and no reversed blocks.

Zygote reported four failed forks with ENOMEM at the next handoff.
Activity Manager reported success for Dawn, but Vulkan retained focus.
No Dawn process reached its renderer on this run. The previous demos had
entered IDLE with no teardown records. Each can hold 42.19 MiB of eye
images plus the renderer's working images. Three screenshots, a copy of
the sealed audio volume and staged packages occupied another 61.5 MiB of
tmpfs. These are possible contributors. The log does not identify which
allocation or limit failed.

Both six-second Cinema launches reached 180 callbacks. The first had one
audio underrun and 20 late video releases. The second had four underruns
and 96 late releases. Full window dumps during playback held Android's
window manager lock for up to 870 ms. DisplayManager logged 35 rejected
60 Hz requests. A successful codec count alone misses these failures.

#### Closing each demo before relaunch

Boot 157 used the same temporary image as boot 155. Android booted user
0, registered 214 services and installed the six packages. For this run
each API 34 demo finished when the next fullscreen app took over.
The loader, client DEX and renderer binaries were byte identical to the
previous run. Other changes included removing temporary staging files,
releasing each verified screenshot and limiting window queries. The RAM
disk used 44 KiB after initial staging cleanup and 40,280 KiB after
package installation and removal of the staged APKs. There were no
failed Zygote forks. No single change was tested in isolation.

| MAIN + LAUNCHER | Cold start | Frames at XR close | Later eye differences | Correct / reversed blocks |
| --- | ---: | ---: | ---: | ---: |
| GLES | 4,166 ms | 82 | 683,279 | 81 / 0 |
| Vulkan | 2,444 ms | 75 | 676,744 | 78 / 0 |
| Dawn on GLES | 2,549 ms | 64 | 628,082 | 74 / 0 |

Every cold start negotiated with the OpenXR loader, reached FOCUSED
and passed the 1280×1440-per-eye comparison at all 3,686,400 RGB
positions. Later SurfaceFlinger captures each had two lit eyes with
different images. Swapping and duplicating the eyes failed all six
controls. The extra GLES reopen initially used an unsupported helper
selector. Calling the resolved launcher component directly produced
a 1,331 ms warm start with another successful stereo comparison. The
guest timeout was restored. Eight invalid present-fence warnings
remained. The sensor stream reported phase 1 and tracked=0, with a
peer disconnect during the handoff. These are fixed-view app tests.

The [Cinema player](../platform/pacific/linux44/cinema/README.md)
opened in landscape with a 2560×720 movie layer at (0, 360). Its
captured image matched the expected eye order, closest to source frame
137. Android reported no rejected 60 Hz votes. Only 72 Hz was available.

| Run | Audio mode | Effective frames | Underruns before drain | Late releases | Median estimated queue tail |
| --- | --- | ---: | ---: | ---: | ---: |
| Cold, with screencap | Fast | 3,072 → 4,104 | 1 | 146 | 138.9 ms |
| Return from Dawn | Fast | 3,072 | 0 | 0 | 118.4 ms |
| Software submix | Normal | 3,072 → 4,104 | 14 | 34 | 138.7 ms |

All three launches returned 180 matching render callbacks. Only the
second passed the combined steady audio and codec check. Even that run
had three codec timestamp intervals over 50 ms. The [independent audio
probe](../platform/pacific/linux44/cinema/loop/README.md) identified
all twelve stereo sections at the software mixer. The weakest channel
correlation was 0.94237. Three changes in sample spacing, the largest
17,408 frames (362.7 ms), preclude a stable timing estimate. The software
submix denied fast mode. The normal software primary granted it.
SurfaceFlinger and audioserver had zero nice and realtime priority limits.
No test routed sound to a physical device.

#### Verifying Cinema's decoded soundtrack

Boot 158 used the same temporary image and identical Prism packages.
Cinema reserved at least 32,768 frames of decoded AAC ahead of the
AudioTrack writer. Its fast output still defaulted to 3,072 frames.
For normal mode the requested size now respects the reported minimum
within capacity. No screenshots or live window dumps ran during the
movies. These changes prevent attributing the improvement to any one
of them. The five trials each lasted six seconds.

| Start | Buffer / mode | Audio ready | Median estimated tail | Late releases | Intervals over 50 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Cold launcher | 3,072 fast | 1,292 ms | 118.55 ms | 0 | 1 |
| Software mixer A | 4,104 normal | 1,839 ms | 141.08 ms | 2 | 4 |
| Launcher after Dawn | 3,072 fast | 1,086 ms | 118.28 ms | 0 | 2 |
| Software mixer B | 4,104 normal | 2,002 ms | 141.11 ms | 1 | 2 |
| Warm explicit option | 2,048 fast | 1,640 ms | 97.07 ms | 0 | 1 |

All five starts delivered 180 matching codec callbacks and drained
288,768 stereo frames at 48 kHz with zero underruns before drain.
There were no empty queue polls. The longest observed writer loop gap
was 5.152 ms. Audio ready measures stream setup until the request to
play. Late releases exceeded the audio clock by 33.333 ms. The intervals
are between codec-reported render timestamps. They cannot verify the
displayed cadence. Two invalid present-fence warnings remained.

Both independent software mixer runs matched all 12 stereo patches
with no spacing changes. The lowest correlation was 0.94237. The
estimated interval from nominal playback to submix read had a median
between 90.70 and 127.30 ms in A and between 89.21 and 119.97 ms in B.
These are bounds derived from observed timestamps. The corresponding
p95 ranges were 103.77 to 140.36 ms and 99.10 to 129.87 ms.

Dawn again negotiated OpenXR, passed the eye check and closed after
76 frames. The smaller fast buffer saved about 21 ms of estimated
queue time on one warm trial. Keep the 3,072-frame default pending
repeat trials with the smaller size under cold and handoff load. No
software queue or loopback measurement establishes audible latency.
No analog output or input was connected to the RAM guest.

#### Prism tracking and lens correction on Android 14

A Pacific EVT ran the [calibrated reader](../openxr/prism14/MOTION.md)
and the [rotational compositor](../openxr/prism14/LENS.md) in disposable
LineageOS 21 guests using the 4.4.302 kernel. This is an application-level
OpenXR runtime. The image resolved HOME to Quickstep. The package and
settings probes found no Android XR system interface, tracking-loss option
or Google Play services.

[Prism Home](../openxr/prism14/home/README.md) supplies a stereo menu.
It uses the owner's RGB mesh, stays fixed to the head and leaves the HOME
role alone. In boot 159, injected Right and Select keys opened GLES.
In 161, Up and Select toggled the tracking-loss tile. Down and Select
opened Vulkan with the fade extra. The runtime logged that choice. Direct
GLES and Dawn launches used hold. A host test exercised the fade and
recovery timing. No sustained hardware outage or physical controller test
was recorded.

##### Heading while resting

The diagnostic uses the unit's accelerometer and gyroscope calibration
matrices and a stationary startup. The reader checks estimates from five
blocks of samples before adapting gyro bias. A steady turn slower than
roughly 0.061°/s can still be mistaken for bias. There is no absolute
heading, position tracking, boundary or camera service.

| RAM boot | Calibration | Yaw change at 120 s |
| --- | --- | ---: |
| 159 | Startup bias only | 10.18° |
| 160 | Thermal profile, no accepted bias adjustments | 2.88° |
| 161 | Thermal profile and block estimates | 0.086° |

Boot 161 changed by 0.241° over 230.11 s. The IMU temperature went from
52.5 to 59.5 °C and the reader accepted 231 adjustments. Different
starting temperatures and launch times limit causal comparisons.
No deliberate head sweep was recorded. Test the live yaw, pitch and
roll directions through the lenses before using this for comfort tests.

##### Shading and display cadence

All three builds use uniform shading, a single sample and two independent
1280×1440 output images. The scene pass calculates silhouettes inside a
fullscreen primitive, so multisampling that primitive would not resolve
the scene edges. The shader keeps the footprint-filtered floor, both
lights, soft volumetric shadows, reflections and six-sample SSGI. Dawn
uses its GLES backend. The user-visible panel mode was 72 Hz.

| Boot | Shading per eye | Vulkan fps | GLES fps | Dawn fps |
| --- | --- | ---: | ---: | ---: |
| 159 | 576×648, original shader | 35.82 | 35.97 | 36.03 |
| 159 | 576×648, conservative shadow culling | 35.90 | 36.01 | 36.00 |
| 160 | 640×720, culling | 35.16 | 35.96 | 35.98 |
| 161 | 576×648, culling, GPU queries off | 35.66 | 36.00 | 35.89 |

Use [the interval counter](../openxr/prism14/scaling/README.md) to count
successful projection submissions after 12 warm-up frames. Divide total
submissions by total elapsed time over complete groups of 24. The first
samples ran for 12.7–16.1 s, boot 160 for 26–28 s and boot 161 for
34.8–37.0 s. Early windows included screen captures. A 512×576 Vulkan
retest averaged 35.10 fps over 18.46 s and still showed a 153 ms gap.
The lower setting offered no consistent advantage.

At 640×720, average GPU draw times were 21.55 ms on Vulkan, 18.71 ms on
GLES and 20.09 ms on Dawn. The corresponding SurfaceFlinger layer samples
measured 55.60, 71.92 and 66.63 presentations/s. Each sample used about
126 intervals. Nine later KGSL samples during Dawn measured 98.8% busy
at 652.8 MHz. This includes other GPU work. On this guest the diagnostic
shell needed `toybox printf` to read out the hardware sample script.

In 161, the compositor posted 2,521 Vulkan, 2,438 GLES and 2,436 Dawn
pairs in complete reporting windows after initialization. Respectively
1,256, 1,215 and 1,221 reused a submitted pair, with the latest orientation
applied independently. The maximum observed angular difference was only
0.0074° in these stationary windows. These counters cannot establish
motion-to-photon latency or behavior during a fast turn.

The nine main captures across 159–161 passed per-channel checks across both
interiors, the curved boundaries and the red-only fringe. An earlier
flat image failed the same verifier. The final 161 left and right images
differed at 1,399,368 Vulkan, 1,399,034 GLES and 1,399,729 Dawn pixels.
These are coverage and stereo difference checks. The earlier byte-for-byte
flat resolve test cannot be used on a curved and reprojected image.

##### Retiring Vulkan fences

Boot 162 repeated the same clients with the submission-number fence
change. Capture ran after the timed windows. App fps uses the interval
counter above. Posts count completed compositor calls after its first
report. SF Hz measures successive actual presentation times in a short
SurfaceFlinger layer sample. GPU busy combines nine KGSL busy/total pairs.
The worst gap is between app submissions after warm-up.

| Client | Time (s) | New pairs | App fps | Posts/s | SF Hz | Worst gap (ms) | GPU busy |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 38.70 | 1392 | 35.97 | 70.15 | 67.13 | 58.1 | 98.65% |
| GLES | 36.70 | 1320 | 35.96 | 71.54 | 71.92 | 62.0 | 84.36% |
| Dawn | 37.53 | 1344 | 35.81 | 70.63 | 70.25 | 78.9 | 88.02% |

The Vulkan worker reported 38 complete one-second intervals after startup.
Eye reacquisition took at most 124 µs, but the application waited as long
as 39.0 ms for the compositor mutex. The first interval included 137.5 ms
of startup contention. The shorter maximum gap than in boot 161 is encouraging.
Capture and thermal conditions changed as well. The panel rate alone does
not establish 72 presentations per second, and these short runs cannot
establish sustained thermal performance.

All three post-timing captures in 162 passed the same lens checks. The
left and right sides differed at 1,399,186 Vulkan, 1,390,543 GLES and
1,393,415 Dawn pixels. The worker had a fresh late pose for 2,684 of
2,684 Vulkan posts, 2,516 of 2,516 GLES posts and 2,558 of 2,560 Dawn
posts in the counted windows. Over 260.06 s the stationary reader's yaw
changed by 0.424°. The maximum sampled deviation was 0.465°. The extra
failed-draw guard in the published branch was host-compiled after this
run. No submission failure was induced.

Boots 159 through 162 used temporary RAM images. Both boot partitions
matched the pre-trial hashes after each return to Android 7.1.1 on slot B.

#### Queue latency and memory on Android 14

[Follow-up RAM boots](pacific-queue.md) measured the app, timewarp worker
and focused surface separately. They also compared the warped stereo
image with Android 7 and measured app memory headroom on both systems.

#### Updating the same stereo layer

Once the permission service was available, the shell UID repeated the
three reference captures byte for byte. The next [frame sequence
test](../platform/pacific/linux44/motion/README.md) published new
renderer output on the Go and held one BLAST layer per backend for
three samples. Scene time advanced from 0 to 1 second and returned
to 0. All nine composed frames matched the corresponding source eyes
across 33,177,600 RGB positions. The final captures reproduced the first.
Comparing the middle scene with the first capture deliberately failed.

| Backend | Changed pixels in left eye | Changed pixels in right eye |
| --- | ---: | ---: |
| Vulkan | 765,053 | 760,455 |
| GLES | 765,073 | 760,492 |
| Dawn GLES | 765,073 | 760,491 |

Each count compares two times in the same 1280×1440 eye. The test uses
a CPU copy and a 300 ms hold before capture. It checks orientation,
resolution and updates. It gives no evidence of continuous XR presentation,
optical alignment or delivery rate. The 34 temporary LineageOS trials
all returned to Android 7.1.1 with the original boot hashes and slot.

A repeat build retained the timestamps of staged files despite the
default timestamp supplied to gen_init_cpio. Normalizing the temporary
copies produced two byte-identical 156-second diagnostic images. The
kernel and both board descriptions matched the hardware trial. The 354
ramdisk entries matched apart from modification times.

### Display handoff

The first return via fastboot lost the persistent log. Direct return
to Android preserved the PID 1 marker. Enabling the display initially
registered only 720×2560 and then panicked during splash handoff. The
EVT tree requested a disabled MPP5 pin. Dropping that reference while
retaining GPIO11 and handling a failed controller setup let both links
probe. On the next RAM boot four CPUs started, fb0 registered 720 + 720
by 2560 at 1.225 s, PID 1 ran at 1.784 s and restart began at 3.787 s.

Read-only sysfs reported a 1440×5120 virtual buffer at 32 bpp. The BOE
definition selects 72 Hz but dynamic refresh was unreadable. No pixels
were written in that initial test. That boot had
no Android, Bluetooth, KGSL, storage, charging, USB or tracking stack.
Audio pinctrl and flash LED probes still failed.

### Active RAM diagnostics on an EVT

We checked both 64 MiB boot partitions by SHA-256 before and after
each of 23 further temporary boots. All matched. The last run ended in
Android 7.1.1 on slot B with Linux 3.18.31 and non-root ADB. The
[active lab](../platform/pacific/linux44/LAB.md) runs one bounded worker
at a time under an ARM64 init. The sensors stream together. The tests
do not measure contention under an Android compositor.

#### Stereo and strobe

The first display runs got regular vsync even when left-only brightness
commands timed out. LK left synchronized command DMA enabled. Restoring
the 3.18 host configuration at LINK_READY let the left DSI host send DCS
on its own. Both eyes span both links, with logical left at raw rows
0–1279. The Go's 63.50 mm lens spacing places the reticles about 32
pixels outward from their half-panel centers. We checked both the local
calibration mesh and factory fallback on the host and used the local
RGB mesh on the Go.

| Requested | Measured | Min–max interval | Outside ±5% | Trace pulse start / width registers |
| --- | ---: | ---: | ---: | ---: |
| 60 Hz | 59.943 Hz | 16,679–16,685 µs | 0/90 | 602 / 49 |
| 72 Hz | 71.923 Hz | 13,900–13,906 µs | 0/90 | 502 / 41 |

Each mode alternated pages, changed four eye/link regions independently
and restored the original signatures. All twelve pairs of DSI signatures
matched across the traced and untraced runs. The trace showed a 16-byte
command transfer at each change and after switching off. The width
register counts groups of four rows. This confirms command delivery
to the display interface.

A separate through-lens test held each chart for 15 seconds. The wearer
confirmed both the 60 Hz and 72 Hz patterns were upright and aligned.
All 12 signature pairs matched the combined run. This confirms the test
chart on one device. Measuring persistence and motion-to-photon latency
still requires optical instrumentation.

#### Adreno and sensor streams

KGSL reported chip 05030004, 1 MiB GMEM, a 48-bit GPU address space
and PM4/PFP 5ff066/5ff08a. A fixed command in a normal allocation
retired as timestamp 1 and wrote 0x53005300 to its own page. The
command bytes and guards were intact. GPMU still reports unknown
header ID 6 and the bus monitor reports a transition warning. The
subsequent native tests below exercise the driver and shaders.

The 4.4 regulator path needed the fixed PM8994 LVS2 description for
SPI. The final 1.5-second run returned no bad samples. Times below are
microseconds from interrupt timestamp to the reader. The stock test
below differs in duration, workload and reader arrangement.

| Sensor | Samples | Median interval | Median to reader | p95 | p99 | Max |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| BMI055 gyro | 1,502 | 999.2 | 94.7 | 143.2 | 159.1 | 222.1 |
| BMI055 accelerometer | 1,494 | 1,004.2 | 91.4 | 128.2 | 154.1 | 178.2 |
| LIS2MDL | 150 | 10,022.2 | 445.3 | 466.1 | 481.5 | 486.5 |

#### Native graphics on 4.4

The [Bionic worker](../platform/pacific/linux44/NATIVE.md) ran as UID
2000. The Pixel 1 Vulkan 1.1.87 driver returned zero mismatches across
819,200 pixels in the 640² two-layer pattern. The left and right FNV-1a
hashes were `f6e1ddc5` and `c7ceddc5`. Stock GLES passed the foveated
stereo readback after staging the complete vendor EGL stack. The first
attempt could not choose an EGL configuration.

The [Prism workers](../openxr/scene/ram/) rendered the scene and bounce
passes at 384² and resolved to 1024² per eye. Both eyes had 1,048,576
opaque pixels each. Repeating the first pose after changing the animation
restored every initial hash. The last column counts positions where the
left and right eye pixels differed at each of the first two poses.

| Path | Left / right at 0 s | Left / right at 1 s | Stereo differences |
| --- | --- | --- | --- |
| Native Vulkan multiview | 1247da5e / 1a672aba | 00ac7ee2 / d91a3ef5 | 324,968 / 416,206 |
| Native GLES multiview | c4bef53c / cb67d7be | cfbe9eeb / dae6d597 | 324,933 / 416,140 |
| Dawn GLES multiview | c4bef53c / cb67d7be | cfbe9eeb / dae6d597 | 324,933 / 416,140 |
| Dawn Vulkan, two draws per pass | c4bef53c / cb67d7be | cfbe9eeb / dae6d597 | 324,933 / 416,140 |

[Dawn GLES](../openxr/scene/dawn/ram/) imported six GL textures as
EGLImages. Both framebuffer checks reported two views. Dawn Vulkan also
passed 256 WGSL compute results. Native Vulkan produced different hashes.
The tests establish repeatability within each backend. Cross-backend
pixel error has yet to be quantified. These offscreen draws use synchronous
readback and fixed poses. No Android activity, OpenXR session, compositor,
warp, display timing, tracking or end-to-end latency was measured.

#### Hardware decoding and audio

The [Venus test](../platform/pacific/linux44/VENUS.md) exercised the real
Go firmware through V4L2 and ION. First, 256×128 HEVC and AVC frames
matched their reference hashes. At 1920×1080 each decoder then returned
3,133,440 bytes, stride 1920, with UV starting after 1088 luma rows.
Hashing only the 3,110,400 visible NV12 bytes matched FFmpeg for HEVC
(`d71bbd840a4aadb1`) and AVC (`d3246b6c5c0e3725`). Each timestamp was
1.234567 s. Queues flushed and closed cleanly. A nonblocking DQEVENT on
this kernel returns ENOENT for an empty queue. DQBUF uses EAGAIN.

The [audio DSP](../platform/pacific/linux44/ADSP.md) reached ONLINE,
connected to the SSCTL service and remained online for 20 samples over
two seconds with zero reported crashes. SLIMbus identified WCD9335 v2.0.
The loader released to OFFLINE. The [audio audit](../platform/pacific/linux44/AUDIO.md)
found a donor TFA codec dependency absent from the Go. WSA881x address
and IPC transport errors need follow-up. The sound card remained disabled.
The next tests are silent card registration, wired PCM and finally long
MediaCodec playback with real audio and measured A/V drift. A single
intra frame per codec cannot establish movie playback.

#### Android userspace prerequisites

[Three Binder devices](../platform/pacific/linux44/ANDROID-ABI.md)
reported protocol 8 and accepted mappings. Ashmem, memfd and a private
BPF array passed. The loop and device mapper controls existed. The
memory pressure stall file was absent. The display-disabled RAM boots
also logged a stuck MDSS clock warning. These early tests preceded the
[LineageOS framework trials](#prebuilt-lineageos-21-on-the-go).

Fifteen additional temporary boots covered successes and diagnostic
failures. Both boot partitions matched the baseline SHA-256 before and
after each attempt. Android 7.1.1 returned on slot B. The four Prism
executables rebuilt byte for byte from the integration tree. Repacking
the Binder, DSP, 1080p video, Vulkan Prism and Dawn GLES images gave
identical kernels and file contents with different cpio timestamps.

#### Bluetooth

The Rome UART accepted patch 0164 and volatile settings. At 3 Mbaud
the final 86-byte patch transfer yielded a single extra 0x80 byte.
The parser tolerates that byte only on this specific handoff and still
requires the expected acknowledgement. Linux H4 powered Classic and
SSP. An early test faulted during double unregistration. The fixed
driver powered down and detached cleanly in subsequent tests.

The [live DualSense test](../platform/pacific/linux44/HID-RAM.md)
found the selected pad, completed temporary Simple Pairing and opened
encrypted control and interrupt channels. The socket reset after 855 ms.
The 833 ms of full input contained 661 valid reports, no corrupt reports,
660 advancing sensor timestamps, 622 samples with motion and a maximum
delivery gap of 3 ms. The wearer felt a brief rumble and did not see
cyan. There was no recorded button, stick, trigger or touch activity
before the reset. The following 30-second scan missed the controller.

This reproduces a short connection without Android's Bluetooth service.
The initial socket error cannot identify the side that ended the link.
The updated test includes an event-only HCI observer, a limited host
Device ID responder and a three-second delay before light and motor
commands.

The [same-image comparison](../platform/pacific/linux44/HID-RAM.md#power-comparison-on-one-go-evt)
then captured a remote termination (0x13) on battery after 1.578 s,
before the effects began. The pad was discharging in the 0–9% band.
It delivered 1,212 valid reports including Cross, left stick and gyro.
With external power connected, the pad reported charging in the same
band and completed all 12 seconds. The Go received 9,384 valid reports,
zero invalid reports and a maximum 30 ms gap. Cross, D-pad, both sticks,
both triggers, touch motion and gyro registered. The wearer confirmed
cyan light and rumble. There was no disconnect before the scheduled
Bluetooth shutdown. The charged, unplugged case remains open.

Both display-disabled boots logged a startup warning that the MDSS
display clock stayed on. The warning preceded radio initialization.

### Earlier offline build

The first link ended at 0x82082000 including BSS. Moving WLAN to a
matching, signed 4.4 module brought that down to 0x81d88000 assuming the
observed 0x80080000 start. The actual placement of the bootloader's
device tree remains unmeasured. The original gzip plus two DTBs measured
10,897,510 bytes on the test build. The RAM diagnostic measured
10,907,648 bytes. Its ARM64 PID 1 passed five emulated paths with
mocked syscalls. That isolated diagnostic disables storage, charging, USB, panel
and sensor devices. It cannot demonstrate those drivers working.

A separate source replay matched all 47 edited or imported files,
the Kbuild configuration and both DTBs before the display fix. Compared with the 3.18 boards,
the selected hardware checks covered 91 nodes and 987 properties for
CNC and 97 nodes and 1,034 properties for EVT. The live EVT FDT also
passed. The corrected EVT check compares 1,033 properties and verifies
the deliberate MPP5 omission. Both use UFS. The 2 MiB Oculus ION pool has no obvious private
CMA area on this Go. See the source notes before changing its size.

### Stock tracking baseline

With the headset awake and the stock tracking service active, three
concurrent read-only sensor probes observed ten seconds each. Values
are microseconds from the primary interrupt timestamp to the userspace
reader, including scheduler delay. There were no power-management
fences in these windows. An Android 7.1 linker warning about DT_FLAGS_1
did not prevent the three ARM64 probes from completing.

| Sensor | Samples | Median interval | Median to reader | p95 | p99 | Max |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| BMI055 gyro | 10,005 | 998.8 | 556.1 | 1,173.2 | 1,447.8 | 3,773.8 |
| BMI055 accelerometer | 9,968 | 1,002.7 | 552.3 | 1,167.0 | 1,446.6 | 5,244.6 |
| LIS2MDL | 1,003 | 9,977.0 | 970.1 | 1,568.2 | 1,965.3 | 2,809.9 |

The same compiler and 4.4 headers produced identical instructions for
the original and ported 44-byte primary IRQ handlers. Actual cache
misses and optical latency on 4.4 remain unmeasured. Restore
and verify battery history, firmware and USB configfs setup before
trying a full system. The board port alone cannot run Android 10 or 14.
