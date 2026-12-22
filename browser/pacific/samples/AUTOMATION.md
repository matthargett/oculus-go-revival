# Repeating WebXR entry checks on a RAM boot

A permission dialog, a hidden browser tab and a rejected XR session can
look identical from the host. This test separates them by logging the
entry control, XR requests, callbacks and sample-specific results.

## Disposable guest only

Use the [offline setup](README.md) with the Pacific 4.4.302 Android 14
userdebug activity lab, ChromePublic 162, a fresh profile and a trusted
host. Keep the lab offline. Stage the APK, ZIP and optional MP4 as
described there. Use the guest's shell UID 2000 for [launch.sh](launch.sh).
Do not run it from the outer RAM shell or on a persistent installation.

```sh
/system/bin/sh /data/local/tmp/apptest/launch.sh --layers --everest --substitute
```

All options are independent. Omit `--layers` to retest without explicitly
requesting the Chromium WebXRLayers feature. Add `--media-binding` to
expose the experimental [XRMediaBinding][media] for a separate run.
Add `--frame-rate` to expose `XRSession.frameRate`. On this guest the
WebGPU benchmark used a 90 Hz fallback and targeted 85.5 fps without
this flag. It reported 72 Hz and targeted 68.4 fps with the flag.
Both results were below the minimum two-shape workload.
The pinned [XRGPUBinding][gpu] only declares projection layer creation.
The [WebGL binding][gl] also declares geometric layer creation. A missing
WebGPU method cannot be enabled through a feature flag. The two movie
options enable the original Everest asset and a **substitute** for
the equirect video page.
The script forces the OpenXR provider and enables the WebGPU binding and
developer features. These are diagnostics. Repeat with production flags
before claiming default browser support.

Chromium starts its [DevTools server][adb] during initialization.
The launcher requires **tmpfs at /data** and leaves
the guest's `adb_enabled` at 1 **until RAM exit**. Disabling ADB can
disconnect the host serving the guest filesystem. This setting disappears
with the disposable filesystem at shutdown. Never use this helper on a
persistent OS. It refuses pre-existing Chrome flags and stops both test
apps during cleanup. An abrupt kill can skip exit traps. Discard the
whole guest and profile after each boot.

See the [sample source controls](CORRECTIONS.md) for separate reruns
of the cylinder, multiview and video pages.

## Host driver

Use Node.js 22.4+ with built-in WebSocket and an already authorized
`adb` connection to serial `PACIFICRAM`. In the samples directory, start
the host driver when the guest launcher starts Chromium. Keep the logs
private. They may contain the server's temporary URL and script errors.

```sh
umask 077
node cdp.mjs probe.html vr-barebones.html webgpu/vr-barebones.html >entry.log
node cdp.mjs webgpu/quad-layer.html layers-samples/quad-layer.html >quad.log
VARIANT=stereo node cdp.mjs webgpu/quad-layer.html >stereo.log
adb -s PACIFICRAM shell touch /data/local/tmp/apptest/done-web
python3 -B matrix.py entry.log quad.log stereo.log >results.tsv
```

Run one driver at a time. It creates a temporary ADB forward, attaches to
one page under the random sample route and limits navigation to the
[50 sample paths](pages.txt) and the probe. A new document gets the
[observer](observe.js) before page scripts run. The driver tries
`Page.bringToFront`, then asks the guest launcher to restore the browser
task via the `return-web` marker if a previous failure hid it. CDP sends
a mouse click to an enabled entry control. If hit testing fails or the
click never arrives, CDP can run the control's own click handler with
user activation. Set `ACTIVATE=dom` to use this path first. No controller
inputs or XR sessions are synthesized.

The [projection compatibility control](PROJECTION.md) runs separately.
Default checks never install that adapter.

The [CDP grant][grant] is only for `vr` at `http://127.0.0.1:37919`.
The grant applies to **the whole origin**, including other paths. All
other permissions there are denied under that override. The pinned
browser accepts `Browser.grantPermissions` with [the VR permission][vr].
A `Browser.setPermission` descriptor named `vr` failed on this build.
The driver resets overrides in the **entire default browser context**
on exit and removes its own ADB forward. Never share that context with
another test or a real profile. Keep unrelated permission prompts on
`tests/permission-request.html` untouched.

The host stops collecting at 298 seconds of kernel uptime. The guest
cleans up at 309 seconds or on `done-web`. Send that marker only after
the last host command exits. Start another RAM boot for the next batch.
A fatal CDP error stops the batch. Requeue missing or interrupted pages.
The two benchmarks can each need a fresh boot with most of the time
budget available.

## Controls and results

Use a plain run before trying any variant. Variants apply to every page
in one invocation. The driver rejects incompatible combinations.

| VARIANT | Pages | Change |
| --- | --- | --- |
| `stereo` | WebGPU quad, cylinder, cube and equirect | Check the stereo control |
| `no-projection` | Same four WebGPU pages | Disable the grid projection |
| `no-spacewarp` | `layers-samples/input-selection-spacewarp.html` | Uncheck space warp |
| `tracking` | `inline-stereo.html` | Activate Request Tracking Permission after the automatic inline attempt |
| `bunny` | Both `media-layer-sample.html` pages | Replace the first movie option with the bundled top/bottom VP8 clip and dispatch its change event |

The GL [multiview page][mv] checks OCULUS_multiview before enabling
entry, even though its drawing code also checks OVR_multiview2.
An unavailable entry control is a sample gate. It is not evidence of
a session refusal. Similarly, a video demux failure can prevent entry.
Keep WebGL's `Injected Layers Polyfill` cases separate. A media binding
seen after injection does not prove native support.

Both benchmarks use `#benchmark_button`. Read the completed shape count
or the below-minimum result in `#benchmark_status`. Their warmup is five
seconds followed by ten seconds per shape count. They use 95% of the
session frame rate, falling back to 90 Hz when that rate is unavailable.
The observer adds overhead. A throughput result cannot verify pointing
or selection. Check the actual input source and select counts separately.

[The matrix](matrix.py) emits tab-separated page, log basename, observation,
page result, variant and JSON evidence. It preserves retries and marks
missing pages. The last line counts distinct pages with reports across
all variants and groups observations including retries and missing pages.
Older logs without a variant say `unrecorded`. The probe is excluded.
An `ERROR` line without a result is never a completed check.

A stereo pose reports two views in one callback. Multiple layers mean a
render state with at least two active layers in that session. The two
observations can come from different callbacks. Review layer constructors,
frame errors, redraw messages, the destroy totals including failures and
the guest's native submissions. Verify each eye independently. A callback
alone provides no evidence of panel scanout or frame pacing.

Run these host checks offline. The CDP tests use a private command path
and a simulated DevTools endpoint.

```sh
bash -n launch.sh
node --test controls.test.mjs cdp.test.mjs observe.test.cjs
python3 -B -m unittest test_matrix test_launch
```

[adb]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/chrome/android/java/src/org/chromium/chrome/browser/init/ProcessInitializationHandler.java#L726-L733
[vr]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/content/browser/devtools/protocol/browser_handler.cc#L292-L295
[grant]: https://chromedevtools.github.io/devtools-protocol/tot/Browser/#method-grantPermissions
[mv]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/proj-multiview.html#L93-L148

[media]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_media_binding.idl
[gpu]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.idl
[gl]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_webgl_binding.idl

## Optional WebGL quad teardown control

Run these separately in the disposable guest after following the setup above.
The first command is the native baseline. Only the second command injects
the [quad teardown control](destroy-control.js).

```sh
node cdp.mjs layers-samples/destroy-layer.html >native.log
PACIFIC_DESTROY_CONTROL=1 node cdp.mjs layers-samples/destroy-layer.html >control.log
node --test destroy-control.test.mjs cdp.test.mjs
```

At Chromium revision `b8b3d567f935b5119cf60ac377e3b9cfcc8bc657`,
[Blink's destroy method](https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_composition_layer.cc#62)
is a stub. This control isolates the API and layer-list failures. It calls
native destruction, queues a real render-state update without the destroyed
quad, rejects its reuse and makes repeated destruction idempotent. It handles
the sample's plain array dictionaries and WebGL quad, with no support for
other creators, bindings or layer types. The page, its checks, the native
render-state getter, texture objects and GL error handling stay unchanged.

Only one exact loopback route is eligible. The separate `control-only`
record contains the original check messages and counts, the current native
layer list and the control's call counts. The matrix ignores this record.
The runner unregisters the injection during cleanup. An already loaded
document retains its wrappers until navigation.

[Opaque textures](https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/webgl/webgl_rendering_context_base.cc#3457)
cannot be deleted from JavaScript. The retained-texture failure is expected
to remain. This control cannot prevent submission in the current frame,
directly free compositor resources or establish optical disappearance. Those require
a browser fix and device verification against the
[WebXR Layers lifecycle](https://immersive-web.github.io/layers/#dom-xrcompositionlayer-destroy).

## Wait for XR shutdown on a busy RAM guest

Run 256 printed 32 completed WebGPU stereo callbacks and three successful
eye readbacks, then timed out exactly 4.8 seconds later while awaiting
XRSession.end(). The Monado surface remained in the guest's SurfaceFlinger
listing for about another nine seconds. The next navigation timed out even
though the server later received it. The media trial also timed out 4.8
seconds after logging its sample result.

Set `PACIFIC_XR_SETTLE=1` for consecutive immersive trials under load.
The runner sends at most one shutdown request, waits for the observer's
end event and checks that the original page is visible. An `xr-exit` line
reports host elapsed milliseconds to the end acknowledgement and to the
visibility check. It cannot establish that every native surface has been
released. Shutdown shares an 18-second limit across all checks. Navigation
and initial page inspection get up to 12 seconds per call, retaining the
separate Sponza inspection budget. The RAM deadline still applies.

This applies after the result is captured. It changes no benchmark frame,
score or input. A stuck shutdown, replaced page or missing end event still
fails the run. Check the exit code in addition to the result line.

## Read both eyes after the projection gate correction

In a disposable session with the stock sample archive and the native
WebGL probe already passing, run

```sh
PACIFIC_NATIVE_READBACK=1 PACIFIC_SOURCE_CONTROL=1 \
  node cdp.mjs layers-samples/proj-multiview.html
```

Only the digest-pinned extension name check changes. The observer
records draws to a two-view attachment backed by the actual XR texture.
It reads one row from each layer on frames 7, 14 and 20. The verdict
requires successful readbacks at 1280 × 1440, image detail, differences
between eyes, actual two-view draws and advancing stereo callbacks.
Reading a row does not verify every pixel. Treat this as an instrumented
source control, outside both the official matrix and timing comparisons.

### Smaller input benchmark archive

For a RAM guest dedicated to the input selection benchmark or the
Prism host page, omit the media pack. Keep the full archive for any
sample matrix. Generate a separate byte-pinned ZIP on the host.

```sh
python3 -B benchmark_archive.py samples.zip benchmark.zip
PACIFIC_SAMPLE_ARCHIVE=samples.zip python3 -B -m unittest test_benchmark_archive
```

Stage benchmark.zip as the guest's samples.zip alongside the rebuilt
WebSamples.apk. Start the same Main activity with the additional flag
`--ez benchmarkOnly true`. Omit the media flags including everest.
The server requires a separate SHA-256 in this mode. It rejects mixed
media requests. Paths and bytes of retained files stay identical.
This saves staging space and transfer time. It does not demonstrate a
reduction in resident memory or XR frame time.
