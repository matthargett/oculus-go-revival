# Monado on Pacific

**Recommendation** — prototype Monado's out-of-process Android runtime
with a Pacific device driver. Keep the Android graphics compositor path.
Boot 228 had no phone-style sensors visible in the guest. Keep the actual
BMI055 service and private RGB lens calibration. A Cardboard QR profile
cannot supply either of those.

This evaluation pins [Monado 1f117617][pin]. It exercises four upstream
shaders and a representative layer submission pattern on the Go. It does
not load a Monado runtime, create an OpenXR session or establish OpenXR
compliance. See [the Android 14 product goals](../../../docs/pacific-xr-product.md)
for the separate stock-APK tests.

## What ran

On a Go, Android 14, temporary Linux 4.4.302 boot 228, an arm64 APK
used the unmodified [projection and quad shader sources][shaders] on
Adreno 530 Vulkan 1.1.87. The test draws an opaque projection and
15 or 31 overlapping, half-transparent quads in two eye viewports.
Each layer gets its own descriptor set and UBO. A small atlas supplies
a distinct RGBA texel per eye and layer. The second frame reverses quad
order and changes both eyes' colors. Fenced GPU readback checks every
channel against a CPU source-over reference, allowing ±2 values on an
8-bit scale. Zero pixels exceeded tolerance.

| Layers per eye | Quad order | Pixels checked | Maximum channel error |
| ---: | --- | ---: | ---: |
| 16 | ascending | 8,192 | 0 |
| 16 | descending | 8,192 | 0 |
| 32 | ascending | 8,192 | 0 |
| 32 | descending | 8,192 | 0 |

This 128×64 offscreen test checks shader execution and blending order.
It uses one atlas, two viewports, scissor rectangles and a single
render pass. It cannot establish 32 independent OpenXR swapchains,
real projection matrices, layer-space transforms, depth testing, layer
submission through IPC, timewarp, native-resolution cost or scanout.
It avoids the Go's command replay issue by recording each frame afresh.

## Reproduce

Use the same [graphics probe toolchain](../graphics/README.md) with
`SHADER_TOOLS` containing glslc and spirv-val. Set `MONADO` to a local
copy of the pinned source. The shader tool checks all four file digests.
The build generates its own local test key.

```sh
git clone https://gitlab.freedesktop.org/monado/monado.git "$MONADO"
git -C "$MONADO" checkout --detach 1f117617d2589fe9d6e163f94cca8df5a3df3edd
cd platform/pacific/monado
python3 -B test_report.py
bash build.sh
```

Stage monado.apk in the disposable guest under
`/data/local/tmp/apks/` and run [run.sh](run.sh) through the activity
runner. Pass the complete Android log segment for that one launch to
`python3 -B report.py "$TRACE/monado.log"`. A successful activity launch
alone cannot establish the result. No permissions are requested.
Keep keys, APKs and device logs private.

## Android integration findings

- **Discovery and process ownership.** [The outOfProcess flavor][gradle]
  builds openxr_monado and monado-service. The [Android IPC service][ipc]
  uses Binder for connection and surface setup, a socket pair for client
  traffic, and shared memory for tracking state. The [buffer path][transfer]
  passes Android hardware buffers through the socket. Test the client
  library in the [ODM manifest profile](../android14/openxr/README.md),
  with its Java helpers and server package visible from the client
  namespace. Test a client-owned surface first. The [window backend][window]
  can use it without a global overlay. Enforce foreground, caller and
  lifetime checks before giving a new client input or display ownership.
  The [cross-UID experiment](../ipc/README.md) proves the underlying
  buffer and fence primitives independently.
- **Tracking.** The NDK sensor manager exists. Both default accelerometer
  and gyro queries returned null. The [Android driver][sensors] checks
  for missing sensors before enabling them, yet its pose callback returns
  orientation tracked unconditionally and ignores the requested timestamp.
  It supplies one head input and no controllers. Expose only fresh
  orientation tracking and a seated origin. Feed motion inputs separately
  into OpenXR actions, including interaction profiles and select events.
  Test stale, recenter, focus loss and disconnection before user trials.
- **Display.** The Cardboard path uses display DPI and a calibration
  protobuf or Cardboard V1 defaults. Preserve the [Go lens mesh](../../../openxr/prism14/LENS.md).
  The [Android window target][window] forces synthetic timing. Measure
  active panel cadence and actual latches before trusting prediction.
  The [default viewport scale][settings] is 140%. Start with
  XRT_COMPOSITOR_SCALE_PERCENTAGE=100 for native 1280×1440 eyes.
  At 140% the [computed extents][extent] are nominally 1792×2016,
  1.96 times as many pixels per eye.
- **Layers.** The [Android limit][limit] is 32. [Graphics draws][caps]
  bind layers individually. The [Android default][settings] selects
  graphics. The Go reports 16 samplers and 128 sampled images per stage.
  A single [compute dispatch][dispatch] can budget 16 one-image layers or
  eight two-image depth projections. The API minimum of 16 in [the count
  helper][caps] does not guarantee that 16 depth layers fit. The
  [resource initializer][layout] also builds a compute layout capped by
  sampled images alone, even on a graphics configuration. With this GPU
  that would be 128 combined samplers, over both the per-stage limit of
  16 and the pipeline sampler limit of 96. Validate or cap that layout
  before starting the full service. This finding is from the source and
  [device limits](../graphics/results/go-android14.json). No service
  crash was observed.
- **Session state.** [Monado's end-frame path][end] enters SYNCHRONIZED
  for a first completed zero-layer discard or after validating a nonempty
  layer list. This permits a first frame with shouldRender false.
  [Requesting exit before that first frame][exit] has separate handling.
  Test both paths and the invalid-frame case. A begin-session call by
  itself supplies no evidence of synchronization.
- **Portability.** Share the client interface, service protocol and CTS
  across future Quest 1 work. Keep display, motion, optical calibration
  and controller drivers board-specific. Review the [upstream license][license]
  and third-party dependency notices when building an APK. This diagnostic
  contains no proprietary drivers or runtime libraries in source control.

[pin]: https://gitlab.freedesktop.org/monado/monado/-/commit/1f117617d2589fe9d6e163f94cca8df5a3df3edd
[shaders]: https://gitlab.freedesktop.org/monado/monado/-/tree/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/auxiliary/render/shaders
[gradle]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/targets/openxr_android/build.gradle#L246-262
[ipc]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/doc/ipc-design.md#L81-149
[transfer]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/ipc/shared/ipc_message_channel_unix.c#L380-430
[window]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/compositor/main/comp_window_android.c#L127-203
[sensors]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/drivers/android/android_sensors.c
[settings]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/compositor/main/comp_settings.c#L14-39
[extent]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/compositor/main/comp_compositor.c#L1159-1171
[limit]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/include/xrt/xrt_limits.h#L94-100
[caps]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/auxiliary/render/render_util.c#L91-137
[dispatch]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/compositor/util/comp_render_cs.c#L627-652
[layout]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/auxiliary/render/render_resources.c#L332-371
[end]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/state_trackers/oxr/oxr_session_frame_end.c#L1869-1949
[exit]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/state_trackers/oxr/oxr_session.c#L624-642
[license]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/LICENSE

## Optional Pacific HMD component

[The service-side adapter fixture](profile/pacific.hpp) derives from the
pinned upstream xrt_device type and implements three callbacks. Tests use
the real Monado xrt_device_get_tracked_pose, xrt_device_get_view_poses
and xrt_device_compute_distortion entry points. The C++ object owns its
inputs and panel storage. It has no prober, compositor, destroy callback
or lifetime integration. Never hand this test object to a live service
or free it with u_device_free. Move its callbacks into a service-owned
driver with the matching lifecycle and process admission before use.

The [pose protocol](../../../openxr/prism14/pose.h) carries the existing
fusion output. Before initialization, report no valid pose. While fresh,
return tracked orientation and a valid, fixed origin. On loss, hold the
last orientation and clear tracking. Never report tracked position.
Read the calibrated sample outside the compositor callback. There is no
motion prediction, historic lookup, recenter UX or synthetic controller.
A request preceding the current sample or over two display periods ahead
gets the held orientation without tracking. The test uses a nominal
72 Hz clock and 63.5 mm IPD. Do not derive user IPD from lens spacing.

For each eye the device exposes a 90° field in both axes and a native
1280×1440 image. The Go's RGB tangents use downward-positive Y. The
[upstream mesh builder][mesh] samples the driver on a uniform grid.
Retain out-of-range coordinates and use the same diagonal as the two
calibration triangles per cell. The [mesh shader][meshshader] applies
the vertex rotation and the UV-to-ray transform. Rotate the final output
once. Confirm the actual window orientation before selecting the portrait
variant.

### Host tests

Set REPO to this checkout and MONADO to the pinned source. Run from
platform/pacific/monado. Use a C++17 compiler.

```sh
unset PACIFIC_MESH
bash profile/host.sh
export PACIFIC_MESH=/private/path/to/validated-pacific-v6-mesh
bash profile/host.sh
```

Both the synthetic and private tests checked 16,900 UV queries (101,400
RGB tangent components) through the Monado interface. Maximum absolute
errors were 1.20×10⁻⁷ and 2.39×10⁻⁷ respectively, rounded up. The grid
covers both eyes in both orientations and the 65×65 vertex positions
used by the default mesh builder. The test also checks invalid arguments,
clock boundaries, lost status, malformed packets, held orientation and
recovery. These are mathematical checks. They cannot prove optical fit.

### Disposable Android test

Use the same private, offline activity guest and toolchain as the first
test. With PACIFIC_MESH set to the actual local calibration, build using
`PACIFIC_MONADO_PROFILE=1 bash build.sh`. This creates profile.apk, which
contains calibration data. Keep it local. This variant uses the same
application ID and signing key as monado.apk. Verify the locally built APK
and its signer before installation in a guest with trusted packages only.

Use the [separate motion reader](../../../openxr/prism14/MOTION.md)
with the optional IMU_MONADO_PROBE=1 package policy. Stage profile.apk
under /data/local/tmp/apks and invoke `run.sh profile` through the guest
runner. Keep the default admission list unchanged for other boots. The
reader checks ownership of an exact app directory. This is suitable for
a disposable lab only. A product should authorize the runtime service
directly and keep sensor transport out of app processes.

The optional APK repeats the original graphics check, then exercises
the callbacks. Inspect GoMonado and GoProfile records separately. The
live check requires a system-UID peer, 576 complete packets and multiple
advancing gyro timestamps. It then withholds samples locally for 35 ms.
Expected held flags are 3 (orientation and position valid, neither
tracked). The motion service itself continues running.

[mesh]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/auxiliary/util/u_distortion_mesh.c#L35-124
[meshshader]: https://gitlab.freedesktop.org/monado/monado/-/blob/1f117617d2589fe9d6e163f94cca8df5a3df3edd/src/xrt/auxiliary/render/shaders/mesh.vert

### Distinguish stale tracking from a repeated timestamp

The original run's 95 tracked responses had 95 distinct, increasing
gyro timestamps. The remaining response failed the tracking gate.
That version only recorded ages of successful responses. During the
96 requests in boot 229, the two surrounding producer records show
continuous TRACK, zero resets and no IRQ gaps over 1.5 ms. Maximum
receipt lag in that interval was 16.298 ms for acceleration and
15.953 ms for gyro. A preceding 29.6 ms spike predates the connection.
A 25 ms freshness rejection during client scheduling is plausible.
The log cannot identify the rejected packet or its precise delay.

For repeated trials, enable `IMU_ARRIVALS=1` to log per-second sensor
gap counts and delays from IRQ to reader. Each diagnostic APK now
reports age for both sensors, round-trip latency, local processing
time, and reasons for tracking loss separately from repeat timestamps.
The `advancing` metric refers to the source timestamp. An unchanged
orientation when stationary is valid. A deliberate 35 ms withholding
test runs outside the sample counts.

For the optional [Android sensor adapter](../linux44/ram-sensors/),
enable `IMU_SENSOR_HAL=1` and `IMU_MONADO_PROBE=1` in the reader build.
Then build with `PACIFIC_MONADO_PROFILE=1 PACIFIC_MONADO_SENSORS=1`.
The foreground app runs a two-second public NDK queue concurrently
with the private profile loop. It requests 5 ms intervals and reports
measured frequency, mean axes and magnitude, maximum gap and age,
changed values, invalid timestamps and invalid samples independently
for each sensor.

Boot 242 reproduced a single missed response at index 25. Gyro and
accelerometer ages were 43.219 and 43.258 ms. Request to receipt took
40.135 ms and the local check took 8 µs. The producer stayed in TRACK
with zero resets and a maximum IRQ-to-read delay of 16.091 ms in the
same one-second interval. This isolates late delivery of a queued pose
as the immediate failure. A raw sensor dropout would have left a gap
in IRQ timestamps. All 575 tracked responses advanced.

The follow-up probe records socket enqueue timestamps when available
and thread CPU and runnable wait deltas. The first attempt always
counts. After a freshness rejection in TRACK, the client can ask for
one new packet with a 5 ms poll timeout. It never relabels the rejected
packet as tracked. A timeout stops this test so that late packets cannot
be attributed to the next request. A separate control waits 35 ms
between socket readability and receive, checks that the old pose
fails, then requests a fresh one. The profile's live count excludes
both deliberate delays. This requery is an app probe, separate from
the runtime's nonblocking callbacks.

On boot 244 all 576 initial replies were tracked and advancing with
zero natural retries. Peak gyro age was 13.242 ms, acceleration age
12.989 ms and request-to-receipt time 11.452 ms. In the separate
delayed-consumer control, 35.191 of 35.291 ms elapsed after the
kernel enqueued the packet. The old packet was rejected. Requery
took 147 µs and the replacement gyro sample was 461 µs old.
This validates recovery under controlled delay. The original missed
request has no socket or scheduling timestamp of its own.

PackageManager reported both sensor features. The concurrent NDK
queue received 402 accelerometer and 401 gyroscope samples at 199.98
and 200.01 Hz respectively, with zero invalid readings. Maximum ages
were 13.189 and 15.748 ms. Acceleration averaged 9.8107 m/s² in
magnitude and gyro magnitude averaged 0.0059 rad/s.
