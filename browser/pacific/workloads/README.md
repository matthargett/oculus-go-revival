# WebXR training and benchmark workloads

**Headset results are in the lab's gate reports, not in this repository.**
No file in this repository records a headset run of these pages: a search
of `docs/`, `browser/pacific/GATES.md` and the other `README.md` files for
the page and workload names finds only instructions (measured:
`grep -rn -i "babylon\|playcanvas\|three-radiance" docs browser/pacific/GATES.md`,
no match). The one device figure in this file, 590 ms for the Flocking
graph, has no command or run recorded beside it.

What this repository does establish is the desktop check: every page, and
the matrix plan below, ran in headless Chromium 158 with an emulated XR
runtime (IWER 2.10.0) and a software GPU. That checks page logic and the
trainer. It does not run the browser's OpenXR code, Chromium's own
`XRGPUBinding` or `XRWebGLBinding`, or the Adreno 530. Frame rates and
memory use on the headset are not tested here.

Statements below are labelled where it matters: **measured** (with the
command), **read** (with the file and line) or **not tested**.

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
| `pages/three-radiance.html` | three.js r188 with the radiance-cascades module from an open upstream pull request | WebGPU with the cascades; WebGL2 with the same scene and physics and flat ambient light | ES modules, CommonJS (Rapier) with embedded WASM |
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

- three.js `api=webgl2` is `WebGPURenderer` with `forceWebGL`: three's
  WebGL2 backend of its current renderer, not the classic `WebGLRenderer`.
  The cascades need compute shaders and storage buffers, so this mode has
  none; it is the three.js WebGL2 workload and the only three.js path with
  multiview at r188. It loads the same files as the WebGPU mode and adds
  no geometry or textures, so it stays inside the `low` budget.

`workloads.json` also lists what this directory does not serve: the lab's
own WebGPU scene, external apps, and Chromium's benchmark set.

Common query parameters: `api=webgpu|webgl2` and `load=low|mid|high`.
`low` is the only level sized for the headset. Each page exposes
`__pacificWorkload` with `ready`, `status`, `enterXR()` and `exitXR()`.

### Multiview, hands and reference space

| Switch | Pages | What it does |
| --- | --- | --- |
| `mv=1` | Babylon, three.js, PlayCanvas | Asks the engine for multiview. The page looks at the engine and the browser at run time, uses multiview when both have it, and reports which it was |
| `hands=1` | Babylon, three.js, PlayCanvas | Adds `hand-tracking` as an optional session feature and draws tracked hands with the engine's own helper: Babylon's hand-tracking feature (joint meshes, no hand models from its CDN), three's `XRHandPrimitiveModel`, PlayCanvas `XrHand` joints |
| `ref=local-floor\|local` | all four | Reference space to ask for. `local-floor` is the default and falls back to `local` with a raised rig |

What each engine does with `mv=1` at its pin:

- three.js r188, WebGL2: multiview is used when the context offers
  `OVR_multiview2` and the browser has `XRWebGLBinding.createProjectionLayer`
  (read: `build/site/vendor/three/0.188.0/build/three.webgpu.js:21714` and
  `:20802`). WebGPU: three turns it off with a warning (read: the same
  file, line 21235). The page passes the request on both back ends.
- Babylon.js 9.40.0, WebGL2: multiview is the WebXR layers feature with
  `preferMultiviewOnInit`, which needs `OVR_multiview2` and a session that
  was given `layers`. WebGPU: the layers feature sets
  `_isMultiviewEnabled=!1` (read: the minified `babylon.js`, that string).
  The page passes `preferMultiviewOnInit` on both.
- PlayCanvas 2.25.0 has no single-pass multiview: `OVR_multiview` does not
  occur in its build (measured: `grep -c OVR_multiview
  build/site/vendor/playcanvas/2.25.0/build/playcanvas.min.mjs` gives 0).
  The word `multiview` does occur, 15 times, around its
  `FramePassMultiView` class, which repeats a pass for each view of a
  WebGPU session (read: the same minified file). `mv=1` changes nothing in
  the engine; the page reports that.

WebGPU multiview needs two things that do not exist together today: an
engine branch that creates render pipelines for two views, and a browser
whose WebGPU XR binding accepts them (the lab's view-instancing work,
`../view-instancing`). Nothing here is hard-coded to "off": the pages ask,
the observer below looks for the adapter feature and for pipelines with a
view count, and a cell is counted as multiview when both the page and the
calls say so.

Every page reports what was active in `__pacificWorkload.status.xr`:

```
{api, multiview: {requested, active, engine, sameAsOff}, hands: {requested, enabled, tracked},
 referenceSpace: {requested, active}, seen: {...}}
```

`engine` is one sentence on why multiview was or was not active. `seen`
is the status object of `pages/xr-status.js`, a classic script every page
loads first. It watches calls the page makes anyway and records what the
browser gave: the session request and `enabledFeatures`, reference spaces
given and refused, XR frames, views, controllers, hands, hand joint poses
read per frame, the session output (base layer or projection layer,
texture type), multiview extensions and `framebufferTextureMultiviewOVR`
calls, WebGPU adapter features that carry multiview, and render pipelines
with `viewCount` of 2 or more. `__pacificXR.window()` returns the same
counts since the previous call. The observer adds one wrapped call per
frame and a look at `session.inputSources` on every fourth frame to the
`bench` pages as well; its cost on the headset is not tested.

## Scripted input

`xr-input.js` is injected before page scripts. Inside a real immersive
session it presents one input source with the `oculus-go` profile, an
`xr-standard` gamepad (trigger, touchpad), a sweeping target ray and
timed `select` events. It leaves the session and layers alone.
By default it hides the real controller so a run does not depend on
where the hardware happens to point. Set `__pacificInputConfig =
{mode: 'add'}` to keep real sources. Presses are latched per cycle, so a
frame longer than the press still produces one `select`.

Three settings can be changed while a session runs, and the matrix plan
does so:

- `controllers`: 0, 1 or 2. The second is the left hand's, mirrored.
- `hands`: two input sources with an `XRHand` of 25 joints each, answered
  through `getJointPose`, `fillPoses` and `fillJointRadii`. Their profiles
  are the ones Chromium gives a hand at the pin (read:
  `device/vr/openxr/openxr_interaction_profiles.cc:128-146`). With no
  controller, presses are the right hand's. Hands appear only in a session
  that was granted `hand-tracking`, as the browser's own do;
  `handsNeedFeature: false` lifts that.
- `head`: `'6dof'` moves the viewer along a closed path, 0.25 m to each
  side, by asking the browser for the viewer pose in an offset reference
  space. The views are still the browser's own. `'3dof'` leaves viewer
  poses alone.

It synthesises script-visible input only. It does not exercise the
OpenXR action path, hand tracking in the runtime, the HID driver, pose
prediction, or the browser objects those would produce. The runtime's
scripted devices do that part: see "Device control" under the matrix plan.

### What is drawn for an input source, and what is fetched for it

No page fetches a controller or hand model from a CDN, for any profile
the browser reports. What each does instead:

| Page | A controller, for example `oculus-touch` | A hand |
| --- | --- | --- |
| Babylon.js | The page forces the `oculus-go` profile on every input source and points Babylon at the pinned copy of `@webxr-input-profiles/assets` 1.0.20, so Babylon loads `profilesList.json`, `oculus-go/profile.json` and `oculus-go/none.glb` from `build/site` (read: `pages/babylon-interactivity.js:190`, `locks/babylon.json:112-125`). A Touch controller is drawn as a Go controller, with the Go's trigger and touchpad layout | Babylon's hand feature with its default meshes off: one instanced sphere per joint, nothing from `assets.babylonjs.com` (read: the same file, line 186). It removes the controller mesh of a source that has a hand |
| three.js | The page's own target ray, and a plain box at the grip. The page imports no `XRControllerModelFactory`, which is the three.js part that would fetch a profile and model (read: `pages/three-radiance.js:135-158`) | three's `XRHandPrimitiveModel`, pinned in `locks/three.json`: instanced spheres, no glTF |
| PlayCanvas | The page's own ray for the first source and a plain box at each grip. The engine has no controller models and names no input-profile host (measured: `grep -c "input-profiles\|profilesList" build/site/vendor/playcanvas/2.25.0/build/playcanvas.min.mjs` gives 0) | One sphere per `XrHand` joint, made by the page |

Measured in the desktop check on 29 December 2026, with
`PACIFIC_INPUT='{"hands":true,"controllers":2,"head":"6dof"}'` and
`hands=1`: three.js and PlayCanvas on WebGL2 and WebGPU and Babylon.js on
WebGL2 each ran with two controllers and two hands seen, 50 joint poses
read in a frame, no page error and no request off the site
(`node smoke.mjs`, exit 0 five times). Those sources were scripted ones
with the `oculus-go` profile. A source the browser itself reports as
`oculus-touch` has not been in front of any of these pages.

What is left out on purpose: the Touch model and Babylon's Touch layout
(thumbstick, squeeze, face buttons). To add them, pin
`oculus-touch/profile.json`, `left.glb` and `right.glb` of the same package
version in `locks/babylon.json` and stop forcing the Go profile for a
source whose first profile is pinned. A source whose profile is not
pinned must keep the forced one: Babylon's fallback for it is a model
from `controllers.babylonjs.com` (read: that host in the minified
`babylon.js`).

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

`stage.mjs` builds `build/site`, 86 MiB in 218 pinned files including the
heavier `load=mid` and `load=high` assets (measured: `node stage.mjs`).
The `low` pages download 9 to 20 MB each.
`smoke.mjs` enters an emulated session with the scripted controller and
fails unless XR frames were drawn, the scene acted on `select`, and
nothing was requested off-site. `PACIFIC_INPUT='{"hands":true,"controllers":2,"head":"6dof"}'`
sets the scripted input for a smoke run; the output's `seen` is what the
observer counted.

### Immersive Web samples

Ten pages of the Immersive Web samples are staged under
`build/site/vendor/webxr-samples/6d548461/` with the 61 files they load:
71 pinned files and 11.6 MiB, out of the archive's 322 files and 170 MiB.
With the 26 pinned dependency files the staged tree is 28 MB on disk
(measured: `du -sm build/site/vendor/webxr-samples`).
`locks/samples.json` pins each file by SHA-256 at the revision the lab
already uses (`../chromium-build/series.json`, `pins.sample`; the hashes
were taken from the archive `../samples/sources.lock` pins, after checking
its SHA-256). `stage.mjs` then does what the samples harness does:

- it applies the corrections in `../samples/fixes.json` that touch a staged
  file, checking the bytes before and after (one today: `proj-multiview`
  accepts `OVR_multiview2` as well as `OCULUS_multiview`);
- it points the two CDN imports at `deps/` and fetches those files from
  the pins in `../samples/sources.lock`.

Nothing of it is committed: `build/` is ignored. The pages are loaded with
`?usePolyfill=0`, entered through their own button, and judged only by
what the observer saw, since they report nothing themselves.

| Sample | API | Covers | States run |
| --- | --- | --- | --- |
| `immersive-vr-session` | WebGL2 | a session with no input, `local` | `3dof`, `6dof` |
| `input-selection` | WebGL2 | target rays and select, `local-floor` required | `3dof+controllers`, `6dof+controllers` |
| `immersive-hands` | WebGL2 | hand joints through `fillPoses` | `3dof+hands`, `6dof+hands` |
| `controller-state` | WebGL2 | gamepad buttons and axes | `3dof+controllers`, `6dof+controllers` |
| `webgpu/immersive-vr-session` | WebGPU | `XRGPUBinding` projection layer | `3dof`, `6dof` |
| `webgpu/input-selection` | WebGPU | input on WebGPU | `3dof+controllers`, `6dof+controllers` |
| `webgpu/immersive-hands` | WebGPU | hands on WebGPU | `3dof+hands`, `6dof+hands` |
| `room-scale` | WebGL2 | `bounded-floor`, then `local-floor` | `6dof`, `6dof+controllers` |
| `teleportation` | WebGL2 | offset reference spaces | `3dof+controllers`, `6dof+controllers` |
| `layers-samples/proj-multiview` | WebGL2 | texture-array projection layer with multiview | `3dof`, `6dof` |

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
grants the VR permission to that loopback origin (and the hand-tracking
permission, for a page load that is to have hands), runs each page in XR
for the given time, asks the browser to write child-process profiles
(`NativeProfiling.dumpProfilingDataOfAllProcesses`) and pulls
`cache/pgo_profiles` as a tar file. It prints one JSON line per run. A
run counts only if XR frames were drawn and the scene acted on `select`.

## The matrix plan

The `pgo` plan above gives each page one fixed input: one controller, a
still head. The matrix plan trains the whole grid the build is meant for:
Babylon.js, three.js, PlayCanvas and the Immersive Web samples, each with
WebGL2 and WebGPU, with and without multiview, and inside each session
3DoF and 6DoF, with and without hands, with and without controllers.

```sh
node stage.mjs
node train.mjs --plan matrix --dump --pull out/profraw
```

It loads a page once, enters one immersive session and steps the input
state inside it. A state lasts for a number of XR frames drawn, 600 by
default (`--frames`), not for a time, so a slow instrumented build trains
the same frame mix as a fast one.

**Cells.** A cell is engine, graphics API and multiview. Each of the six
engine pages is loaded with `hands=1&ref=local-floor&mv=1`. The page then
reports whether multiview was active:

- active: the session is the multiview cell, and the page is loaded once
  more without `mv=1` for the plain cell;
- not active, and the page drew as it does without the switch
  (`sameAsOff`): the session is the plain cell. No second load. The record
  carries `fellBack` and the page's reason;
- not active and drawn differently, or failed: the session counts for
  nothing and the plain cell gets its own load.

So the plan needs 16 page loads today and 22 when every engine page runs
with multiview (measured: `node train.mjs --plan matrix --budget`,
`pageLoads`). A sample page is one cell with the states it names in
`workloads.json`. Multiview counts only when the page says so and the
observer saw the calls: a `texture-array` projection layer with
`framebufferTextureMultiviewOVR` calls on WebGL, a pipeline with a view
count on WebGPU. A session whose API differs from the one asked for is an
error.

**States.** The eight states are run in an order that changes one thing
at a time: `3dof`, `3dof+controllers`, `3dof+hands+controllers`,
`3dof+hands`, `6dof+hands`, `6dof+hands+controllers`, `6dof+controllers`,
`6dof`. A 3DoF state has one controller, as the Oculus Go has; a 6DoF
state has two. Both device back ends below follow that. `--states a,b`
narrows the list. After each switch the
trainer waits up to 5 s for the page to show the state, then counts
frames. A state counts only if the observer's window for it shows what was
asked: the state's number of controllers (none, one or two), hand sources
present with at least 25 joint poses read by the page in a frame, or no
hands, and a head that
moved at least 0.05 m (6DoF) or less than that (3DoF). A state the device
cannot enter costs the 5 s, not the frames, and is recorded with the
reason. `--state-timeout` (120 s) bounds a state that draws too slowly.

**Device control.** What switches the state is a back end chosen with
`--device`:

- `page-script` (default) sets `xr-input.js` inside the page. Every record
  of a run says in `device.trains` what that is worth: the engines' input
  code and the browser code they call are trained; **no browser C++ input
  code is trained**, because the sources, joints and head movement never
  pass through it.
- `command` runs a host command for each state and switches the page
  script off (no scripted sources, real ones passed through). Placeholders:
  `{state}`, `{dof}` (3 or 6), `{hands}` (0 or 1), `{controllers}` (0, 1 or
  2), `{serial}`, `{package}`. `sh` runs the line on the host, so `$(( ))`
  arithmetic over the placeholders is worked out there.
  `--device-settle-ms` waits after it.

The commands that go with this tree are the two for the runtime's
scripted devices, [`PACIFIC_SIM`](../../../platform/pacific/monado/service/SIM.md):
a Monado service build that presents a moving head position, Touch
controllers and hands, switched by a mode. The mode is a sum: 1 for 6DoF,
2 for controllers, 4 for hands, 8 for the right controller alone. The
runtime takes it from the property `debug.pacific.sim` or from the mode
file `/data/local/tmp/apptest/sim-mode`, and there is one command for
each. The arithmetic is the same in both.

**Which command.** The operator picks by one check:

```sh
adb -s PACIFICRAM shell /system/bin/toolbox setprop debug.pacific.sim 0
adb -s PACIFICRAM shell /system/bin/getprop debug.pacific.sim
```

If the second line prints `0`, use the property command. If it prints
anything else, an empty line or an error, use the file command. The lab's
notes say the guest has no `setprop` program; whether
`/system/bin/toolbox setprop` works there is not known, and this check is
how to find out.

With the property:

```sh
adb -s PACIFICRAM shell /system/bin/toybox rm -f /data/local/tmp/apptest/sim-mode /data/local/tmp/apptest/sim-mode.new
adb -s PACIFICRAM shell /system/bin/toolbox setprop debug.pacific.sim 0
adb -s PACIFICRAM shell /system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
# start the pgo-gen browser now, with the flags above, then:
node stage.mjs
node train.mjs --plan matrix --device command --device-settle-ms 500 --dump --pull out/profraw \
  --device-command 'adb -s {serial} shell /system/bin/toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) ))'
adb -s PACIFICRAM shell '/system/bin/toolbox setprop debug.pacific.sim ""'
adb -s PACIFICRAM shell /system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
```

With the mode file:

```sh
adb -s PACIFICRAM shell "/system/bin/toybox mkdir -p /data/local/tmp/apptest && /system/bin/toybox chmod 755 /data/local/tmp/apptest"
adb -s PACIFICRAM shell "echo 0 > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode"
adb -s PACIFICRAM shell /system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
# start the pgo-gen browser now, with the flags above, then:
node stage.mjs
node train.mjs --plan matrix --device command --device-settle-ms 500 --dump --pull out/profraw \
  --device-command 'adb -s {serial} shell "echo $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) )) > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode"'
adb -s PACIFICRAM shell /system/bin/toybox rm -f /data/local/tmp/apptest/sim-mode /data/local/tmp/apptest/sim-mode.new
adb -s PACIFICRAM shell '/system/bin/toolbox setprop debug.pacific.sim ""'
adb -s PACIFICRAM shell /system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
```

In both, the lines before the browser starts come first for a reason: the
runtime takes the scripted devices on only if the property or the mode
file is valid when its service starts, and the browser connects to the
runtime when it looks for one. The source that gave the mode then is the
only one the runtime reads until its service restarts, and the mode file
wins when both are valid. So a run uses one command from start to end.

- The property block removes a mode file left from an earlier run first.
  With that file in place the runtime would follow the file, and every
  `setprop` of the run would succeed and change nothing.
- The lines after `train.mjs` take the devices away again: they clear the
  source and restart the service. In the mode file block the `setprop`
  line clears a property that the check above may have set. On a guest
  where no property can be set that line fails, and there it is not
  needed.
- The restart is `/system/bin/cmd activity force-stop --user 0`, as in
  the lab's scripts. It needs the guest's own tree. Where the lab's `adb`
  shell is the recovery's, the restart lines belong in the lab's `run`
  script
  ([SIM.md](../../../platform/pacific/monado/service/SIM.md#where-the-commands-run)).
- `train.mjs` stops with the command's error if it fails. A command that
  succeeds and changes nothing is no error to it: the states are then
  recorded as not entered. The runtime's start warning names the source
  it follows (`mode source file` or `mode source property`).

How the lines are put together:

- `sh` on the lab host runs the command template for each state. It works
  out `$(( ))` there, also inside double quotes. In the file command the
  double quotes make everything after `shell` one argument, so the
  redirection and the `&&` are left for the device's shell and the number
  is already in the text it gets. For `6dof+hands+controllers` that text
  is `echo 7 > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode`
  (measured: `node --test`, with an `adb` that prints its arguments).
- The value goes to `sim-mode.new` and is renamed over `sim-mode`, so the
  runtime reads the old value or the new one and never an empty file.
- Each device tool is named through the binary that holds it, by its full
  path, because the guest image has `toolbox` and `toybox` and no
  `setprop`, `chmod`, `mv`, `rm` or `mkdir` name. `setprop` and `getprop`
  are `toolbox` tools on Android 14; `chmod`, `mv`, `rm` and `mkdir` are
  `toybox` tools (read: AOSP `android-14.0.0_r50`,
  `system/core/toolbox/Android.bp:42, 44` and
  `external/toybox/Android.bp:91, 94, 111, 118`;
  `../../../platform/pacific/linux44/stage_framework.py:25-31`).
- None of these lines has been run on the guest.
  [SIM.md](../../../platform/pacific/monado/service/SIM.md#operator-commands)
  has the ownership and modes the file needs, where each line can run,
  and what the runtime logs.

Whoever can write that file or set that property drives every session on
a simulator build: the `adb` shell, and for the property also system apps
and, on the lab image, which boots with SELinux permissive, any process.
Keep the build on the lab image and off any headset a person uses
([SIM.md](../../../platform/pacific/monado/service/SIM.md)).

| State | `{dof}` | `{controllers}` | `{hands}` | Value set |
| --- | --- | --- | --- | --- |
| `3dof` | 3 | 0 | 0 | 0 |
| `3dof+controllers` | 3 | 1 | 0 | 10 |
| `3dof+hands+controllers` | 3 | 1 | 1 | 14 |
| `3dof+hands` | 3 | 0 | 1 | 4 |
| `6dof+hands` | 6 | 0 | 1 | 5 |
| `6dof+hands+controllers` | 6 | 2 | 1 | 7 |
| `6dof+controllers` | 6 | 2 | 0 | 3 |
| `6dof` | 6 | 0 | 0 | 1 |

(measured: `node --test`, "the property command sets the runtime
simulator's property for every state" and "the file command hands the
device one command with the host's sum in it, and that command leaves the
mode file". Both run the line through `sh` as the trainer does, with an
`adb` that prints its arguments. The second also runs the device's half
on the host, with the host's `chmod` and `mv` in place of toybox's and a
scratch directory in place of the guest's, and finds the value, a
newline, mode 644 and no `.new` file left.)

**One controller or two.** The trainer says a 3DoF state has one
controller. The simulator's first version always presented two. The
simulator was changed, not the trainer: it gained the value 8, "the right
controller alone". The reason is that the state is a statement about the
headset this build is for. A Go session has one controller, so the
browser code to train is the one-source path, with the other hand's
actions inactive; and a state name must mean the same thing under both
back ends, or their records cannot be compared. `page-script` is
unchanged. With hands as well, the left hand is then a bare hand and the
right hand holds the controller. The check holds a state to its number:
a 3DoF controller state with two controllers seen, or a 6DoF one with one,
is recorded as not entered with that reason (`node --test`, "a state
counts only when the frames show it"). Before this it accepted any number
from one up, and a run of the `command` back end against a browser that
already had two controllers counted `3dof+controllers` with two.

The one controller is a Touch, which is not what a Go will give. Chromium
binds no `oculus/go_controller` profile, so a Go controller can reach it
only as `khr/simple_controller`: a `generic-button` source with select and
no thumbstick, squeeze or face buttons (read:
`device/vr/openxr/openxr_interaction_profiles.cc:72-73, 294-304`). The
Touch state trains the general one-source path and the gamepad code. The
simple-controller path is not trained by any state here; SIM.md says what
a state for it needs.

The `3dof` state under the simulator is not the ordinary build's 3DoF in
one respect: the viewer is 1.6 m higher in every reference space, `local`
included (measured on the host: viewer in `LOCAL` at y = 0.00 m with the
value 0, y = -1.60 m when neither the mode file nor the property is valid
at the service's start).

**What the browser gives, as far as it is read.** Chromium at the pin
makes one input source per hand. A hand that holds a controller while its
joints are tracked is one source with the controller's profiles, a
gamepad and an `XRHand` (read: `device/vr/openxr/openxr_input_helper.cc:180`
and `third_party/blink/renderer/modules/xr/xr_input_source.cc:262-271`).
The observer therefore counts such a source as a controller and as a
hand; a source with a hand and only hand profiles is a hand alone
(`node --test`, `xr-status.test.mjs`). Under `page-script` a controller
and a hand are always separate sources, so its counts are as before.

Two things a record can show at a switch, neither a fault of the page
(read in Chromium at the pin; no browser was run):

- A `select` nobody made. If a switch takes a source away while its
  trigger is pressed, the page gets `selectend`; the browser keeps the
  pressed flag for that hand, and the first frame in which the hand has a
  source again it reports a click: `selectstart`, `select` and `selectend`
  in one frame, with user activation
  (`device/vr/openxr/openxr_input_helper.cc:144-146, 164-167`,
  `third_party/blink/renderer/modules/xr/xr_input_source.cc:333-362, 471-472, 632-644`).
  The scripted trigger is pressed about 0.6 s in every 4 s, so about one
  switch in seven that removes a source lands in a press, at most.
- One frame of the old profile list. When the kind of source in a hand
  changes, the runtime reports the new profile at the next sync, and the
  browser renews its profile list only when it polls the profile-changed
  event (`device/vr/openxr/openxr_api_wrapper.cc:1698-1703`), so a frame
  can carry the new source under the old profiles before it is replaced.

**The hand-tracking permission.** A session is given `hand-tracking` only
if the site holds the permission (read:
`content/browser/xr/service/xr_permission_results.cc:95-96`). Its DevTools
name is `handTracking` (read:
`third_party/blink/public/devtools_protocol/domains/Browser.pdl:52` and
`content/browser/devtools/protocol/browser_handler.cc:322-323`). For a
page load whose states include hands the trainer grants `vr` and
`handTracking` together, because `Browser.grantPermissions` sets the
whole list. A browser that rejects the name gets `vr` alone; the record's
`permissions` then carries `refused`, and the hands states are recorded
as not entered if the session is then not given `hand-tracking`. The
permission exists in the browser only where its
OpenXR backend is on (read:
`components/embedder_support/permission_context_utils.cc:114-119` and
`device/vr/public/cpp/features.cc:66-87`), which the `OpenXR` feature in
the launch flags above does on the headset. Measured on desktop Chromium
158, which has no OpenXR backend: the name is known and the grant is
refused with "Permission can't be granted in current context", where a
made-up name gets "Unknown permission type"; the trainer fell back to
`vr`, recorded the refusal, and the cells run under emulation still
counted all eight states, because the emulator gives the session feature
without the site permission. A refusal in the record therefore does not
by itself mean the hands states were lost.
Not checked on the headset: Android adds an operating-system permission
for hand tracking on what it calls an XR device (read:
`components/permissions/android/java/src/org/chromium/components/permissions/PermissionUtil.java:112-114`);
whether the guest counts as one is not known.

A third back end is one entry in `deviceControls` in `train.mjs`. No back
end vouches for itself: the check is always what the page saw.

**Records.** One JSON line per page load: `requested` and `active` (API,
multiview, reference space, views, session output), `reported` (the page's
own `status.xr`), `seen` (the observer's totals), `cell` (the cell the
session trained), `states` (for each: `wanted`, `frames` drawn, `seconds`,
`counted`, the observer's window as `seen`, and `reason` when not
counted), `processes`, and `fellBack`, `notValid` or `error`. A window's
`headY` is the height of its first viewer pose in the page's reference
space, in metres. A 3DoF head should be near 0 in `local` and near eye
height in `local-floor`. On a Linux host the ordinary head driver gave
-1.6 in `LOCAL` and 0 in `LOCAL_FLOOR` (`../../../platform/pacific/monado/service/SIM.md`);
the headset has not been checked. A last line
lists per cell what counted. `--strict` makes any state that did not
count fail the run; without it only errors do.

**Profile integrity.** A process writes its profile only when the dump is
requested, and a renderer that is replaced first exits without writing
(read: Chromium at the pin, `content/child/child_thread_impl.cc:206`,
`_exit(0)` under `CLANG_PROFILING` on Android). The matrix plan therefore:

- uses one tab and one origin for every page, and leaves the last page
  loaded until the dump is done;
- logs renderer and GPU process ids at the start and end of every load
  (`SystemInfo.getProcessInfo`; `adb shell ps` if that fails), and names
  the page's renderer as the one whose CPU time grew most;
- requests the dump once, after the last cell;
- checks before every load, after it and before the dump that every
  process a counted cell ran in is still there. If one is gone it prints
  `PROFILE INCOMPLETE` with the process and the cells it held, runs no
  further cells, and exits with code 4.

Start the recording build with two more disabled features, so that a
same-site navigation keeps its process:

```
--disable-features=SpareRendererForSitePerProcess,ProactivelySwapBrowsingInstance,BackForwardCache
```

Measured on desktop Chromium 158 with these flags: the 16 loads of the
plan ran in one renderer process and one GPU process. Killing the renderer
after the first of three cells gave `PROFILE INCOMPLETE`, no further cells
and exit code 4. On the headset this is not tested; whether Android keeps
the renderer for 16 loads is exactly what the log is there to show.

The `pgo` and `bench` plans are unchanged. They still navigate to
`about:blank` before the dump and log no process ids, so they cannot show
whether a renderer was replaced. Use the matrix plan for a recording run.

One profile file holds everything its process ran, so the engines of one
matrix run cannot be weighted against each other afterwards
(`../chromium-build/README.md`, the weights file). To weigh them, give
each engine its own browser launch and pull directory:
`--plan matrix --only babylon-webgl2,babylon-webgpu --pull out/profraw/babylon-1`.

### How long the matrix takes

Counted frames: 6 engine pages x 8 states + 20 sample states = 68 states,
x 600 frames = 40,800 frames (measured: `--budget`, `countedFrames`).

| Frame rate held | In-session time |
| --- | --- |
| 72 Hz | 567 s (9.5 min) |
| 60 Hz | 680 s (11.3 min) |
| 30 Hz | 1,360 s (22.7 min) |
| 10 Hz | 4,080 s (68 min) |

Add 16 page loads, and up to 5 s for each state that cannot be entered.
The frame rate of the instrumented build on the headset is not tested, so
which row applies is not known. `budget.worstCaseSeconds` is 21,625 s
(6 h): every load, settle and state running to its limit. Size a watchdog
from it, or lower `--state-timeout`.

### Which cells are valid today

"Emulation" is the desktop run of 29 December 2026 (measured): headless
Chromium 158 started with `--remote-debugging-port`, SwiftShader Vulkan and
the three disabled features above, IWER 2.10.0, then
`PACIFIC_DEVTOOLS=http://127.0.0.1:9333 PACIFIC_IWER=.../iwer.min.js node train.mjs --plan matrix --frames 60`.
It took 490 s for 16 loads, counted 11 of them, and exited with code 1
because of the five samples that could not start. Nothing in the table is
a headset result.

| Cell | Emulation | What the cell needs |
| --- | --- | --- |
| Babylon.js / WebGL2 / no multiview | counted, 8 of 8 states | |
| Babylon.js / WebGPU / no multiview | counted, 8 of 8 states | on the headset: Chromium's `XRGPUBinding` |
| three.js / WebGL2 / no multiview | counted, 8 of 8 states | |
| three.js / WebGPU / no multiview | counted, 8 of 8 states | on the headset: Chromium's `XRGPUBinding` |
| PlayCanvas / WebGL2 / no multiview | counted, 8 of 8 states | |
| PlayCanvas / WebGPU / no multiview | counted, 8 of 8 states | on the headset: Chromium's `XRGPUBinding` |
| Babylon.js / WebGL2 / multiview | fell back: the emulator has no `XRWebGLBinding.createProjectionLayer` | a browser that offers `OVR_multiview2` on the XR context and gives the session `layers`. The lab saw the extension only on the ANGLE-Vulkan route (read: `../samples/MULTIVIEW.md`, runs 241 and 266). The engine path exists. Not tested |
| three.js / WebGL2 / multiview | fell back, same reason | the same. The engine path exists (read: `three.webgpu.js:21714`). Not tested |
| PlayCanvas / WebGL2 / multiview | fell back: the engine draws one view per pass | an engine build that uses `OVR_multiview2`, and the browser as above |
| Babylon.js / WebGPU / multiview | fell back: Babylon 9.40.0 turns it off on WebGPU | an engine branch with two-view pipelines, and a browser whose WebGPU XR binding takes them (`../view-instancing`) |
| three.js / WebGPU / multiview | fell back: r188 turns it off on WebGPU | the same |
| PlayCanvas / WebGPU / multiview | fell back: one view per pass | the same |
| Samples / WebGL2 / no multiview | `immersive-vr-session`, `immersive-hands` counted. `input-selection`, `controller-state`, `room-scale`, `teleportation` did not start | the four hold an inline session while asking for the immersive one, which the emulator refuses ("An active XRSession already exists"). A browser with a real runtime allows it. Not tested |
| Samples / WebGPU / no multiview | all three pages counted | on the headset: Chromium's `XRGPUBinding` |
| Samples / WebGL2 / multiview | `proj-multiview` did not start, for the inline-session reason | as the engine WebGL2 multiview cells. Without the extension the page keeps its button disabled and the cell is recorded as `notValid`, not as an error |
| Samples / WebGPU / multiview | no page in the plan | a sample that draws two views in one WebGPU pass. The lab's view-instancing sample patch (`../chromium-build/series.json`, `view-instancing-sample`) is the candidate; it is served by the samples harness, not staged here |

The runtime simulator does not change which cells are valid: a cell is
engine, graphics API and multiview, and the table above stands with it or
without it. It changes what the eight input states inside a cell train,
and it has run nowhere but on a Linux host:

| Input states | `page-script` | `command` with the runtime simulator |
| --- | --- | --- |
| Head, 3DoF and 6DoF | The viewer pose is asked for in an offset reference space. Emulation: counted. Trains the browser's offset-space arithmetic, not tracking | The runtime moves the head ±0.15 m and sets the tracked bit; the browser's own pose code and `emulatedPosition` carry it. Runtime side measured on the host. Browser side read. Headset: not tested |
| Controllers: one in 3DoF, two in 6DoF | Scripted `oculus-go` sources inside the page. Emulation: counted. No browser C++ input code | The runtime presents `oculus/touch_controller` devices; the browser reports `oculus-touch` sources through its OpenXR action code. Runtime side measured on the host. Browser side read. Headset: not tested |
| Hands | Scripted sources with 25 joints, only in a session granted `hand-tracking`. Emulation: counted | The runtime's hand trackers and `ext/hand_interaction_ext`; the browser's hand tracker and `XRHand`. Needs the `hand-tracking` permission, which the trainer now grants. Runtime side measured on the host. Browser side read. Headset: not tested |
| Hands and controllers together | Separate controller and hand sources | One source per hand: the controller's profiles with an `XRHand`. In 3DoF the left source is a bare hand. Runtime side measured on the host. Browser side read. Headset: not tested |

"Measured on the host" is the simulator's own check, `sim-host/run.sh`
beside its note: an OpenXR client with the shape of Chromium's input
code (one action set per hand, a press, value and touch action per
button) that makes Chromium's suggestions for the simple controller,
Touch, Touch Plus, Touch Pro and EXT hand interaction saw the profile,
trigger, squeeze or grasp, thumbstick, active joints, grip pose and head
position each value calls for, in process and across the service IPC.
It does not suggest Chromium's seven other profiles. No browser was in
that check.

Not tested with the simulator, anywhere: the Android build of the
variant, a session on the headset, any page of this directory against
sources the browser reports, the frame mix of an instrumented browser
with real input, and whether a state settles within the 5 s the trainer
allows. The first recording run should be `--plan matrix --only
three-radiance-webgl2 --frames 120` with the command above, read state by
state.

Hands, under either back end:

- Hands states need a session that was granted `hand-tracking`, and that
  needs the site permission. The emulator grants the feature. On the
  headset the trainer grants the permission (above); before that change
  it granted only `vr`.
- With an ordinary runtime build Chromium is likely to grant the feature
  and then find no hands: it offers hand input when the runtime lists
  `XR_EXT_hand_tracking` and a hand-interaction extension (read:
  `device/vr/openxr/openxr_hand_tracker.cc:234-251`), which this Monado
  lists with or without the simulator (measured on the host), while
  creating a hand tracker fails without it (measured on the host).
  Inferred, not tested on the headset. Under `page-script` the scripted
  hands then appear, since the feature was granted; under `command` the
  four hands states are recorded as not entered.
- Two ways to fill the hands states: the simulator through `--device
  command`, which is the only one that runs the browser's hand code; or
  `page-script`, with `--input '{"handsNeedFeature":false}'` if the
  session is not given the feature.
- three.js, PlayCanvas and the samples read hands from the input sources.
  Babylon attaches a feature only when the session lists it (read for
  `layers` in the minified `babylon.js`; not tested for `hand-tracking`).

In the emulation run, the pointer click on a sample's button started the
session on five pages. On the five that hold an inline session the click
produced no request (the element under the button's centre was the inline
canvas), and the trainer clicked the element instead; each record says
which it was, as `entry`.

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

* Multiview has not been active in any run of these pages: not under
  emulation, which lacks WebXR layers for WebGL, and not on a headset in
  any record here. The code that reports it active is tested only against
  stand-in objects (`node --test`, `xr-status.test.mjs`).
* The 6DoF states of `page-script` move the viewer through an offset
  reference space. That exercises the browser's offset-space arithmetic,
  not positional tracking. The runtime simulator moves the head itself.
* The runtime simulator has passed a host check only. Nothing in this
  directory has run against it.
* The matrix plan leaves out `audio-worklet-webgl2` and
  `babylon-tick-webgpu`. They stay in the `pgo` plan.

* The dump command covers the GPU and renderer processes. Upstream never
  writes the browser process's counters on Android, and that process hosts
  the OpenXR backend. The build kit's `pgo-browser-profile` patch adds
  `browser.profraw` (never compiled; see
  [the build kit](../chromium-build/README.md)). Check that the pulled
  files include it, and the `openxr` row of the build kit's
  `profile/summary.txt`.
* An instrumented browser is several times slower. Training measures
  coverage, never performance.
* The pull needs a shell that can read the browser's data directory.
  Set `PACIFIC_PROFILE_DIR` if the lab mounts it elsewhere.
* `go-demo` runs through `../samples/cdp.mjs`. Add `xr-input.js` to the
  scripts that driver injects, next to its observer.
