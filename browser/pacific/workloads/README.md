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
| `pages/pad-models.html` | three.js r188: a model from primitives for every game pad and every XR input source, on the page and in a session. A test page, in the matrix plan only | WebGPU, WebGL2 | ES modules |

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
| Babylon.js | A source whose first profile is `oculus-go` or `oculus-touch` is drawn as itself, from the pinned copy of `@webxr-input-profiles/assets` 1.0.20 in `build/site`: Babylon loads `profilesList.json`, then `oculus-go/profile.json` and `none.glb`, or `oculus-touch/profile.json` with `left.glb` or `right.glb`. Every other source is given the `oculus-go` profile by force and drawn as a Go controller (read: `pages/babylon-interactivity.js:182-186, 193-195`, `locks/babylon.json:112-147`) | Babylon's hand feature with its default meshes off: one instanced sphere per joint, nothing from `assets.babylonjs.com` (read: the same file, lines 189-191). It removes the controller mesh of a source that has a hand |
| three.js | The page's own target ray, and a plain box at the grip. The page imports no `XRControllerModelFactory`, which is the three.js part that would fetch a profile and model (read: `pages/three-radiance.js:135-158`) | three's `XRHandPrimitiveModel`, pinned in `locks/three.json`: instanced spheres, no glTF |
| PlayCanvas | The page's own ray for the first source and a plain box at each grip. The engine has no controller models and names no input-profile host (measured: `grep -c "input-profiles\|profilesList" build/site/vendor/playcanvas/2.25.0/build/playcanvas.min.mjs` gives 0) | One sphere per `XrHand` joint, made by the page |
| `pad-models` | The page's own shape for every source, built from primitives. For a held controller it reads the `profile.json` of the source's profile from the samples' staged registry, to learn which controls the profile has, and never the model file (read: `pages/pad-models.js:5-10`) | The page's own shape, joint by joint |

Measured in the desktop check on 29 December 2026, with
`PACIFIC_INPUT='{"hands":true,"controllers":2,"head":"6dof"}'` and
`hands=1`: three.js and PlayCanvas on WebGL2 and WebGPU and Babylon.js on
WebGL2 each ran with two controllers and two hands seen, 50 joint poses
read in a frame, no page error and no request off the site
(`node smoke.mjs`, exit 0 five times). Those sources were scripted ones
with the `oculus-go` profile.

A source with the `oculus-touch` profile has been in front of the Babylon
page only as a page-script stand-in (`pages/fixtures/virtual-pads.js`,
below): in the matrix dry run the page then fetched
`oculus-touch/profile.json`, `left.glb` and `right.glb` from the site
(measured: the observer's `models` in the record of `babylon-webgl2`,
state `6dof+sense`; it lists profiles and file names, not hosts) and
nothing from another host (measured: a script injected with `--inject`
that counts the hosts in the page's Resource Timing entries, over
`--plan matrix --only babylon-webgl2 --states 6dof,6dof+sense --frames 60`,
reported 28 requests, all to the site's own host). A source the browser
itself reports as `oculus-touch` has not been in front of any of these
pages.

A PS VR2 Sense controller has no profile of its own in the registry at
this version. The runtime's scripted Sense reaches the browser as an
`oculus-touch` source (read:
[SIM.md](../../../platform/pacific/monado/service/SIM.md), "A Sense or
the gamepad in Chromium"), so Babylon draws it as a Touch, and the two
`input-selection` samples ask the staged registry for the Touch model
(read: `input-selection.html:170-173`, `webgpu/input-selection.html:268`
of the staged samples). A source whose profile is not pinned must keep
the forced Go profile on the Babylon page: Babylon's fallback for it is a
model from `controllers.babylonjs.com` (read: that host in the minified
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

## Game pads and PS VR2 Sense controllers: the test page

`pages/pad-models.html` answers one question for each controller the lab
simulates: does it show up for a page, and does it move. It draws a model
for every pad of the Gamepad API (one shape per family: DualShock 4,
DualSense, Xbox, Steam Controller; an unknown id gets a plain shape) and
for every XR input source, on the visible page before a session and
inside one. A pad has no pose, so its model floats in front of the viewer.
The page also makes the calls an application would make, so that the
browser code behind them runs: the two gamepad events,
`vibrationActuator.playEffect()` once a second, `pulse()` on a source's
first haptic actuator, and the touch contacts of a pad under either
attribute name (`touches`, the specification's, or `touchEvents`,
Chromium's behind a flag). Switches: `api=webgpu|webgl2`, `hands=1`,
`ref=`, `mv=1`, as on the engine pages, and `models=profiles` (the next
section). It tells the observer what it drew.

The observer (`pages/xr-status.js`) keeps the record. It touches the
Gamepad API only when it is armed, `__pacificXR.pads(true)`, which the
trainer does for a state with a game pad and for no other. A window then
carries:

- `pads`: every pad seen (`id`, vendor and product read from the id,
  `mapping`, button and axis counts), the `gamepadconnected` and
  `gamepaddisconnected` events, which axes moved and which buttons were
  seen pressed or between 0 and 1, touch and motion samples where the
  browser has an attribute for them, pointer movement, the haptic calls
  and how they ended, `inSession` (whether the pad's data still advanced
  while an immersive session ran: `live`, `stale` or `absent`) and `keys`
  (key events that arrived meanwhile);
- `sources`: every XR input source with its profiles, `mapping`, button
  and axis counts, what changed, the number of haptic actuators, how far
  the grip moved, and `changes`, one entry for each `inputsourceschange`
  event;
- `models`: what the page says it drew, or, for a page that says
  nothing, which profile files it fetched from a staged registry;
- `clock` and `ticks`: `xr` and the XR frames in a session, `raf` and the
  page's animation frames before one.

`pages/fixtures/virtual-pads.js` has page-script stand-ins for the same
devices, for a desktop without the hardware or the lab's simulators:
`pad-models.html?fake=<mode>` loads it, and the trainer injects it under
the `page-script` back end. `__pacificPads.mode('xbox-bt:full')` takes the
pad player's device names and timelines, and `sense` for a Sense pair.
The stand-ins show what a page does with a pad. They run no gamepad
provider, no mapping, no kernel driver and no OpenXR action, so a record
made with them trains none of that code; every id they report carries
`(page script)`.

None of this has run on a headset, and no real pad or Sense controller
has been in front of the page. What ran is the desktop check with the
stand-ins (measured: the dry run under "Which cells are valid today").

## Input profiles and models for those controllers: `pages/profiles-own`

`pages/profiles-own` holds input profiles and binary glTF models for the
same five families, written here, in the layout and the schema of the
WebXR input profile registry (webxr-input-profiles, read at commit
`f4992299`): a registry profile and an asset profile for each, and a
model for each layout. Its README has the details, the licences and
what an upstream change would have to touch. The registry's own files
that check and build them (its schemas, three files of its build code,
its motion-controllers library) are not in this repository:
`locks/input-profiles.json` pins them and `stage.mjs` fetches them, as
for every other third-party file here. In short:

- The PS VR2 Sense profile, `sony-psvr2-sense`, is an ordinary
  `xr-standard` profile for the left and the right hand, and its
  fallback list ends in `generic-trigger-squeeze-thumbstick`.
- The game pad profiles are a draft. Both WebXR documents say a
  traditional gamepad is not an XR input source, and the registry's
  gamepad schema allows the mappings `""` and `"xr-standard"` only. The
  six files use a third value, `"standard"`, and pass that schema with
  that one line changed, which the tests make from the fetched file and
  one operation kept as data. They also pass the upstream build's
  own check as it is today, because a misspelt reference in the
  registry's layout schema keeps the gamepad schema from being applied
  (measured, see the directory's README).
- The models are own approximations, generated from boxes, discs, rods
  and rings by `pages/profiles-own/tools/models.mjs`: 39 to 61 kB each,
  no texture, the same bytes on every run. No vendor asset and no other
  project's model was used.

`pad-models.html?models=profiles` draws these models where it has one
for the controller, and its own primitives otherwise; without the
parameter the page is as it was and loads none of the files below. The
models are loaded and moved by code the page did not write: three.js
r188's `XRControllerModelFactory` with its `GLTFLoader` and the
motion-controllers library it carries (five more pinned files in
`locks/three.json`), reading the tree `stage.mjs` builds in
`build/site/pages/profiles-own/dist/profiles` with the upstream asset
build's merge code, as fetched. What the observer is told does not change: `from`
stays `own` and `key` stays the pad's family or the source's first
profile. The profile, the model file and the nodes that have left their
place at rest are in `__pacificWorkload.status.profiles`.

| Device | Profile id | The lab's simulation alone | The test page as it was | With `models=profiles` | With the Chromium changes C2 and C3 (not written) |
|---|---|---|---|---|---|
| PS VR2 Sense | `sony-psvr2-sense` | no page sees the id: Chromium is predicted to report the pair as `oculus-touch` (`SIM.md`) | the page's primitives | this model, when the source's list names the id: today only the stand-in `sense:full:sony` | C2 (the Sense's profile in Chromium's OpenXR backend) reports the id; the page then draws this model |
| DualShock 4 | `sony-dualshock-4` | a Gamepad API entry; no browser gives a game pad a profile id | the page's primitives, by `Gamepad.id` | this model; the page makes the profile list from `Gamepad.id` | C3 (an experimental input source for the runtime's gamepad role) gives one generic source without device identity: `generic-gamepad` at most |
| DualSense, DualSense Edge | `sony-dualsense`, `sony-dualsense-edge` | as above | as above | the DualSense model for both: the Edge profile has no model and falls back | as above |
| Xbox One and Series pads | `microsoft-xbox` | as above | as above | this model | as above |
| Steam Controller (2026) | `valve-steam-controller-2026` | as above | as above | this model, from the lab's unmapped button order or Chromium's desktop one | as above |
| any other pad with mapping `standard` | `generic-gamepad` | as above | the page's plain shape | this model | the id this draft offers for C3's source |

Measured on a desktop on 30 December 2026, in a copy of this directory
staged outside the repository: headless Chromium 158.0.8127.88 with
SwiftShader Vulkan, `api=webgl2`, the page-script stand-ins. No browser
input code ran, and nothing ran on a headset.

- On the page, `fake=<device>:full:touches&models=profiles`, one 16 s
  pass each. The observer's `models` entry was
  `{kind: "pad", drawn: true, from: "own", key: <family>}` for every
  device, the same as without the parameter; no page error, no console
  message.

  | Stand-in | Profile drawn | Nodes the profile names | Seen away from rest | Touch points shown |
  |---|---|---|---|---|
  | `ds4-bt` | `sony-dualshock-4` | 27 | 22 | 1 |
  | `dualsense-usb` | `sony-dualsense` | 27 | 22 | 1 |
  | `dualsense-bt` | `sony-dualsense` | 27 | 20 | 0 |
  | `edge-bt` | `sony-dualsense` (the list began with `sony-dualsense-edge`) | 27 | 20 | 0 |
  | `xbox-bt` | `microsoft-xbox` | 22 | 21 | 0 |
  | `xboxone-bt` | `microsoft-xbox` | 22 | 20 | 0 |
  | `steam-usb` | `valve-steam-controller-2026` | 38 | 25 | 2 |
  | none: a pad of an unknown vendor (below) | `generic-gamepad` | 21 | 21 | 0 |

  The nodes that stayed are controls the timeline does not press (the
  system button, the touchpad click, the Xbox One pad's share button,
  the Steam Controller's quick access and lower grips, which a page
  cannot see in the lab's layout), the touch of the DualSense over
  Bluetooth, which the stand-in does not have, the y axis of the Steam
  Controller's right pad, which its timeline never moves, and the two
  tilt nodes a touch surface has by convention and does not use.

  The last row has no `fake=` stand-in, because every stand-in has a
  vendor and product the page knows. The script that drove the browser
  put a pad behind `navigator.getGamepads()` instead: id
  `Some Pad (STANDARD GAMEPAD Vendor: 1234 Product: 5678)`, mapping
  `standard`, 17 buttons pressed one a second in index order, four axes
  turning, one 21 s pass. The page drew `generic-gamepad/none.glb`; the
  observer's entry was the same with `key: "unknown"`; no page error, no
  console message. The profile has no touch surface.
- In an emulated immersive session (IWER 2.10.0), `fake=sense:full:sony&models=profiles`:
  both hands drew `sony-psvr2-sense` (`left.glb`, `right.glb`), 7 nodes
  each, 6 seen away from rest (not the thumbstick click, which the
  stand-in does not press). With `fake=sense:full`, whose list is
  `oculus-touch`, and without the parameter, the page drew its
  primitives as before. In all three the emulator's own controllers were
  drawn as before, and the page's request for their profile file
  (`meta-quest-touch-plus/profile.json`, not among the staged sample
  assets) was answered 404, with and without the parameter.
- Without the parameter the page requested none of
  `pad-profiles.js`, the five three.js files or `profiles-own/`.
- Two more passes with the parameter: `steam-usb` with `api=webgpu`
  (SwiftShader) gave the same counts as with `webgl2`, and `ds4-bt` left
  running for 23 s drew the model again after the stand-in's unplug and
  return, with no error.
- With the parameter and a file of the staged tree withheld (`ds4-bt`,
  the request answered 404 by the driving script). Without
  `profilesList.json`: `status.profiles.state` read
  `missing: ./profiles-own/dist/profiles/profilesList.json: HTTP 404`,
  one error was recorded, and the pad was drawn from the page's
  primitives. With the list and without the pad's model file, or with
  that file cut to 3,000 bytes: three.js's factory threw
  `Asset ... missing or malformed.`, the text was in `status.errors`,
  and **the pad was not drawn**: the page does not fall back to its
  primitives for a single model, and the observer's entry said
  `drawn: false`. `stage.mjs` builds the tree afresh on every run, so a
  normal stage does not leave it so.

The passes above were made while this repository still held copies of
the upstream files. They have since been taken out and are fetched
(`locks/input-profiles.json`). Measured afterwards, the same day, in the
same way: the tree `stage.mjs` builds in
`pages/profiles-own/dist/profiles` is byte for byte the one it built
before (14 files, compared by SHA-256), and one pass each of `ds4-bt`
and `steam-usb` with the parameter gave the counts of the table again
(27, 22, 1 and 38, 25, 2), with no page error and no console message.
The page requested no file under `vendor/webxr-input-profiles`. The
other passes were not repeated.

`node --test` runs `profiles-own.test.mjs` with the rest: the profiles
against the upstream schemas, every model as binary glTF with every node
its profile names, the size limit, the generator's determinism, and the
upstream motion-controllers library building a `MotionController` from
each profile and moving the named nodes of a stand-in scene graph.

Twelve of that file's eighteen tests use the fetched upstream files and
read them from `build/cache`. `node stage.mjs` puts them there with
everything else; to prepare the tests without staging the site, fetch
only the sixteen files of that lock (46,218 bytes):

```sh
node stage.mjs --fetch input-profiles
```

Until one of the two has run, each of the twelve is skipped with one
line that names this command, and `node --test` ends with `skipped 12`
and no failure. The six that always run include one on the lock itself:
every entry pinned by commit or version, size and SHA-256, each
package's licence file among them, and no file that git has or would
add under this directory with the bytes or the name of a pinned one.
One of the twelve looks for a pinned file with changes under another
name. The directory's README lists both groups.

Measured on 30 December 2026. In this directory as the repository has
it, where the cache did not hold the sixteen files: `node --test` gave
87 tests, 75 passed, 12 skipped, none failed. In a copy of the directory
outside the repository, after `node stage.mjs --fetch input-profiles`
there (16 files, each with the pinned SHA-256): 87 passed, none skipped.

## Stage and check on a desktop

Node.js 22.4 or later. The smoke run needs Playwright with Chromium and
a copy of [IWER](https://github.com/meta-quest/immersive-web-emulation-runtime)
2.10 (`npm install iwer@2.10.0` somewhere outside this tree).

```sh
node stage.mjs
node --test
PACIFIC_IWER=/path/to/iwer/build/iwer.min.js node smoke.mjs 'pages/playcanvas-vat.html?api=webgpu' 10
```

`stage.mjs` builds `build/site`, 90.3 MiB in 242 pinned files including the
heavier `load=mid` and `load=high` assets (measured: `node stage.mjs`),
and builds the tree of `pages/profiles-own` into it (14 files, 0.47 MB).
That directory is also copied as it is with the other page files, tools
and source models included: 0.5 MB that no page fetches. Sixteen of the
pinned files are those of `locks/input-profiles.json`: fifteen upstream
input-profile files and the text of the licence that one of their
licence files only names. They are staged under
`vendor/webxr-input-profiles` with each package's licence file beside
its files; no page fetches those either (`pages/profiles-own/NOTICE.md`).
The `low` pages download 9 to 20 MB each.
`node --test` needs no staged site. Twelve of its tests need the sixteen
files of that lock in `build/cache`, which `node stage.mjs` or
`node stage.mjs --fetch input-profiles` puts there (previous section).
`smoke.mjs` enters an emulated session with the scripted controller and
fails unless XR frames were drawn, the scene acted on `select`, and
nothing was requested off-site. `PACIFIC_INPUT='{"hands":true,"controllers":2,"head":"6dof"}'`
sets the scripted input for a smoke run; the output's `seen` is what the
observer counted.

### Immersive Web samples

Ten pages of the Immersive Web samples are staged under
`build/site/vendor/webxr-samples/6d548461/` with the 61 files they load:
71 pinned files and 11.6 MiB, out of the archive's 322 files and 170 MiB.
With the 33 pinned dependency files the staged tree is 36 MB on disk
(measured: `du -sm build/site/vendor/webxr-samples`). The dependencies
include the input-profile registry entries the samples can ask for,
`oculus-touch` and `generic-trigger-squeeze-thumbstick` among them.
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
| `input-selection` | WebGL2 | target rays and select, `local-floor` required; a controller model from the staged registry | `3dof+controllers`, `6dof+controllers`, `6dof+sense` |
| `immersive-hands` | WebGL2 | hand joints through `fillPoses` | `3dof+hands`, `6dof+hands` |
| `controller-state` | WebGL2 | gamepad buttons and axes | `3dof+controllers`, `6dof+controllers`, `3dof+sense`, `6dof+sense` |
| `webgpu/immersive-vr-session` | WebGPU | `XRGPUBinding` projection layer | `3dof`, `6dof` |
| `webgpu/input-selection` | WebGPU | input on WebGPU | `3dof+controllers`, `6dof+controllers`, `6dof+sense` |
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
3DoF and 6DoF, with and without hands, with and without controllers. On
some pages it adds PS VR2 Sense controllers in place of the Touch ones
and game pads, before the session and inside it.

**None of the Sense and game pad states has run on a headset.** The
Sense states need the runtime's scripted devices with the Sense bit
([SIM.md](../../../platform/pacific/monado/service/SIM.md)), which has
passed a host check only. The game pad states need two things on the
headset that this directory does not provide: the pad player
([`input/padsim`](../../../input/padsim/README.md)) and the hook in the
lab image that starts it as root with the uhid and uinput descriptors it
needs ([`PADS.md`](../../../platform/pacific/linux44/PADS.md); checked
under an emulator, not on a headset). Without them the
trainer records every game pad state as `not run` with the reason, and
the rest of the plan runs as before.

```sh
node stage.mjs
node train.mjs --plan matrix --dump --pull out/profraw
```

It loads a page once, enters one immersive session and steps the input
state inside it. A state of the first eight lasts for a number of XR
frames drawn, 600 by default (`--frames`), not for a time, so a slow
instrumented build trains the same frame mix as a fast one. A state with
a Sense or a game pad lasts for a time, because what it plays is a
script with a clock of its own (below).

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

So the plan needs 17 page loads today and 23 when every engine page runs
with multiview (measured: `node train.mjs --plan matrix --budget`,
`pageLoads`). A sample page is one cell with the states it names in
`workloads.json`, and so is the test page `pad-models-webgl2`. Multiview counts only when the page says so and the
observer saw the calls: a `texture-array` projection layer with
`framebufferTextureMultiviewOVR` calls on WebGL, a pipeline with a view
count on WebGPU. A session whose API differs from the one asked for is an
error.

**States.** A state name is `3dof` or `6dof` and any of these, joined
with `+`:

| Token | The state has | Asked of |
| --- | --- | --- |
| `+hands` | both hands tracked | the runtime's mode, 4 |
| `+controllers` | held Touch controllers: the right one in 3DoF, as the Oculus Go has one controller; a pair in 6DoF | the runtime's mode, 2, and 8 for the one |
| `+sense` | the same number of held controllers, as PS VR2 Sense controllers. It stands in place of `+controllers`; a name with both is refused | the runtime's mode, 2 and 16 |
| `+ds4`, `+dualsense`, `+dualsenseusb`, `+edge`, `+xbox`, `+xboxone`, `+xboxusb`, `+steam` | one game pad that plays a scripted timeline. One pad to a state; a name with two is refused | the pad player's mode |
| `+xrpad` | a gamepad in the runtime's gamepad role | the runtime's mode, 128 |

The trainer writes a name in one order whatever order it was given in:
head, `+hands`, `+sense` or `+controllers`, the pad, `+xrpad`. A token
written twice, an unknown token or a name without a head is refused with
"no input state" before anything runs, on the command line and in a
`state` step of an external description alike (`node --test`, "input
states: a Sense in place of the held controllers, one game pad, the
runtime's gamepad").

The eight states every engine page runs change one thing at a time:
`3dof`, `3dof+controllers`, `3dof+hands+controllers`, `3dof+hands`,
`6dof+hands`, `6dof+hands+controllers`, `6dof+controllers`, `6dof`.
`--states a,b` narrows the run: a page with a list of its own in
`workloads.json` runs those of its states that are named, in its own
order; any other page runs the states as given.

The Sense and game pad states are not run on every page. The browser's
gamepad code does not depend on the engine, so the plan samples them
(`workloads.json`: a page's `states` are run in its session in the order
given, and may repeat; its `inlineStates` are run on the visible page
before the session):

| Page | Before the session | In the session, after the page's other states |
| --- | --- | --- |
| `pad-models-webgl2` | each of the eight pads once, on `3dof` | `6dof+sense`, `6dof+xbox`, `6dof+sense`, `6dof`, `6dof+sense`, `6dof+hands+sense+xbox` |
| `playcanvas-webgl2`, `playcanvas-webgpu` | `3dof+dualsense`, `3dof+xbox`: the one engine page that reads the Gamepad API itself | |
| `babylon-webgl2`, `three-radiance-webgl2` | | `6dof+sense`, `6dof`, `6dof+sense`: a pair that comes, goes and comes back |
| `sample-controller-state` | | `3dof+sense`, `6dof+sense` |
| `sample-input-selection`, `sample-webgpu-input-selection` | | `6dof+sense` |

`+xrpad` is in no plan: the browser at the pin makes no input source of a
gamepad in the runtime's gamepad role, so the state can be asked for
(`--states 6dof+xrpad`) and records `no-gamepad-source` until a browser
change gives it one. Such a source is taken to be one in no hand
(`handedness` `none`), without an `XRHand` and with buttons. The observer
counts it among the controllers, as it does every source with a gamepad
and no hand; in a state with `+xrpad` the trainer takes one such source
out of that number before holding it to the state's, so the state counts
and the gap leaves the record (`node --test`, "a state counts only when
the frames show it"; run against stand-in windows only, no browser makes
this source today).

**Game pads.** A pad token names a device of the pad player:

| Token | Pad player's device | Ids | What a page is expected to see |
| --- | --- | --- | --- |
| `+ds4` | `ds4-bt` | 054c:05c4 | `standard`, 17 buttons, 4 axes |
| `+dualsense` | `dualsense-bt` | 054c:0ce6 | `standard`, 17 buttons, 4 axes |
| `+dualsenseusb` | `dualsense-usb` | 054c:0ce6 | `standard`, 17 buttons, 4 axes |
| `+edge` | `edge-bt` | 054c:0df2 | `standard`, 17 buttons, 4 axes |
| `+xbox` | `xbox-bt` | 045e:0b13 | `standard`, 18 buttons (Share at 17), 4 axes |
| `+xboxone` | `xboxone-bt` | 045e:02fd | `standard`, 16 or 17 buttons, 4 axes |
| `+xboxusb` | `xbox-usb` | 045e:0b12 | `standard`, 16 or 17 buttons, 4 axes |
| `+steam` | `steam-usb` | 28de:1302 | mapping `""`, 19 buttons, 10 axes: a prediction |

The last column is read from Chromium's Android gamepad mappings at the
pin, as the stand-in file states them; no device has confirmed it. The
Steam Controller's and the Xbox One S pad's layouts are predictions. The
trainer therefore demands the Sony and Xbox layouts and only records how
the Steam Controller's differs (`recorded.notAsPredicted`).

**Windows.** What a state lasts for, and on which clock:

| State | Where | Lasts | The pad plays |
| --- | --- | --- | --- |
| one of the first eight, or with `+xrpad` | session | 600 XR frames (`--frames`) | |
| with `+sense` | session | 12 s (`senseWindowMs`), with at least 60 XR frames (`senseFrames`) | |
| with a pad | the page before the session | 22 s (`padWindowMs`) on the page's own frame clock | `full`: 20 s of every control, with a disconnect at 17 s and a connect at 19 s |
| with a pad | session | 8 s (`axesWindowMs`) | `axes`: the right stick and the triggers, a disconnect at 5 s, no button |
| with `+sense` and a pad | session | the longer of the two, 12 s | `axes` |

Each control of the Sense script in the runtime has its own period, the
longest 10 s with a press of 1.5 s, and none starts when a mode is
written; so a window of 12 s holds a whole press of every control
wherever it opens, at any frame rate (read: SIM.md, "What a session
sees" and "The PS VR2 Sense script").

The pad's `full` timeline presses buttons that Android turns into keys,
Back among them, and Back ends an immersive session; so inside a session
the pad plays `axes`, which presses nothing. `--pads-in-session full`
plays the whole timeline there, for a browser that keeps pad buttons
from becoming keys. `--pad-options sys,click,realname,hz=125` passes the
pad player's options on. The list is held to the pad player's own rule
before anything runs: those four options separated by commas, no empty
item, `hz` from 1 to 1000, and a mode line of at most 127 bytes for the
longest device name, which leaves the options 108 (read: the pad
player's note, "Steering"; `node --test`, "device commands: {held} and
{xrpad} for the runtime's mode, {pad} for the pad player, and what a
line may not carry"). A pad state before the session has no XR frame at
all: it counts by the observer's own frame loop on the page (`clock`
`raf`, `ticks`).

After each switch inside a session the trainer waits up to 5 s for the
page to show the state, then opens the window. A state the device cannot
enter costs the 5 s, not the window, and is recorded with the reason.
`--state-timeout` (120 s) bounds a state counted in frames that draws too
slowly; a timed window is not stretched.

A pad window runs in this order, so that the connect, the first press and
the first stick circle fall inside it: the runtime's mode and its settle,
as for any state; pad mode `off`, and a wait until the pad player's log
shows it, which is when the pad of the state before is gone from the
kernel; 0.5 s more (`padOffMs`); arm the observer and restart its window;
the pad's mode, which is time 0 of its timeline; the window; read the
observer; read the pad player's log, which the next mode would truncate;
`off`; disarm. Whatever ends a window early, the last two still happen.

**What a state has to show.** A state counts only if the observer's
window for it shows what was asked. For every state in a session: the
state's number of controllers (none, one or two), hand sources present
with at least 25 joint poses read by the page in a frame, or no hands,
and a head that moved at least 0.05 m (6DoF) or less than that (3DoF).
Then, by kind (`node --test`, the tests named "what a ... state has to
show"):

- **A pad on the page before the session.** The pad player's log is for
  this mode, refused nothing, wrote without error, and has connect,
  disconnect, connect with the ids asked for. The page saw exactly one
  pad with those ids, with the mapping and the button and axis counts of
  the table above. Axes 0 to 3 moved; buttons 0 to 15 were seen pressed
  (16 as well with the option `sys`, 17 on `xbox-bt`); buttons 6 and 7,
  the triggers, were seen between 0 and 1. The page got two
  `gamepadconnected` events and one `gamepaddisconnected`. On the test
  page, a model of the pad's family was drawn.
- **A pad inside a session.** The log shows connect and disconnect, and
  the session is still there at the end. What the Gamepad API did inside
  the session is written down and not demanded: `recorded.inSession` and
  `recorded.keys`. The browser at the pin is not expected to give a page
  live pad data in an immersive session, so `stale` or `absent` there is
  a named gap, not a failure; so is a window in which the observer had no
  XR frame while it was armed and so did not look
  (`not-observed-in-session`). `--pads-live` demands it instead, for a
  browser changed to keep pads live: `live`, no key events, the pad seen,
  and the axes and triggers of the timeline moved. `axes` presses no
  button, and a browser shows pads to a page only after a button press
  on one (read: the pad player's note), so a page that was shown no pad
  before its session may report `absent` for that reason alone.
- **A Sense.** One source for each held controller, with the handedness
  the state implies and `oculus-touch` first in its profiles
  (`senseProfile` in `workloads.json`, for a browser that reports
  another). On each: trigger, squeeze and both face buttons seen pressed
  (buttons 0, 1, 4 and 5) and the thumbstick moved (axes 2 and 3). The
  scripted Touch presses one face button and never the other, which is
  how a Touch pair left in place of a Sense pair fails this check with
  the same profile. The grip moved more than 0.02 m, in 3DoF as well:
  the script waves a controller 0.05 m each way about its place in front
  of the viewer (read: `pacific_sim.cpp:140-148` of the runtime's
  variant; the runtime's host check measured the grip in 6DoF only). At
  least 60 XR frames in the window. A model: drawn, on the test page; the source's
  profile fetched from the staged registry at some time in this page
  load, on the Babylon page and the two `input-selection` samples
  (`"models"` in `workloads.json`); not asked elsewhere.
- **A pair that comes and goes.** When a state differs from the one
  before it only in having or not having held controllers, and that one
  counted, the page must have had `inputsourceschange` events that added
  or removed that many sources since the switch. The sources of the
  events are counted whatever profiles they carried at that moment (the
  browser may hold the profile list of the source before for a frame);
  the profiles of the sources that stayed are checked in the window.
  States with hands are left out: their sources change in the same
  events.

What this stack is known to lack is written into the record by name,
under `gaps`, and held against no state: `no-vibrator` (the pad has no
`vibrationActuator`), `no-touch-api`, `no-sensor-api` (no attribute for
touch contacts or motion on a pad), `stale-in-session`,
`absent-in-session` or `not-observed-in-session` (the observer did not
look), `no-source-haptics`, `no-pose-velocity`,
`no-grip-pose` (the page asked for no grip pose), `no-gamepad-source`. A
gap leaves the list when a build closes it. Each of them names something
a browser or kernel change can supply; none is a statement that it cannot
be done.

**Device control.** What switches the state is a back end chosen with
`--device`:

- `page-script` (default) sets `xr-input.js` inside the page. Every record
  of a run says in `device.trains` what that is worth: the engines' input
  code and the browser code they call are trained; **no browser C++ input
  code is trained**, because the sources, joints and head movement never
  pass through it. A Sense or a game pad of a state is then a stand-in of
  `pages/fixtures/virtual-pads.js`, which the trainer injects for a run
  that has such a state: page script as well, and no gamepad code of the
  browser or the kernel runs. It has no stand-in for `+xrpad`.
- `command` runs a host command for each state and switches the page
  script off (no scripted sources, real ones passed through). Placeholders
  of `--device-command`: `{state}`, `{dof}` (3 or 6), `{hands}` (0 or 1),
  `{controllers}` (0, 1 or 2), `{held}` (16 when the held controllers are
  Sense controllers, else 0), `{xrpad}` (128 or 0), `{serial}`,
  `{package}`. `sh` runs the line on the host, so `$(( ))` arithmetic over
  the placeholders is worked out there. `--device-settle-ms` waits after
  it.
- `command` takes two more lines for the game pads, always together:
  `--pad-command`, run with `{pad}` set to `off` or to
  `<device>:<timeline>[:<options>]`, and `--pad-log-command`, which prints
  the pad player's log. `{pad}` is refused unless it is made of the
  characters `a-z 0-9 : , . = -` only, so it carries one pad and nothing a
  shell would act on (`node --test`, "device commands: {held} and {xrpad}
  for the runtime's mode, {pad} for the pad player, and what a line may
  not carry").
- `sim-file` and `sim-property` are short for `command` with the lines
  below: the mode command of that source and both pad commands.

A state the back end cannot ask for is recorded as `not run` with the
reason and costs nothing: a Sense state with a `--device-command` that
has no `{held}` term, `+xrpad` with one that has no `{xrpad}` term, a pad
state without `--pad-command`, and every pad state when the pad player
does not answer. The trainer asks once, before the first page: it writes
`off` and looks for the player's own line about it in the log, reading
the log every 0.2 s for up to 3 s as it does after every `off`, since a
player that still holds pads from an earlier run removes them first
(`padPlayer` in the output). A player that has stopped since it last read
`off` leaves the same log as a running one; its pad states then fail one
by one on a log that is for the mode `off`.

**The two mode files.** Two programs on the headset are steered, each by
one file in `/data/local/tmp/apptest`, each written beside and renamed
over so that the reader never sees half a line. The pad player also
writes a log there:

| File | Read by | Holds | Written by |
| --- | --- | --- | --- |
| `sim-mode` | the runtime's scripted devices, [`PACIFIC_SIM`](../../../platform/pacific/monado/service/SIM.md): a Monado service build that presents a moving head position, held controllers, hands and a gamepad | one decimal number from 0 to 1023 | `--device-command` (or the property `debug.pacific.sim` holds the number instead) |
| `pad-mode` | the pad player, [`input/padsim`](../../../input/padsim/README.md): kernel devices for game pads, made through uhid and uinput | one line: `off`, or `<device>[:<timeline>[:<option>,...]]` | `--pad-command` |
| `pad-log` | written by the pad player, started again at every mode it reads | lines `<ms> <slot> <device> <event> <fields>` | read by `--pad-log-command` |

The runtime's mode is a sum:

| Add | For |
| --- | --- |
| 1 | 6DoF |
| 2 | held controllers |
| 4 | hands |
| 8 | with 2: the right controller alone |
| 16 | with 2: the controllers are PS VR2 Sense controllers, not Touch ones |
| 32, 64 | kept for further kinds of controller; the trainer never sets them |
| 128 | the gamepad in the runtime's gamepad role |
| 256, 512 | no meaning; taken and ignored |

(read: SIM.md, "The mode and its two sources".) The runtime takes the
number from the property `debug.pacific.sim` or from the mode file, and
there is one command for each. The arithmetic is the same in both:

```
$(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) + {held}*({controllers}>0) + {xrpad} ))
```

A command without the last two terms still works for the first eight
states and gives them the same numbers; the trainer then records a Sense
or `+xrpad` state as `not run`.

The pad commands are the same whichever source the runtime's mode has:

```
--pad-command 'adb -s {serial} shell "echo {pad} > /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode"'
--pad-log-command 'adb -s {serial} shell /system/bin/toybox cat /data/local/tmp/apptest/pad-log'
```

They need the pad player running on the headset, which needs the lab
image's hook for it; see the note at the top of this section. They also
need the directory `/data/local/tmp/apptest`, which the first line of the
mode file block below makes; in a property run make it with that line if
nothing else has. None of these lines has been run on the guest.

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
  --device-command 'adb -s {serial} shell /system/bin/toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) + {held}*({controllers}>0) + {xrpad} ))' \
  --pad-command 'adb -s {serial} shell "echo {pad} > /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode"' \
  --pad-log-command 'adb -s {serial} shell /system/bin/toybox cat /data/local/tmp/apptest/pad-log'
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
  --device-command 'adb -s {serial} shell "echo $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) + {held}*({controllers}>0) + {xrpad} )) > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode"' \
  --pad-command 'adb -s {serial} shell "echo {pad} > /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode"' \
  --pad-log-command 'adb -s {serial} shell /system/bin/toybox cat /data/local/tmp/apptest/pad-log'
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
`node train.mjs --plan matrix --device sim-property` and `--device
sim-file` give the same three lines without typing them.

- The property block removes a mode file left from an earlier run first.
  With that file in place the runtime would follow the file, and every
  `setprop` of the run would succeed and change nothing.
- The pad player is not started or stopped by these blocks. The trainer
  leaves its mode at `off` after every pad state, also when a state fails
  or the run is stopped, and `off` removes every pad.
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
  `setprop`, `chmod`, `mv`, `rm`, `mkdir` or `cat` name. `setprop` and
  `getprop` are `toolbox` tools on Android 14; `chmod`, `mv`, `rm` and
  `mkdir` are `toybox` tools (read: AOSP `android-14.0.0_r50`,
  `system/core/toolbox/Android.bp:42, 44` and
  `external/toybox/Android.bp:91, 94, 111, 118`;
  `../../../platform/pacific/linux44/stage_framework.py:25-31`). `cat` is
  taken to be a `toybox` tool as well, as the pad player's note has it;
  that line of AOSP was not read here. The trainer's own lines name no
  other program on the headset (`node --test`, "device commands: every
  program the trainer runs on the headset is named by its full path").
- The pad command has the same shape as the file command: one argument
  after `shell`, the mode written to `pad-mode.new` and renamed over
  `pad-mode`. The pad player starts every timeline again when the file is
  a new one, also with the same text, which is why the trainer can ask
  for the same pad twice in a row.
- None of these lines has been run on the guest.
  [SIM.md](../../../platform/pacific/monado/service/SIM.md#operator-commands)
  has the ownership and modes the file needs, where each line can run,
  and what the runtime logs.

Whoever can write that file or set that property drives every session on
a simulator build: the `adb` shell, and for the property also system apps
and, on the lab image, which boots with SELinux permissive, any process.
Keep the build on the lab image and off any headset a person uses
([SIM.md](../../../platform/pacific/monado/service/SIM.md)).

| State | `{dof}` | `{controllers}` | `{hands}` | `{held}` | `{xrpad}` | Value set | `{pad}` |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `3dof` | 3 | 0 | 0 | 0 | 0 | 0 | |
| `3dof+controllers` | 3 | 1 | 0 | 0 | 0 | 10 | |
| `3dof+hands+controllers` | 3 | 1 | 1 | 0 | 0 | 14 | |
| `3dof+hands` | 3 | 0 | 1 | 0 | 0 | 4 | |
| `6dof+hands` | 6 | 0 | 1 | 0 | 0 | 5 | |
| `6dof+hands+controllers` | 6 | 2 | 1 | 0 | 0 | 7 | |
| `6dof+controllers` | 6 | 2 | 0 | 0 | 0 | 3 | |
| `6dof` | 6 | 0 | 0 | 0 | 0 | 1 | |
| `3dof+sense` | 3 | 1 | 0 | 16 | 0 | 26 | |
| `3dof+hands+sense` | 3 | 1 | 1 | 16 | 0 | 30 | |
| `6dof+sense` | 6 | 2 | 0 | 16 | 0 | 19 | |
| `6dof+hands+sense` | 6 | 2 | 1 | 16 | 0 | 23 | |
| `6dof+xrpad` | 6 | 0 | 0 | 0 | 128 | 129 | |
| `6dof+sense+xrpad` | 6 | 2 | 0 | 16 | 128 | 147 | |
| `3dof+ds4`, before the session | 3 | 0 | 0 | 0 | 0 | 0 | `ds4-bt:full` |
| `6dof+xbox` | 6 | 0 | 0 | 0 | 0 | 1 | `xbox-bt:axes` |
| `6dof+hands+sense+xbox` | 6 | 2 | 1 | 16 | 0 | 23 | `xbox-bt:axes` |

A pad does not change the runtime's number, and a Sense pair taken away
and put back is 19, 1, 19, as SIM.md has it.

(measured: `node --test`, "the property command sets the runtime
simulator's property for every state" and "the file command hands the
device one command with the host's sum in it, and that command leaves the
mode file". Both run the line through `sh` as the trainer does, with an
`adb` that prints its arguments. The second also runs the device's half
on the host, with the host's `chmod` and `mv` in place of toybox's and a
scratch directory in place of the guest's, and finds the value, a
newline, mode 644 and no `.new` file left. "device commands: the pad
command leaves the pad player's mode file, and the log command reads its
log" does the same for `pad-mode` with every device name. No line was
run against a headset, the runtime or the pad player.)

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

A `+sense` state follows the same rule: the right Sense alone in 3DoF, a
pair in 6DoF.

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
session trained), `states` (for each: `wanted`, `window`, `frames` drawn,
`seconds`, `counted`, the observer's window as `seen`, and `reason` when
not counted), `processes`, and `fellBack`, `notValid` or `error`. A state
run before the session has `phase: "inline"` and `ticks`, the page's own
frames, with `frames` 0. A state with a pad has `pad`: the `mode` asked
for, whether the observer was `armed`, what the command `said`, and the
pad player's `log` as read (at most 200 lines; `logError` when it could
not be read). `gaps` are the named gaps above, and `recorded` is what
was written down without being demanded: the pad as the page read it,
`padLog` in numbers, `inSession`, `keys`, `haptics`, the Sense sources,
`sourceChanges`, `notAsPredicted`. A state under `page-script` with a
stand-in says so in `standIn`. Marks of a state that a page runs more
than once are numbered: `6dof+sense`, `6dof+sense #2`. A window's
`headY` is the height of its first viewer pose in the page's reference
space, in metres. A 3DoF head should be near 0 in `local` and near eye
height in `local-floor`. On a Linux host the ordinary head driver gave
-1.6 in `LOCAL` and 0 in `LOCAL_FLOOR` (`../../../platform/pacific/monado/service/SIM.md`);
the headset has not been checked. A last line
lists per cell what counted. `--strict` makes any state that did not
count fail the run; without it only errors do. A state recorded as `not
run` did not count, so `--strict` fails a run whose pad states had no
pad player.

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

Measured on desktop Chromium 158 with these flags: the 17 loads of the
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

Counted frames: 6 engine pages x 8 states + 20 sample states + 3 plain
`6dof` states that stand between two Sense states = 71 states, x 600
frames = 42,600 frames. Timed windows: 10 pad states before a session at
22 s, one pad state in a session at 8 s and 12 states with a Sense at
12 s = 372 s at any frame rate (measured: `--budget`, `countedFrames` and
`timedWindows`, whose `windows` is all 23 of them and whose `inline` is
the 10 before a session).

| Frame rate held | Counted frames | With the timed windows |
| --- | --- | --- |
| 72 Hz | 592 s | 964 s (16.1 min) |
| 60 Hz | 710 s | 1,082 s (18.0 min) |
| 30 Hz | 1,420 s | 1,792 s (29.9 min) |
| 10 Hz | 4,260 s | 4,632 s (77 min) |

The same plan without its Sense and pad states is 41,400 frames, 575 s at
72 Hz (`budget.before`): the 68 states of the plan as it was, and the
one plain `6dof` state of the test page.

Add 17 page loads, up to 5 s for each state that cannot be entered, and
for each pad state the host commands around it (two writes of `off`, each
followed by a wait of at most 3 s for the pad player's log to show it,
the mode, the log read and 0.5 s). The frame rate of the instrumented
build on the headset is not tested, so which row applies is not known.
`budget.worstCaseSeconds` is 24,903 s (6.9 h): every load, settle, state
and host command running to its limit. With `--device sim-file` or
`sim-property` it is 24,941 s: the check of the pad player before the
first page is one write of `off` at up to 30 s and the wait for its line
at up to 8 s (`budget.padPlayerCheck`; measured:
`--plan matrix --device sim-file --budget`). Size a watchdog from it, or
lower `--state-timeout`.

A pad state before the session depends on the page's own frame rate in
one way: the observer reads the pad once per frame of the page, and the
timeline holds each button for 150 ms. A page that draws fewer than about
seven frames a second there can miss presses, and the state then fails
naming the buttons; `ticks` in the record is the number of frames it had.

### Which cells are valid today

"Emulation" is the desktop run of 29 December 2026 (measured): headless
Chromium 158 started with `--remote-debugging-port`, SwiftShader Vulkan and
the three disabled features above, IWER 2.10.0, then
`PACIFIC_DEVTOOLS=http://127.0.0.1:9333 PACIFIC_IWER=.../iwer.min.js node train.mjs --plan matrix --frames 60`.
It took 490 s for 16 loads, counted 11 of them, and exited with code 1
because of the five samples that could not start. The same command was
run again on that day with the Sense and game pad states in the plan, on
port 9347 (measured): 1,069 s for 17 loads, 12 of them counted, one
renderer process and one GPU process throughout, and exit code 1 for the
same five samples. The table is that second run. A third run of that
day, with the trainer as it is here and on port 9351 (measured): 1,000 s
for the same 17 loads, 12 of them counted, one renderer process and one
GPU process, exit code 1 for the same five samples, and every state of
the 12 counted pages counted. Under emulation the
Sense controllers and the game pads are the page-script stand-ins, so
the run checks the trainer, the observer and the pages, and no input
code of the browser or the kernel. Nothing in the table is a headset
result.

| Cell | Emulation | What the cell needs |
| --- | --- | --- |
| Babylon.js / WebGL2 / no multiview | counted, 11 of 11 states: the eight, then a Sense pair put in, taken out and put in again, with the Touch profile fetched from the staged registry | |
| Babylon.js / WebGPU / no multiview | counted, 8 of 8 states | on the headset: Chromium's `XRGPUBinding` |
| three.js / WebGL2 / no multiview | counted, 11 of 11 states, the Sense pair as on Babylon. The test page `pad-models-webgl2` is in this cell too: 8 of 8 pads counted before the session, each with its model drawn, and 6 of 6 states in the session | |
| three.js / WebGPU / no multiview | counted, 8 of 8 states | on the headset: Chromium's `XRGPUBinding` |
| PlayCanvas / WebGL2 / no multiview | counted, 8 of 8 states, and `3dof+dualsense` before the session | |
| PlayCanvas / WebGPU / no multiview | counted, 8 of 8 states. `3dof+xbox` before the session did not count: on the software GPU the page drew 116 frames in the 22 s, about five a second, and the observer missed five of the presses (buttons 0, 2, 3, 5 and 17). In the third run the page drew 195 frames in the 22 s and the state counted | on the headset: Chromium's `XRGPUBinding`. For the pad state: a page that draws about seven frames a second or more before the session |
| Babylon.js / WebGL2 / multiview | fell back: the emulator has no `XRWebGLBinding.createProjectionLayer` | a browser that offers `OVR_multiview2` on the XR context and gives the session `layers`. The lab saw the extension only on the ANGLE-Vulkan route (read: `../samples/MULTIVIEW.md`, runs 241 and 266). The engine path exists. Not tested |
| three.js / WebGL2 / multiview | fell back, same reason | the same. The engine path exists (read: `three.webgpu.js:21714`). Not tested |
| PlayCanvas / WebGL2 / multiview | fell back: the engine draws one view per pass | an engine build that uses `OVR_multiview2`, and the browser as above |
| Babylon.js / WebGPU / multiview | fell back: Babylon 9.40.0 turns it off on WebGPU | an engine branch with two-view pipelines, and a browser whose WebGPU XR binding takes them (`../view-instancing`) |
| three.js / WebGPU / multiview | fell back: r188 turns it off on WebGPU | the same |
| PlayCanvas / WebGPU / multiview | fell back: one view per pass | the same |
| Samples / WebGL2 / no multiview | `immersive-vr-session`, `immersive-hands` counted. `input-selection`, `controller-state`, `room-scale`, `teleportation` did not start, so their Sense states did not run either | the four hold an inline session while asking for the immersive one, which the emulator refuses ("An active XRSession already exists"). A browser with a real runtime allows it. Not tested |
| Samples / WebGPU / no multiview | all three pages counted; `webgpu/input-selection` 3 of 3 states, `6dof+sense` with the Touch profile fetched from the staged registry | on the headset: Chromium's `XRGPUBinding` |
| Samples / WebGL2 / multiview | `proj-multiview` did not start, for the inline-session reason | as the engine WebGL2 multiview cells. Without the extension the page keeps its button disabled and the cell is recorded as `notValid`, not as an error |
| Samples / WebGPU / multiview | no page in the plan | a sample that draws two views in one WebGPU pass. The lab's view-instancing sample patch (`../chromium-build/series.json`, `view-instancing-sample`) is the candidate; it is served by the samples harness, not staged here |

The runtime simulator does not change which cells are valid: a cell is
engine, graphics API and multiview, and the table above stands with it or
without it. It changes what the input states inside a cell train, and it
has run nowhere but on a Linux host. The pad player has run nowhere but
under an emulator of its own (its note says where):

| Input states | `page-script` | `command` with the runtime simulator |
| --- | --- | --- |
| Head, 3DoF and 6DoF | The viewer pose is asked for in an offset reference space. Emulation: counted. Trains the browser's offset-space arithmetic, not tracking | The runtime moves the head ±0.15 m and sets the tracked bit; the browser's own pose code and `emulatedPosition` carry it. Runtime side measured on the host. Browser side read. Headset: not tested |
| Controllers: one in 3DoF, two in 6DoF | Scripted `oculus-go` sources inside the page. Emulation: counted. No browser C++ input code | The runtime presents `oculus/touch_controller` devices; the browser reports `oculus-touch` sources through its OpenXR action code. Runtime side measured on the host. Browser side read. Headset: not tested |
| Hands | Scripted sources with 25 joints, only in a session granted `hand-tracking`. Emulation: counted | The runtime's hand trackers and `ext/hand_interaction_ext`; the browser's hand tracker and `XRHand`. Needs the `hand-tracking` permission, which the trainer now grants. Runtime side measured on the host. Browser side read. Headset: not tested |
| Hands and controllers together | Separate controller and hand sources | One source per hand: the controller's profiles with an `XRHand`. In 3DoF the left source is a bare hand. Runtime side measured on the host. Browser side read. Headset: not tested |
| PS VR2 Sense controllers: one in 3DoF, two in 6DoF | Stand-in sources of `pages/fixtures/virtual-pads.js` with the profiles `oculus-touch`, `generic-trigger-squeeze-thumbstick`, six buttons used and a thumbstick. Emulation: counted. No browser C++ input code | The runtime presents `mndx/pssense_controller_mndx` devices; Chromium binds no profile for them and is expected to report them as `oculus-touch` sources, as the runtime's note works out. Runtime side measured on the host. Browser side read and inferred. Headset: not tested |
| A game pad on the page before the session | A stand-in pad behind `navigator.getGamepads()`, with the ids, layout and timeline of the device. Emulation: counted. No gamepad provider, no mapping, no kernel driver | The pad player makes a kernel device through uhid or uinput; the kernel's HID driver, Android's input devices and the browser's gamepad provider and mapping carry it to the page. Needs the pad player and the lab image's hook on the headset. Headset: not tested. Nothing of this directory has run against the pad player |
| A game pad inside a session | The stand-in stays live in the emulator | The same devices. Whether the page still gets pad data in an immersive session is what the state records (`inSession`); the browser at the pin is not expected to give it. Headset: not tested |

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
allows. Not tested with the pad player, anywhere: any page of this
directory, the trainer's two pad commands, the wait for its `off` line,
and whether 0.5 s after that line is enough for the browser to have
dropped the pad of the state before. The first recording run should be
`--plan matrix --only three-radiance-webgl2 --frames 120` with the
command above, read state by state; the first run with pads `--plan
matrix --only pad-models-webgl2 --states 3dof+xbox,6dof+sense,6dof` in
the same way, with the pad player's log beside it.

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

More desktop runs of that day, all with stand-ins and none a headset
result (measured, with the trainer as it is here):

- The `command` back end, with a stand-in for `adb` that runs the
  device's half of each line on the host in a scratch directory:
  `node train.mjs --plan matrix --only pad-models-webgl2 --device sim-file
  --states 3dof+xbox,6dof,6dof+sense,6dof+xbox --frames 60`. With no pad
  log in the directory the trainer wrote `off`, read for the log 15 times
  over 3 s, printed `padPlayer` with `answers: false` and recorded both
  pad states as `not run: the pad player did not answer`. With a stand-in
  that answers each mode in the log, the check passed at its first read,
  and the pad state before the session ran through `off`, the wait for
  the log, the mode, the log read and `off`, and failed as it should,
  because no pad reached the page: `no pad 045e:0b13 seen`. The mode
  file got 0, 19, 1, 19, 1, 19 for the states in turn. No state can be
  entered this way: the emulator does not read the mode file.
- An external description with four state steps (`6dof+sense` for 12 s,
  `6dof`, `6dof+sense`, `6dof+xbox`) on the test page, under
  `page-script`: the four steps counted and the run passed with no
  `select` and no scripted pose.
- An external description with the steps `6dof+hands` and `6dof` on the
  three.js page, under `page-script`. Loaded without `hands=1`, so that
  the page asks for no `hand-tracking`: the trainer asked the browser
  for the hand-tracking permission (the desktop browser refuses that
  grant, and the record says so), the hands step was recorded as not
  entered with "the session was not granted hand-tracking", and the run
  failed. Loaded with `hands=1`: both steps counted and the run passed.
- The same stand-in for `adb` with a pad player that answers, and
  `SIGTERM` sent to the trainer 3 s into the pad window of `3dof+xbox`:
  exit code 2, the record marked as interrupted, and `off` left in the
  pad's mode file.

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
| `steps` | after the session starts, one of each per step: `wait` ms, `config` changes, one `press`, `eval` (a returned promise is awaited), `until` (an expression polled until true), or `state` (an input state of the matrix plan, below). `eval` and `until` take `timeoutMs`, 30000 by default |
| `models` | `"page"` if the app tells the observer what it drew (`__pacificXR.models([...])`), `"registry"` if it fetches the profile of an input source from a staged registry. A Sense or pad state step then has to find the model; without the field it is not asked |
| `probe` or `probeFile`, `status`, `check` | script injected with the controller (inline, or a file beside the description), an expression recorded at the end, and an expression that must be true for the run to count |

**State steps.** `{"state": "6dof+sense", "ms": 12000}` puts the app's
running session into an input state of the matrix plan and holds it to
the same check: the trainer switches the device with `--device` and its
commands exactly as in the matrix, waits up to 5 s for the state to
show, opens the window, and records the step under `states` with
`counted`, `reason`, `gaps` and `recorded`. `ms` (1,000 to 600,000) or
`frames` (30 to 36,000) sets the window; without either the state has
the window it has in the matrix. A state name the matrix would refuse is
refused when the file is read. The trainer injects the observer,
`pages/xr-status.js`, into the page of every external app, with a state
step or without, after the scripted input and the app's own probe; a
state step is judged by what it saw. For a description with a Sense or
pad step it also injects, under `page-script`, the stand-ins of
`pages/fixtures/virtual-pads.js` before the observer. A step with
`+hands` needs a session that was given `hand-tracking`: the app has to
ask for the feature when it starts its session, and the trainer grants
the site permission for the load when a step has `+hands` (as it does
for `hands=1` in the page's address or `hands` in `input`). A hands step
in a session without the feature is recorded as not entered, with "the
session was not granted hand-tracking" in its reason. Under `--device
command` an app with a state step starts with the page script in `mode:
'add'` and no scripted source, as the matrix does, unless its `input`
says otherwise (the record's `input0`). An app whose description has a
state step passes when the session drew frames, `check` is true and
every state step counted. The poses and the `select` of the page script
are then not asked for: under `--device command` it feeds neither, and a
state step that counted has held the page to the sources, joints and
head movement of its state. Without state steps the rule is as before. `--budget` counts
the steps, and the check of the pad player when a step has a pad and
there is a pad command.

```json
"steps": [
  {"state": "6dof+sense", "ms": 12000},
  {"state": "6dof"},
  {"state": "6dof+sense"},
  {"state": "6dof+xbox"}
]
```

An app that loads a controller model from an input-profile registry
needs the profiles of a Touch in its mirror for a Sense state:
`oculus-touch` and `generic-trigger-squeeze-thumbstick`. That is the
app's route table, kept with the app. None of this has run on a headset;
the step was run against stand-in objects only (`node --test`, "external
apps: a state step runs a window of the matrix inside the app's session,
with the observer injected").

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
* No Sense or game pad state has run on a headset, against the runtime's
  scripted devices or against the pad player. The trainer's commands for
  them were run on the host with stand-ins for `adb` and the guest's
  tools, and its checks against stand-in windows and against the
  page-script stand-ins under emulation. What a real pad's driver,
  Android's input devices and the browser's gamepad provider give a page
  is exactly what those states are there to show.
* The game pad states need the pad player on the headset and the lab
  image's hook that starts it
  ([`PADS.md`](../../../platform/pacific/linux44/PADS.md)). Neither has
  run on a headset.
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
