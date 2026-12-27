# WebXR training and benchmark workloads

**Not run on a headset.** The pages pass the desktop checks below, in
headless Chromium with an emulated XR runtime and a software GPU. Frame
rates, memory use and Chromium's own WebGPU binding on the Adreno 530 are
unmeasured.

These pages give the Pacific browser current engine content to train a
[profile-guided build](../chromium-build/README.md#optimised-builds) and
to benchmark it. They are sized for 3 GB of RAM and one 3DoF controller.
Every third-party file is pinned by SHA-256 in `locks/` and fetched at
staging time. Nothing third-party is committed and no page loads anything
off its own origin.

| Workload | Engine at the pin | Graphics API | Module formats |
| --- | --- | --- | --- |
| `pages/babylon-interactivity.html` | Babylon.js 9.40.0, glTF `KHR_interactivity` graphs with anisotropy, iridescence, sheen and clearcoat models | WebGPU, WebGL2 | UMD scripts, Draco and KTX2 WASM through worker script glue |
| `pages/playcanvas-vat.html` | PlayCanvas 2.25.0, vertex-animation-texture crowd | WebGPU, WebGL2 | native ES modules, Jolt WASM from an ES module |
| `pages/three-radiance.html` | three.js r188 with the radiance-cascades module from an open upstream pull request | WebGPU only | ES modules, CommonJS (Rapier) with embedded WASM |
| `pages/audio-worklet.html` | no engine: raw WebGL2 scene, Web Audio graph from GoogleChromeLabs/web-audio-samples | WebGL2 only | ES-module worklets, a classic Worker with a SharedArrayBuffer ring, Emscripten WASM compiled inside the audio worklet scope |

Page switches used when measuring:

- Babylon: `model=` takes a comma-separated list of graph assets and replaces
  the preset's list. The low set is the Events graph alone. Flocking runs a
  2,134-node graph on every tick, which costs about 43 ms of script per frame
  on a desktop core and about 590 ms on the Oculus Go, so it is only in the
  mid and high sets. The `pgo` plan adds one run with `model=events,perf` so
  that an on-tick graph is still trained.
- three.js radiance: `gi=0` keeps the scene and replaces the cascades with
  flat ambient light. `every=N` (1 to 16) overrides how often the probes are
  updated.

`workloads.json` also lists what this directory does not serve: the lab's
own WebGPU scene, external apps, and Chromium's benchmark set.

Common query parameters: `api=webgpu|webgl2` and `load=low|mid|high`.
`low` is the only level sized for the headset. Each page exposes
`__pacificWorkload` with `ready`, `status`, `enterXR()` and `exitXR()`.

## Scripted controller

`xr-input.js` is injected before page scripts. Inside a real immersive
session it presents one input source with the `oculus-go` profile, an
`xr-standard` gamepad (trigger, touchpad), a sweeping target ray and
timed `select` events. It leaves the session, views and layers alone.
By default it hides the real controller so a run does not depend on
where the hardware happens to point. Set `__pacificInputConfig =
{mode: 'add'}` to keep real sources. Presses are latched per cycle, so a
frame longer than the press still produces one `select`.

It synthesises script-visible input only. It does not exercise the
OpenXR action path, the HID driver or pose prediction.

## Audio worklets and workers

`pages/audio-worklet.html` runs five upstream processors unmodified: a
noise generator into a one-pole filter and a bit crusher (JavaScript), a
supersaw synth (WebAssembly), and a ring-buffer reader fed by a Worker
through a SharedArrayBuffer. Each source has an HRTF panner at its
emitter and the listener follows the head pose. `select` on an emitter
toggles its source. The touchpad sweeps the filter.

`status.audio` holds what a device run should compare: render quanta per
processor, `realtime` (quanta against wall time), ring underruns and lag,
and `outputLatency`. The worklet scope has no high-resolution clock, so
by default only the worst `process()` call is timed, to 1 ms. `?clock=sample`
adds a Worker that spins for 25 ms in every 500 ms to supply one, and
`?clock=spin` occupies a whole core. Use neither in a pacing comparison.
The upstream ring buffer updates shared state without atomics. A negative
`ringLagFrames.min` is that race, not a device fault.

## Second gamepad: DualSense

`pages/playcanvas-vat.html` also reads the Gamepad API (`pad=auto`, the
default; `pad=off` disables it). A Sony DualSense (054c:0ce6, Edge
054c:0df2) is recognised from `Gamepad.id`. The left stick glides the rig,
R2 sets crowd tempo and throw strength, and Cross or a full R2 pull acts as
`select`, counted in `status.padSelects`. `status.gamepad` records the id,
layout, the effect types the actuator lists, and which haptic path ran.

**There is no web API for adaptive triggers.** At the Chromium pin the
effect types are `dual-rumble` and `trigger-rumble`, and the second is
for Xbox impulse triggers. `status.gamepad.adaptiveTriggers` is therefore
`unavailable`, or `webhid-unconfirmed` when `navigator.hid` exists. That
value proves nothing on this headset: Chromium's Android WebHID backend
needs Android 17. `pad=hid` writes the DualSense output report through
WebHID after a click, for desktop use. On the headset the route is the
project's hidraw bridge (`../../../platform/pacific/SONY.md`) or a
Chromium patch.

`?test=dualsense` loads `pages/fixtures/virtual-dualsense.js`, a scripted
stand-in pad. It exists so the code path runs in the desktop check. No
real pad has been tried.

## Stage and check on a desktop

Node.js 22.4 or later. The smoke run needs Playwright with Chromium and
a copy of [IWER](https://github.com/meta-quest/immersive-web-emulation-runtime)
2.10 (`npm install iwer@2.10.0` somewhere outside this tree).

```sh
node stage.mjs
node --test
PACIFIC_IWER=/path/to/iwer/build/iwer.min.js node smoke.mjs 'pages/playcanvas-vat.html?api=webgpu' 10
```

`stage.mjs` builds `build/site`, about 74 MiB including the heavier
`load=mid` and `load=high` assets. The `low` pages download 9 to 20 MB each.
`smoke.mjs` enters an emulated session with the scripted controller and
fails unless XR frames were drawn, the scene acted on `select`, and
nothing was requested off-site.

## Train on the headset

Use the disposable RAM-boot lab only. Install the `pgo-gen` APK and start
it with the lab launcher. Besides the lab's usual flags the browser needs:

```
--enable-features=OpenXR,WebXRWebGPUBinding
--enable-blink-features=WebXRGPUBinding
--disable-features=SpareRendererForSitePerProcess
```

The last flag follows Chromium's own profile script, which disables the
spare renderer so that profiles are not written too early. Then, on the
host with the device authorised over ADB:

```sh
node stage.mjs
node train.mjs --plan pgo --seconds 45 --dump --pull out/profraw
```

`train.mjs` serves `build/site` to the device through `adb reverse`,
grants the VR permission to that loopback origin, runs each page in XR
for the given time, asks the browser to write child-process profiles
(`NativeProfiling.dumpProfilingDataOfAllProcesses`) and pulls
`cache/pgo_profiles` as a tar file. It prints one JSON line per run. A
run counts only if XR frames were drawn and the scene acted on `select`.

### How long it runs, and stopping it

`--seconds` is the time after the immersive session starts. Loading the
page comes before it and collecting the record after it, so the command
runs longer than `--seconds`. The first line printed gives the longest it
can take (`budget.worstCaseSeconds`, from the limits the trainer applies
to itself); `--budget` prints that line and exits without touching the
device. Start any watchdog from that number, not from `--seconds`.

To stop a run early, send `SIGTERM` once. The trainer ends the session,
writes the record with what it counted so far (`interrupted`), removes
the two `adb` ports, resets the permission and exits with code 2, within
45 s. More signals while it does that are ignored. Each record carries
`marks`: host clock times of `navigate`, `ready`, `session`, `stepsDone`
and `measuredEnd`, for lining it up with other traces.

`--query text` appends `text` to the page's address (`?text`, or `&text`
if the page already has a query), for a switch the page reads from there.
The record then carries the address used as `url`.

## External apps

An app that is private, or built elsewhere, stays out of this repository.
Describe it in a JSON file kept with the app and pass that file to both
tools. Nothing in it is copied here.

```sh
node stage.mjs --external /path/to/app.workload.json
node train.mjs --external /path/to/app.workload.json --seconds 120 --dump --pull out/profraw
```

| Field | Meaning |
| --- | --- |
| `id`, `api`, `formats` | as in `workloads.json` |
| `copy` | `[{from, to}]`: built files and mirrored assets to place under `build/site`. `from` is relative to the description file |
| `page`, `host` | path under the site, and the host name to load it from. Babylon's stock XR button needs `localhost`, not `127.0.0.1` |
| `routes` | `[{pattern, dir}]`, `[{pattern, status, body}]` or `[{pattern, fail}]`. Requests to other hosts are answered from staged files, with a fixed reply, or failed, through DevTools request interception. Patterns are `https://host/path*` or `https://*.domain/*`. A last route `{"pattern": "https://*", "fail": "NameNotResolved"}` fails every other HTTPS request at once |
| `ready`, `enter` | selector that appears when the app has loaded, and the element to click (a real pointer click) or an expression to run |
| `input` | initial settings for `xr-input.js`, such as a fixed aim in `local-floor` space with timed presses off |
| `steps` | after the session starts, one of each per step: `wait` ms, `config` changes, one `press`, `eval` (a returned promise is awaited), or `until` (an expression polled until true). `eval` and `until` take `timeoutMs`, 30000 by default |
| `probe` or `probeFile`, `status`, `check` | script injected with the controller (inline, or a file beside the description), an expression recorded at the end, and an expression that must be true for the run to count |

Use routes for every telemetry host the app has, so that training runs
report nothing. Without an app-side signal the trainer can only confirm
that the session drew frames and received input, so give `check` a real
one, for example a rise in instanced draws per frame once playback starts.

A headset that is online must not let internet latency into a
measurement. Mirror every file the app fetches at run time, end the
routes with the catch-all, and start the browser with
`--host-resolver-rules="MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1"`,
which also stops plain HTTP and WebSocket lookups that request
interception does not see. Each record then shows what the page asked
for: `answered` counts replies by route, `missing` lists mirrored paths
that were not on disk, `unrouted` lists hosts that only the catch-all
caught, and `otherHostsAfterSteps` counts off-site requests made after
the steps finished, which is the measured part of a run. `stepsSeconds`
is how long the steps took. When a step fails, the record carries the
`status` expression's value from that moment.

To rehearse on a desktop without a headset or adb, start Chromium with
`--remote-debugging-port=9222` and a software Vulkan adapter, then set
`PACIFIC_DEVTOOLS=http://127.0.0.1:9222` and `PACIFIC_IWER` as for the
smoke run. On 25 December 2026 two bundled pages and one external app
(a webpack-bundled Babylon.js WebGL2 app with a mirrored asset host, an
input-profile mirror and telemetry answered locally) ran this way.

## Diagnosing a session that starts and draws nothing

```sh
node train.mjs --external /path/to/app.workload.json --seconds 30 \
  --inject diag/xr-graphics.js --report '__xrGraphics.report()'
```

`diag/xr-graphics.js` records, for any workload: the graphics backend of
the page's WebGL context and whether it offers multiview; the features
the session was asked for and given; whether the page attached a base
layer or WebXR layers, and each layer's texture type and size; every one
of those calls that threw; and how many frames ran. The report is read
even when the run fails with "no immersive session started".

A page that asks for a `texture-array` projection layer, which engines do
when they draw both eyes in one pass, makes this Chromium back the layer
with a two-layer hardware buffer. `ahbprobe` in
`platform/pacific/graphics/driver-tests` tests that buffer path on the
device without the browser.

## Diagnosing a WebGPU page that loses the GPU process

`--inject file.js` adds a script to any workload, after the controller
and the workload's own probe. `--inject-config '{...}'` is handed to it
as `__injectConfig`, and `--report 'expression'` is recorded as `report`
whether the run passed or failed.

```sh
node train.mjs --only playcanvas-webgpu --seconds 20 --inject diag/gpu-trace.js \
  --report '__gpuTrace.report()'
```

`diag/gpu-trace.js` records every bind group layout, pipeline and draw
the page issues, and groups draws into signatures: pipeline, bind groups
with entry and dynamic-offset counts, vertex buffer slots, index format,
instancing, a non-zero first instance or base vertex, and any set that
carried dynamic offsets earlier in the pass and carries none now. The
renderer outlives a GPU process crash, so the report is still readable.
Commands run in the GPU process some time after the page issues them, so
the last draw listed is near a fault, not at it. Narrow it with the
switches: `fillEmptyGroups` gives every empty bind group layout one
unused entry, `skipSignatures` and `onlySignatures` drop draws by
signature, and `drawRange` keeps a range of draw ordinals. Signature
numbers follow first appearance, so read them from a run on the same
device before using them.

On desktop Chromium the PlayCanvas page at `load=low` issued nine
signatures. Every indexed draw bound one empty bind group among three
with dynamic offsets, three signatures used a non-zero first instance
with one instance, and two reused a set index that had held dynamic
offsets for an empty group.

Known gaps:

* The dump command covers the GPU and renderer processes. Whether the
  browser process, which hosts the OpenXR backend on Android, writes a
  profile is unverified. Check the pulled file names and the `openxr`
  row of the build kit's `profile/summary.txt`.
* An instrumented browser is several times slower. Training measures
  coverage, never performance.
* The pull needs a shell that can read the browser's data directory.
  Set `PACIFIC_PROFILE_DIR` if the lab mounts it elsewhere.
* `go-demo` runs through `../samples/cdp.mjs`. Add `xr-input.js` to the
  scripts that driver injects, next to its observer.
