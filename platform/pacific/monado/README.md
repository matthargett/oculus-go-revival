# Monado on Pacific

**Recommendation** — prototype Monado's out-of-process Android runtime
with a Pacific device driver. Keep the Android graphics compositor path.
The Go has no phone-style sensors visible in this guest. Keep the actual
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
