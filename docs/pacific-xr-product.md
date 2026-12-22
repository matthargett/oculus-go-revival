# Pacific compatibility target and hardware evidence

For the later session-state fix, 16-layer tests, Monado evaluation and
[official browser results](pacific-xr-bringup.md), see the follow-up.
The [service trials](pacific-monado-service.md) cover the separate
Monado process, public sensors and browser GPU traces.
The results below describe the earlier compatibility baseline.

Target inexpensive, seated XR without a PC or Google Play services. Start
with unmodified arm64 Android applications using the Khronos loader,
Vulkan and WebXR on WebGPU. Keep GLES as an independent compatibility
path. Preserve stock Android as the recovery path during development.
Test Quest 1 later with the same application interface and a different
hardware profile.

**Current status** — an Android 14 compatibility experiment on Linux
4.4.302. The guest runs an offline, permissive LineageOS 21 sailfish
subset with a custom supervisor, temporary data and a verified read-only
host volume. The Google Android XR shell, certification, and a
self-contained installable OS remain outside this result. Android XR
targets [OpenXR 1.1 and additional extensions](https://developer.android.com/develop/xr/openxr/extensions).
The [full-space manifest contract](https://developer.android.com/develop/xr/openxr/get-started)
needs a window and focus policy in addition to discovery.

Ten temporary boots (218–227) returned to Android 7.1.1. Before and
after each run the hashes of both boot partitions matched the reference.
No slot changes were required. The [documented kernel series](../platform/pacific/linux44/prepare.py)
now includes the present-fence fix used by the guest.

## What counts as a working application

- Install and cold-launch the unchanged signed APK from Home. Discover
  the runtime without a custom client hook, a bundled runtime or Play.
  Verify action sync, selection, recenter, pause, focus, return to Home,
  restart and process death. Check each eye at startup and after reuse.
- Go defaults to seated rotation. Report orientation tracked only while
  fresh. A valid synthetic origin and IPD do not imply tracked translation.
  Expose VIEW and LOCAL. Do not promise STAGE, room bounds, anchors,
  hands, cameras or world tracking. Report invalid or held orientation
  with its tracked bit cleared when the sensor fails. A real recovery
  dialog should relinquish focus, with an explicit continue or recenter
  action. Never force a loss dialog on a healthy seated session.
- Use a permission-controlled input service. Route standard OpenXR
  actions, interaction profiles, haptics and orientable aim poses. Keep
  the D-pad and Cross usable without a pointer. Isolate 2D touchpad
  input from immersive aim. Test actual wireless input age separately
  from injected events and head motion. No controllers were present in
  this series.
- Run a stock engine export with many draw calls, array swapchains and
  depth. Test both Vulkan bindings. Require a browser to create an XR
  compatible GPU device, obtain a user-authorized immersive session,
  present a changing stereo projection and exit cleanly. A WGSL compute
  pass by itself only tests the adapter and command path.

## Native clients on actual hardware

Two unmodified Khronos hello_xr APKs exercised Android's standard loader.
The runtime now supplies its own child SurfaceView for a NativeActivity.
It accepts the original Vulkan binding as well as Vulkan2, and finds
the EGL config of an existing GLES context when the client omits it.
Prism's getter is optional. The application still hosts the runtime and
owns the graphics queue.

In run 220 the broker, a 72 Hz vote and an opt-in socket peer check for
the two test packages were present. The Go was stationary. The following
figures omit the first second. The timing join requires the same child
layer, overlapping histories, an exact acquire timestamp and a matching
pose packet. The latency column starts at the gyro timestamp and ends at
the reported layer presentation, before optical measurement.

| Stock sample | Window | Distinct pairs/s | Presents/s | Missed periods | Gyro median / p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 17.713 s | 35.962 | 71.189 | 13 | 31.608 / 45.521 ms |
| GLES | 17.533 s | 35.990 | 71.923 | 0 | 31.629 / 32.129 ms |

Both windows had 1,261 tracked presentations and one held pose. The
sensor sequence continued. The stale guard must remain in place.
A separate guarded Vulkan launch was excluded from this comparison
because one ready timestamp matched the desired timestamp instead of
the producer's fence. Six raw SurfaceFlinger captures passed the signed
disparity test. The stationary front cube measured 22.042 source pixels
between centers against 21.675 expected after undoing the private lens
mesh. This checks stereo geometry. It cannot detect every replay freeze
or validate motion, optical alignment or sustained thermals.

In run 222 neither broker nor a runtime APK was installed. Both samples
and the CTS found the [read-only ODM manifest](../platform/pacific/android14/openxr/README.md).
The loader reported both failed provider queries and the exact manifest
path. The 5.70 s Vulkan window gave 69.47 presentations/s and 14 gaps.
GLES gave 71.92/s and zero gaps over 5.73 s. The default motion allowlist
held every pose in this run. The discovery test and tracked timing
baseline are separate experiments.

Run 227 combined the ODM manifest with the restricted live motion
service, without a broker or global XR device feature. After the
first second GLES showed 398 tracked presentations in 5.520 s,
71.924/s with zero missed periods. A Vulkan repeat gave 401 tracked
presentations in 5.603 s, 71.388/s with three misses. Gyro-to-present
median was 31.651 ms for both. The p95 was 32.181 ms for GLES and
45.738 ms for Vulkan. These brief windows test interoperability.
The first Vulkan launch failed the strict timing join. In one of 485
records the reported ready time equaled desired time and differed from
the producer fence by 75,521 ns. Keep that trace out of latency results.
The first 14 Vulkan2 CTS cases from the core and space groups also
passed on this boot.

Reproduce with the same local calibration and the unaltered private
guest log segments. Keep the mesh and application logs private.

```sh
cd openxr/prism14
python3 -B hello_surface.py "$MESH" "$TRACE"/*.raw
python3 -B hello_timing.py "$TRACE/vulkan.log" "$TRACE/vulkan.timeline"
python3 -B hello_timing.py "$TRACE/gles.log" "$TRACE/gles.timeline"
```

## What the stock OpenXR suite covers

The [Android 14 runner](../openxr/cts/guest/README.md) uses the original
signed Khronos CTS 1.1.65.0 APK. Exact selectors, plugin, runtime and
complete XML are required. Do not combine the overlapping plugin runs
or extrapolate this subset to a conformance claim.

| Group | Initial run 222 | Intermediate 224 | Run 226 |
| --- | ---: | ---: | ---: |
| Vulkan2 core | 8/8 | 8/8 | 8/8 |
| Vulkan2 additional properties | 4/5 | 4/5 | 4/5 |
| Vulkan2 sessions | 0/5 | 5/5 | 5/5 |
| Vulkan2 spaces | 0/6 | incomplete | 6/6 |
| Legacy Vulkan sessions | 0/5 | 4/5 | 5/5 |
| GLES sessions | 5/5 | 5/5 | 5/5 |
| GLES spaces | untested | 3/6 | 6/6 |

Allow already resolved loader layers to reach instance creation. The
[upstream Vulkan plugin](https://github.com/KhronosGroup/OpenXR-CTS/blob/openxr-cts-1.1.65.0/src/conformance/framework/graphics_plugin_vulkan.cpp#L1192-L1207)
requests a 1.0 client. The runtime can accept that client with 1.0
presentation shaders while requiring the physical 1.1 GPU. Legacy
clients can replace their VkInstance after session teardown. The
[upstream color helper](https://github.com/KhronosGroup/OpenXR-CTS/blob/openxr-cts-1.1.65.0/src/conformance/framework/conformance_utils.cpp#L1170-L1175)
also requests mutable images. Set the Vulkan allocation flag and check
the GLES texture view path. Test actual reinterpretation separately.
Run 224 encountered SIGBUS during cleanup following rejection. Avoiding
the rejection has not proved every cleanup path safe.

Run 226's first Vulkan2 space capture stopped too soon. Waiting for XML
completion instead of polling process visibility returned six tests
and 450 assertions in 3.988 s. With that rerun Vulkan2 passed **23/24**
across 7,521 assertions. The failure is real. We expose one layer and
the system properties case requires at least 16. Implement ordered
composition before raising the limit. Both space groups warned about
entering SYNCHRONIZED before submitting a frame. Each had 13 denied
motion connections. They exercise untracked fallback. Check session
state against actual compositor visibility and rerun with an admitted
sensor client before using these tests to evaluate tracking.

## Separating the compositor

The [IPC probe](../platform/pacific/ipc/README.md) first used two
processes under one UID, then separate signed packages with distinct
UIDs. A producer and verifier used separate Vulkan instances, devices
and queues. Each run sent two reusable 1280 × 1440 RGBA8 hardware
buffers, exchanged six sync FDs, and checked three different stereo
patterns in compute. All 11,059,200 texels per run matched, including
after ownership returned. There was no CPU transport of eye pixels.
This does not rule out internal driver work or establish a latency gain.

Use the [Khronos loader contract](https://registry.khronos.org/OpenXR/specs/1.1/loader.html)
and evaluate a maintained service runtime such as
[Monado](https://monado.freedesktop.org/getting-started.html). First
make its Android client import the verified buffers and fences. Give
the service sole ownership of scanout, predicted orientation and
warp scheduling. Bind sessions to the foreground activity and Binder
identity. Validate descriptors, usage, sizes and sequence numbers.
Retire each pair atomically only after both eyes finish. On timeout,
reuse the previous pair. Test a killed producer, lost focus, aborted
frame, duplicated handle and slow GPU before granting third-party access.
The signature-only fixture cannot admit arbitrary apps. Review licenses
and distribution of the client, service, calibration and vendor binaries
independently before packaging. Keep the generated HyperXR adapter a
test reference and stop adding per-application patches to it.

## Presentation and driver gates

The [app inventory](../platform/pacific/graphics/results/go-android14.json)
reports Android loader 1.3.0, physical Adreno 530 Vulkan 1.1.87, three
queues in one graphics/compute/present family, 218 format queries and
a successful Android hardware-buffer property lookup. Keep the clear
and replay regressions in [the multiview investigation](pacific-replay.md)
as release blockers. Test independent per-layer clears and alternating
left and right colors across command reuse outside Prism. Advertise no
additional Vulkan functionality until the relevant dEQP groups pass.

The [Android 14 CDD, section 7.9](https://source.android.com/docs/compatibility/14/android-14-cdd)
motivated separate EGL and Vulkan tests. We also checked the panel clock.

- [EGL](../platform/pacific/graphics/README.md) reported 68 mutable configs
  and allowed back → single → back, including auto-refresh on and off.
  The context already reported single before the first swap. The median
  glFlush CPU duration of 0.373 ms cannot establish scanout.
- [Vulkan](../platform/pacific/graphics/shared/README.md) returned one
  shared image per mode. Both matched 72/72 GPU readbacks. Demand gave
  72 distinct presentation timestamps. Continuous gave 276 records over
  3.824 s for one desired/ready pair. Compare scanline-coded updates to
  actual optical or display-controller observations before testing a
  front-buffer warp on a wearer. Keep the queued path until tearing,
  late writes and binocular synchronization are measured.
- The [panel probe](../platform/pacific/graphics/rates/README.md) showed
  that 60 Hz can describe idle. A 60 Hz Android vote yielded a 36 Hz
  render rate on a single advertised 72 Hz mode. Letting the composer
  write dynamic_fps removed access errors. The 95 consecutive intervals
  near 16.68 ms followed active updates. During the measured Vulkan
  60-vote window the six overlapping callbacks were near 13.90 ms.
  There were none during the 72-vote window. Neither vote proves active
  60 Hz video. Verify 24 and 30 fps clips against independent panel data.

For prediction, record both controller and head timestamps on a shared
clock. Estimate display time from recent measured periods, add a bounded
gyro extrapolation to each eye's scan midpoint, then compare angular
error against later IMU samples on captured motion. Suppress prediction
on gaps or recenter. Require improved p95 angular error with no increase
in stale pairs, missed periods or visible artifacts. A stationary headset
cannot answer that question.

## Android 14 browser results

The [browser test](../browser/pacific/README.md) uses an unmodified
arm64 ChromePublic 162.0.8232.0 snapshot, isolated renderers and a
secure loopback page. No browser or driver binary is in this tree.
Package installation miscounted unextracted libraries, so we staged
Chrome as a regular read-only system application. With the companion
service available, the XR device feature caused the AndroidX shell
to request unsupported anchor functionality. Keep that feature off
while testing the [runtime manifest](../platform/pacific/android14/openxr/README.md)
separately. Assigning cgroup2 process-group control to Android's system
UID before Zygote allowed isolated renderers to start without losing
system_server. This does not establish production isolation.

In run 226 both baseline WebGPU adapters passed WGSL compute and
readback. The browser did not expose XRGPUBinding by default. The
[OpenXR diagnostic](../browser/pacific/ADRENO530.md) negotiated the
ODM runtime, created a temporary OpenXR instance and reported a Vulkan
Adreno 530 adapter for default, compatibility and XR-compatible
requests. All three reads passed. The separate Skia Graphite adapter
rejection did not prevent WebGPU from running. No GPU blocklist was
disabled. Minimum sampled MemAvailable was 1,496,972 KiB during these
browser launches. This includes the probe and temporary lab costs.

In run 227 we isolated binding exposure from provider selection. Enabling
WebXRWebGPUBinding alone exposed the interface and passed the page's
XR-compatible adapter test with no confirmed OpenXR instance. Forcing
OpenXR as well showed a successful instance even with WebGPU developer
features off. The baseline passed four alternating canvas frames. Each
of the other three flag combinations passed six frames. Both GPU and
2D canvas samples matched. A final forced-provider run copied two
1280 × 1440 RGBA8 array slices into a 2560 × 1440 canvas and exchanged
the colors on frame two. All four center samples matched via both
readback methods. MemAvailable reached 1,279,768 KiB at 278.57 seconds
in that run, after repeated launches, with several guest APKs in RAM.
This is a system snapshot. Measure isolated browser PSS and resident
Home memory with the final storage model before assigning that cost.

The automated tests stopped before requesting user activation or
immersive permission. The [next attended test](../browser/pacific/README.md) must
obtain a real immersive-vr session with the webgpu feature, construct
XRGPUBinding and submit 30 changing stereo frames. Verify the native
mailbox and handoff fences, per-eye output, focus transitions and
clean return. An unmodified engine export and a real WebXR application
remain acceptance tests. Keep the older API 25 browser work separate.

## Product requirements before an installable build

Treat the following as proposed acceptance gates. None grants permission
to flash. Preserve both factory boot partitions, keep private data local
and test recovery from loss of the host first.

| Area | Evidence and exit test |
| --- | --- |
| Footprint | [The extracted system plus vendor](../platform/pacific/linux44/FRAMEWORK.md) occupies 2,098 MiB against a reported 1,843 MiB slot budget. The subset with Chromium measured 638,570,496 compressed bytes plus 11,763,712 display and 11,878,400 software-media bytes. These are lab inputs, missing init, policy, product services and update metadata. Measure signed build images including verity overhead against each actual partition. |
| Boot and memory | Run 224 first reached the readiness probe around 121 s into a cable-backed boot. MemAvailable was 1,867,524 KiB before application launch. Require at least 1.6 GiB at the Home screen with network, sound, motion and input running, then measure cold and warm starts, frame tails and process kills under simultaneous browser and media pressure. |
| Device configuration | Create a Pacific product, BoardConfig, verified partition map, fstab, init service definitions, VINTF manifest, restricted file labels, SELinux domains and OTA recovery plan. Replace the supervisor, synthetic services and permissive policy. Build separate Quest 1 board and sensor profiles. Do not copy Go calibration or blobs to another device. |
| Power and comfort | The interactive governor was active. CPU idle state disable files were zero, yet sleep_disabled was Y and deep state usage did not increase in the sampled boot snapshot. The maximum TSENS reading in run 224 was 755 in kernel units. Run a 30-minute fixed workload with an independent cutoff, log frequencies, skin temperature, battery drain and frame tails, then test wear detection, suspend, wake and recenter. |
| Sound and network | Software AudioFlinger and a submix are available. Verify physical speaker output, microphone privacy and loopback latency on hardware. The page runs on localhost. Require Wi-Fi association, TLS, streaming and reconnect with a controller active before claiming standalone browser use. |
| Input and Home | Retain a small replaceable launcher while testing the full-space activity contract. Check HOME, PS, D-pad, pointer, accessibility, keyboard and mouse handoff, runtime crash recovery and overlays. Replace the lab package list with a permission and focus policy. |

### Priority for further work

1. Bring up an independent compositor behind the standard loader.
   Use the same stock clients as regression tests. Test 16 real ordered
   layers, quads, formats, image arrays, depth, supported sample counts
   and action sets. Only advertise capabilities that have working paths.
2. Run an engine sample and a real immersive WebGPU page. Test each with
   distinct eye content, input, interruption and teardown. Keep the older
   Android 7 browser experiments separate from the Android 14 baseline.
3. Gate faster display paths on equal quality and actual frame delivery.
   Compare against the existing queued compositor at fixed resolution,
   including the conditions under which a frame is repeated.
4. Port to a bootable product only after the standalone services and
   thermal checks pass. Keep the OpenXR client ABI and tests portable.
   The Quest 1 tracking stack and display deadlines require independent
   hardware bring-up.
