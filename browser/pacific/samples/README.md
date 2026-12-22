# Offline WebXR sample checks for Pacific

The [official sample site](https://immersive-web.github.io/webxr-samples/)
expects external scripts, media, and a secure origin. This lab serves a
[pinned revision][upstream] from the Android 14 guest's own loopback
interface. Chromium treats loopback as a potentially trustworthy origin.
The ordinary browser process and the same OpenXR runtime used by native
clients handle every request. No mock XR provider is bundled in the APK.

For automated entry, temporary VR permissions and results across boots,
see the [CDP runner](AUTOMATION.md). For native feature probes and
per-eye readbacks see the [stereo controls](MULTIVIEW.md).

## Prepare a disposable guest

Use the [browser build prerequisites](../README.md), Python 3.9+, curl and
Node 18+. Keep all downloaded files, the debug signing key and the APK
private. The [input pins](sources.lock) cover the upstream ZIP, external
JavaScript, selected generic and Go input profiles and optional Everest
media. Review source changes if a pin stops matching. Stage the optional
movie only when testing video layers.

```sh
cd browser/pacific/samples
python3 -B stage.py --everest
bash build.sh
bash test.sh build/samples.zip build/everest.mp4
```

The host tests verify the archive, serve all 50 page routes, check the
polyfill gates, exercise valid and invalid requests, seek into the MP4
and test the optional observer. Run `bash test.sh` alone for the synthetic
tests without downloading anything. The optional `--verify` stage flag
checks an existing download without network access.

Stage `build/WebSamples.apk`, `build/samples.zip` and optionally
`build/everest.mp4` in the storage-isolated guest's
`/data/local/tmp/apks`. Keep these files read-only and allow traversal of
the directory by guest app UIDs. Only use this arrangement with trusted
guest packages. It assumes a temporary activity lab with permissive
policy. Keep the browser offline and the RAM storage budget in view.
The ZIP alone consumes about 155 MiB of that budget.

After installing the APK for user 0 and preparing the browser command
line as in the [provider experiment](../ADRENO530.md), launch from the
guest shell. Omit the Everest argument when the MP4 is absent.

```sh
cmd activity start --user 0 -n org.gorevival.websamples/.Main --ez everest true
dumpsys activity org.gorevival.websamples/.Main
```

Wait for `XRSAMPLE root` with the URL. Append a line from [pages.txt](pages.txt)
to **that complete URL**, including the per-run path prefix. Keep the URL
private. The default page is the [packed WebGPU probe](../index.html).
The optional intent extra `--es sample webgpu/vr-barebones.html` changes
the first page. The extra `--ez serveOnly true` starts the server alone.

The server binds only 127.0.0.1 port 37919 for at most 300 seconds per
launch. It accepts GET requests under the random prefix for known ZIP
entries, selected bundled dependencies and the probe's text records.
The browser policy restricts page subresources to this origin and local
blob/data objects. Filesystem paths never come from a URL. Android may
reclaim the background app earlier. Report interrupted loads separately.
Stop the app, remove temporary browser flags and discard the development
profile after testing. A random path cannot isolate permissions, which
apply to the entire origin.

## What to test

[pages.txt](pages.txt) contains 18 main pages, 12 WebGL layer samples,
10 WebGPU samples and 10 test pages. It excludes the navigation pages,
report and explainer, AR and real-world sensing demos. The set excludes
the AR-first anchors sample because it requires anchors even on its VR
fallback. The boundary and multiview-occlusion samples request AR.
Use the VR defaults on mixed-mode pages. The hand and room-scale pages
test unsupported or optional features on this seated headset. Never
infer tracked hands, room bounds or controller input from a session
alone. Only exercise XR permissions on the permission-request page.

For Chromium automation, install [observe.js](observe.js) in the default
world using Page.addScriptToEvaluateOnNewDocument before navigating. It
records requests, viewer-pose callbacks, layer creation, active layer
count and selection events in `window.__xrprobe`. It keeps the active
immersive session in `window.__xrSession` to permit clean teardown.
The observer adds work per callback. Repeat performance tests without
it. The browser's callback counts cannot establish physical display
timing. Confirm a native OpenXR instance and frame submission in the
guest log. Check the view-specific content and display independently.

Scope any temporary browser VR permission override to the exact loopback
origin. Do not grant camera, AR, microphone or unrelated permissions.
Check foreground activity and document visibility between samples.
On the Go, a failed request could leave Chromium's XrHostActivity
above its tab. A background tab cannot establish an XR result.
Distinguish no activation, session refusal, failure after creation, and
successful presentation.

- Most pages use `#xr-button` or `button.webvr-ui-button`. The inline
  stereo page starts an inline session and reports in `#stereoStatus`.
- Both input selection benchmarks use `#benchmark_button`. This starts
  the session itself. Read `#benchmark_status` through completion. Each
  starts with a five-second warmup and uses ten-second measurements and
  a 95% threshold. [The WebGPU benchmark][benchmark] defaults to 90 Hz
  if session.frameRate is unavailable. Record the actual target before
  interpreting the result. Success measures shape throughput. Verify
  select events separately with an admitted input source.
- WebGPU quad, cylinder, equirect and cube pages start with a grid
  projection enabled. Check two active layers and the [redraw result][redraw]
  under `#status`. Repeat with the stereo control checked. A layer
  constructor alone cannot show correct binocular content.
- The [destroy check][destroy] waits eight seconds after drawing before
  removing a layer. Wait for its own pass and failure totals.

## Local dependencies, fallback and media

The server substitutes only dependency URLs in the pinned source on
normal runs. It serves motion controllers, a limited profile inventory,
resonance audio and the WebGL media sample's own layers polyfill from
private APK assets. Missing profiles produce a recorded 404. Fonts and
other unmirrored remote assets remain blocked.

Of the 50 cases, 35 construct the optional [WebXR polyfill][polyfill].
Each checks `usePolyfill` and defaults to true. The constructor injects
a provider only when navigator lacks xr. On a browser with
navigator.xr.isSessionSupported its legacy compatibility branch leaves
the native interface intact. Use `?usePolyfill=0` to skip construction.
The switch is parsed numerically.

Only [the WebGL media-layer sample][media] constructs
[WebXRLayersPolyfill][layers]. Its pinned 1.1.0 build returns early
when both XRMediaBinding and XRWebGLBinding exist. Otherwise it may
replace session methods and both bindings, logging `Injected Layers
Polyfill`. Report that case separately. The WebGPU media-layer sample
has no such fallback. Record global constructors before and after page
load and collect that console message when testing.

- The original stereo video page uses its bundled VP8 WebM.
- `--ez everest true` verifies and redirects only the default movie of
  both media-layer pages to the original 38,006,047-byte 4300×4300 AVC
  file. Decoder capability and layer support are separate checks.
  Use the [opt-in VP9 control](VP9.md) to diagnose demux failures and
  compare presentation after a native media layer becomes active.
- `--ez substitute true` explicitly changes the equirect video page's
  2.62 GB Sloths clip to the bundled top/bottom 960×1080 Big Buck Bunny
  WebM. The guest log and page label the substitution. The dimensions
  and layout hints are adjusted. This tests the API path using a flat
  stereo movie, so it cannot certify original encoding or projection.
  Otherwise the remote movie stays blocked. Other video options are
  outside the mirror.

[upstream]: https://github.com/immersive-web/webxr-samples/tree/6d548461574f733e2d0578deb32b6f0387735dab
[polyfill]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/js/third-party/webxr-polyfill/build/webxr-polyfill.module.js#L6038-L6050
[media]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/media-layer-sample.html#L60-L66
[layers]: https://immersive-web.github.io/webxr-layers-polyfill/build/webxr-layers-polyfill.js
[benchmark]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/input-selection-benchmark.html#L971-L985
[destroy]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/destroy-layer.html
[redraw]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/layer-test.js#L227-L246
