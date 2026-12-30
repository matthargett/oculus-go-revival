# Input profiles and models for the simulated controllers

Profiles and models for the five controller families the lab simulates,
written here, in the layout and the schema of the WebXR input profile
registry, [webxr-input-profiles](https://github.com/immersive-web/webxr-input-profiles),
as read at its commit `f4992299601614adbfefd398dc8e281556bb7444`
(2026-04-23):

```
packages/registry/profiles/<vendor>/<id>.json      what the registry package holds for a device
packages/assets/profiles/<id>/profile.json         what the asset package holds: {profileId, overrides}
packages/assets/profiles/<id>/<handedness>.glb     its model for each layout
tools/                                             the model generator, the build, a schema checker, the reader of the fetched upstream files
draft/gamepad.schema.change.json                   the one change the game pads need in the upstream gamepad schema, as data
NOTICE.md                                          what is fetched from upstream, from where, under which licence
```

No upstream file is kept here. The schemas, the three files of build
code and the library that the tools and the tests use are named in
`locks/input-profiles.json` of the workloads and fetched into
`build/cache`; see "Upstream files: fetched, not kept" below.

Nothing here is in the registry, and nothing was sent to it. One
profile, the PS VR2 Sense, fits the registry as it is. The other six
describe game pads, which neither WebXR document lets a browser report
as XR input sources today: they are a draft, in the form a proposal to
change that would need, and "What a change upstream would have to
touch" below names the lines.

Nothing here has run on a headset, with a real controller, or in a
browser that reports any of these ids. What ran is named where it is
said: the host tests, and a desktop run with page-script stand-ins.

## The profiles

| Device | Profile id | Fallbacks | Layouts and models | Gamepad mapping |
|---|---|---|---|---|
| PS VR2 Sense | `sony-psvr2-sense` | `generic-trigger-squeeze-thumbstick` | `left.glb` 39,320 bytes, `right.glb` 39,308 | `xr-standard` |
| any game pad | `generic-gamepad` | none | `none.glb` 51,640 | `standard` (draft) |
| DualShock 4 | `sony-dualshock-4` | `generic-gamepad` | `none.glb` 59,576 | `standard` (draft) |
| DualSense | `sony-dualsense` | `generic-gamepad` | `none.glb` 61,440 | `standard` (draft) |
| DualSense Edge | `sony-dualsense-edge` | `sony-dualsense`, `generic-gamepad` | no model of its own: a library takes the DualSense's | `standard` (draft) |
| Xbox One and Series pads | `microsoft-xbox` | `generic-gamepad` | `none.glb` 59,292 | `standard` (draft) |
| Steam Controller (2026) | `valve-steam-controller-2026` | `generic-gamepad` | `none.glb` 60,948 | `standard` (draft) |

Where each one can appear:

| Device | The lab's simulation alone | `pad-models.html` as it was | `pad-models.html?models=profiles` | With the Chromium changes C2 and C3 (not written) |
|---|---|---|---|---|
| PS VR2 Sense | Not at all. The runtime's script gives a Sense pair, and Chromium at the pin is predicted to report it as `oculus-touch`, `generic-trigger-squeeze-thumbstick` (read: `platform/pacific/monado/service/SIM.md`, "A Sense or the gamepad in Chromium"). No page is told that it is a Sense | The page's own primitive shape, chosen by the profile list | This model, for a source whose list names `sony-psvr2-sense`. Today only the page-script stand-in with its option `sony` gives such a list (run here on a desktop). A simulated Sense still says `oculus-touch` and is drawn as before | C2 makes Chromium's OpenXR backend report `sony-psvr2-sense` first. The test page then draws this model with the parameter. A page that uses the public registry still gets the model of the fallback until the profile is there |
| DualShock 4, DualSense, DualSense Edge, Xbox, Steam Controller | A Gamepad API entry with a real id. No browser gives a game pad a profile list, so no profile id appears anywhere | The page's own primitive shape, chosen by vendor and product in `Gamepad.id` | This model. The page makes the profile list itself, from vendor and product in `Gamepad.id` (`padProfiles()` in `../pad-shapes.js`), and hands the pad to the library as if it were an input source (run here on a desktop with the stand-ins) | C3 adds one input source for the runtime's gamepad role, with one generic profile and no device identity. `generic-gamepad` is the id this draft offers for it. A device-specific id needs the runtime to carry the pad's identity, which nothing here does |
| any other pad with mapping `standard` | as above | The page's plain shape for an unknown pad | The `generic-gamepad` model (run here on a desktop with a pad of an unknown vendor that the driving script made; no stand-in of the page has one) | as above |

C2 and C3 are the names the lab's plan gives two changes to Chromium.
Neither is written. C2 is the Sense's interaction profile in Chromium's
OpenXR backend: a profile type, its paths, two table rows that need the
runtime's `XR_MNDX_psvr2_interaction` extension, and a case in the
controller code. C3 is an experimental input source for the runtime's
`/user/gamepad` role, behind a feature flag that is off by default.

For C3 the test page needs a change that is not made here: a source
without a grip or target-ray pose is not drawn (`posed` stays false in
`../pad-models.js`). Placing it where the pads float is a few lines, and
waits for what C3 reports (`targetRayMode`, `handedness`); three.js's
factory, which the page uses, accepts a source only with
`targetRayMode` `tracked-pointer` (read:
`examples/jsm/webxr/XRControllerModelFactory.js` r188).

## PS VR2 Sense

An ordinary registry profile. Each hand is an `xr-standard` gamepad as
Chromium's OpenXR backend is predicted to build it for the runtime's
Sense (read in `SIM.md`, not run in a browser): six buttons, trigger,
squeeze, an empty place for the touchpad the controller does not have,
thumbstick, then square and triangle on the left, cross and circle on
the right; four axes, the last two the thumbstick. The buttons a page
never sees (create and PS on the left, options and PS on the right) are
in the profile as `reserved`, as the registry does for the menu button
of other controllers, and have no place in the gamepad.

The fallback list is the one generic profile whose layout is the first
four buttons and the four axes of this one, so a page that does not know
the id draws and reads a trigger, squeeze and thumbstick controller.
Upstream's `generic-trigger-squeeze-thumbstick` was read at the pinned
commit; it is not copied here.

`sony` is not among the vendor prefixes the registry's README reserves
(lines 50 to 61: google, hp, htc, magicleap, microsoft, oculus, samsung,
valve, pico, yvr). The build does not check the list; the README asks
for a prefix to be reserved first.

## Game pads: a draft

Both documents say a game pad is not an XR input source. WebXR Device
API: "Input mechanisms which are not explicitly associated with the XR
device, such as traditional gamepads, mice, or keyboards SHOULD NOT be
considered XR input sources." WebXR Gamepads Module: such mechanisms
"MUST NOT be considered XR input sources." (Read in two repositories,
each at its own commit: immersive-web/webxr `0662ded8`, `index.bs:1916`,
and immersive-web/webxr-gamepads-module `349590cc`, `index.bs:152`.)
The registry follows: its gamepad schema allows the mapping values `""`
and `"xr-standard"` and no other.

What a proposal to lift that would have to bring, this directory has in
the registry's own form:

- A mapping value, `"standard"`, for a gamepad that follows the Gamepad
  specification's standard layout: buttons 0 to 16 and axes 0 to 3 mean
  what they mean there.
- A generic profile, `generic-gamepad`, with one layout, `none`, and a
  fixed component for each standard position, named in the way
  `xr-standard-trigger` is: `standard-face-bottom`, `-right`, `-left`,
  `-top`, `standard-left-shoulder`, `standard-right-shoulder`,
  `standard-left-trigger`, `standard-right-trigger`,
  `standard-center-left`, `standard-center-right`,
  `standard-left-thumbstick`, `standard-right-thumbstick`,
  `standard-dpad-up`, `-down`, `-left`, `-right`, `standard-center`.
  The select component is `standard-face-bottom`.
- Device profiles that begin with exactly that layout and add what the
  device has past it. A page that knows only the fallback reads every
  standard control at the same index (checked by the tests).

What each device adds:

| Profile | Buttons from 17 | Axes from 4 | Where the order comes from |
|---|---|---|---|
| `sony-dualshock-4`, `sony-dualsense`, `sony-dualsense-edge` | 17 `touchpad` (its click) | 4, 5 `touchpad` x, y | The click at 17 is Chromium's desktop mapping (read at the Chromium pin `b8b3d567`: `DUALSHOCK_BUTTON_TOUCHPAD` and `DUAL_SENSE_BUTTON_TOUCHPAD` in `device/gamepad/gamepad_standard_mappings.h`). **The two axes are this draft's own.** No browser reports a touch position as an axis: the Gamepad specification's extension has `touches` for it, Chromium `touchEvents` behind a flag |
| `microsoft-xbox` | 17 `share-button` | none | Chromium, same file: `XBOX_SERIES_X_BUTTON_SHARE`. A pad without the button has 17 buttons |
| `valve-steam-controller-2026` | 17 `quick-access`, 18 `left-touchpad`, 19 `right-touchpad`, 20 `left-grip`, 21 `right-grip`, 22 `left-grip-lower`, 23 `right-grip-lower` | 4, 5 left pad x, y; 6, 7 right pad x, y | Buttons: Chromium's desktop mapping for the device (read: `MapperValve2`, `device/gamepad/gamepad_standard_mappings_linux.cc:1020-1064`). **The four axes are this draft's own**; that mapping stops at four axes. No device has confirmed either |

The touch axes are the open point of this draft. They are there because
the registry's `touchpad` component is the only thing its libraries
animate a touch point from, and it takes its position from two gamepad
axes. A proposal could instead leave them out and leave touch positions
to `touches`; the models' touch points would then not move in a stock
library.

A browser gives the test page none of this. The page builds the layout
itself (`profileView()` in `../pad-shapes.js`): the standard part passes
through; button 17 and axes 4 and 5 of a Sony pad are filled from the
first contact of `touches` or `touchEvents`; a Steam Controller in the
order the lab's simulator gives it (unmapped: grips at 17 and 18, the
pads at axes 6 to 9) is put into the order above.

## What a change upstream would have to touch

Paths are in webxr-input-profiles at the pinned commit.

1. `packages/registry/schemas/gamepad.schema.json`, line 12:
   `"enum": [ "", "xr-standard"]`. The mapping value has to be added
   there. The draft schema of the tests is that file with
   this line reading `"enum": [ "", "xr-standard", "standard"]` and
   nothing else changed. It is not kept here: the change is one JSON
   Patch operation, `add` at `/properties/mapping/enum/-`, in
   `draft/gamepad.schema.change.json`, and `tools/draft.mjs` applies it
   to the fetched file. A test compares the line number and the two
   quotations of this point with the fetched file.
2. `packages/registry/schemas/layout.schema.json`, line 32:
   `"gamepad": { "#ref": "gamepad.schema.json" }`. The key is `#ref`,
   not `$ref`, so the validator the upstream build uses passes over it
   and **the gamepad schema is not applied by the build at all**. As
   upstream stands, all seven registry files here pass its build's
   schema check and its `validateRegistryProfile()` unchanged. With that
   line corrected, line 12 above is the one thing that refuses the six
   game pad files, and the 46 upstream profiles still pass. A proposal
   should say so and correct the line with it.
3. `packages/registry/src/validateRegistryProfile.js`: the checks for
   `xr-standard`. Lines 15 to 45, in `validateComponents`: the trigger
   must be there and be the select component, and the four named
   components must have their types. Lines 67 to 72 and 128 to 138: the
   first buttons and axes must be those components in order. Each block
   is under a test for the mapping value `xr-standard`, so none applies
   to a `standard` layout, and nothing has to change for the files to
   pass.
   Like checks for `standard` (the seventeen positions, their types and
   their order) would keep later profiles in line; they are not written
   here.
4. `packages/registry/README.md`: lines 50 to 61, a `sony` prefix; and
   the "Gamepads" section (line 129 on), which today speaks of an
   `XRInputSource`'s gamepad and sends the reader to the Gamepads Module
   for the mapping.
5. The asset package needs no change: its schema has nothing on
   mappings, and the six asset profiles here pass it and build with its
   code as they are.
6. The two specification texts quoted above, and a place where the
   mapping value `"standard"` is allowed on an input source's gamepad.
   That discussion belongs to the Immersive Web groups; nothing here
   settles it.

How the above was checked. Run here: `node --test` with the upstream
files fetched, where a checker written for these schemas
(`tools/schema.mjs`) applies the fetched schemas in three ways: as the
upstream build wires them, the gamepad schema directly, and the profile
schema with line 32 corrected, each with the upstream and the draft
gamepad schema. Also run here, once, outside the repository: ajv 6.15.1,
the validator the upstream build uses, gave the same verdict as the
checker on 7,175 cases (the 46 upstream registry profiles, the upstream
asset profiles, the files here, the gamepad object of every layout, and
forty damaged copies of each), and gave the counts in point 2. The
upstream build itself was run with these files added; see "Checked, and
not".

## The models

`tools/models.mjs` writes them. Each is binary glTF 2.0 with positions,
normals and plain colours: no texture, no image, no extension, no
animation, one buffer. Every shape is a box, a disc, a rod, a ring or an
extruded outline, with sizes written into the generator by eye.

**They are this work's own approximations.** No vendor drawing, scan,
mesh, texture or measurement was used, and nothing was taken from
another project's model. There is no logo and no symbol on a button; the
colours of some face buttons are the only device-specific decoration.
They are rough stand-ins: good enough to tell the devices apart and to
see each control move, not likenesses, and not to scale beyond "about
the size of a pad". A product name in a file name says which device a
shape stands for.

The node names come from the profiles, not from the generator: it asks
the upstream build code for the merged profile and creates exactly the
nodes that profile's visual responses name, nested as the asset
package's tutorial nests them:

```
<component root>
  <root>_pressed_min   <root>_pressed_max   <root>_pressed_value
    a thumbstick: <root>_xaxis_pressed_{min,max,value} > <root>_yaxis_pressed_{min,max,value} > the mesh
    a touchpad:   the same two, without a tilt > the mesh, and
                  <root>_xaxis_touched_{min,max,value} > <root>_yaxis_touched_{min,max,value} > <root>_axes_touched_value
    anything else: the mesh
```

The asset profiles use the default visual responses only (the one
override each has is the root node name, with underscores). Buttons
sink, triggers swing on a hinge, sticks tilt 0.38 rad each way, the four
arms of the d-pad sink and lean, a touch surface sinks on its click and
its touch point travels over it, and the grips under the Steam
Controller go up into the body. In a file every value node is at rest.

A game pad lies flat: x to the right, y up, z towards the player, in
metres, its middle at the origin. A Sense is in WebXR's grip space.

Limits kept by the tests: 65,536 bytes for each model (the largest is
61,440; the seven together are 371,524), and the same bytes from every
run of the generator. The bytes were the same under Node.js 22.23.5 and
24.22.3 here; positions are rounded to 0.01 mm so that a last-bit
difference in a sine would not reach a file, and no third machine was
tried. For comparison, two upstream models as staged for the samples:
`generic-trigger-touchpad/none.glb` is 1,406,320 bytes with three
images, `oculus-go/none.glb` 397,212.

Run here, outside the repository: the Khronos glTF validator
(`gltf-validator` 2.0.0-dev.3.10) reports no error and no warning for
any of the seven; its only messages are the information that the min,
max, value and touch point nodes are empty, which they are by
convention.

```sh
node tools/models.mjs            # write the seven files
node tools/models.mjs --check    # compare with the files that are there
node tools/build.mjs /some/dir   # the tree a library fetches: profilesList.json, <id>/profile.json, <id>/*.glb
```

All three run the upstream build code, so they need the fetched files
(next section). Without them each prints one line that names the fetch
command and exits 2, and nothing is written or removed (run here).

`stage.mjs` of the workloads fetches the upstream files with its other
downloads, imports `tools/build.mjs` from this directory and runs the
build into `build/site/pages/profiles-own/dist/profiles`. It also copies
this directory as it is, with every other page file, so the staged site
holds each model twice: once here under `packages/`, which no page
fetches, and once in the built tree. The merge of registry profile and
asset profile is upstream's own code
(`packages/assets/src/expandRegistryProfile.js`, `buildAssetProfile.js`,
as fetched); `tools/build.mjs` is only the walk over the directories
that upstream's gulp tasks do, and writes the bytes they write (run
here, see below).

## Upstream files: fetched, not kept

The tools and the tests use fifteen files of webxr-input-profiles: the
four schemas and `src/validateRegistryProfile.js` of its registry
package, the four schemas, `src/buildAssetProfile.js` and
`src/expandRegistryProfile.js` of its asset package, the published
motion-controllers library, and the licence file of each of the three
packages. A sixteenth file is fetched with them: the text of the W3C
Software and Document License, which the registry's licence file names
by an address and does not hold, taken from the SPDX licence list at a
commit. None is in this repository. `locks/input-profiles.json` of the
workloads pins each one: the repository, the commit and the path, or
the published package, its version and the path, with the size and the
SHA-256. `NOTICE.md` has the licences.

```sh
# in browser/pacific/workloads
node stage.mjs --fetch input-profiles            # only these: 16 files, 46,218 bytes, into build/cache
node stage.mjs --fetch input-profiles --verify   # check the ones already there, no network
node stage.mjs                                   # every download of the workloads, these among them
```

They come from the jsDelivr CDN, which serves a GitHub repository's
files at a commit and an npm package's files at a version, and which
the other locks already use. `stage.mjs` refuses a file whose SHA-256 is
not the pinned one, and `tools/upstream.mjs`, which reads the cache for
the tools and the tests, checks every file again when it reads it.
`build/cache` is ignored by git.

What needs them:

- `tools/models.mjs`, `tools/build.mjs` and the staging of the site.
- Twelve of the eighteen tests of `profiles-own.test.mjs`, listed under
  "Checked, and not". Until the files are fetched each of the twelve is
  skipped with one line that names the command, so `node --test` says
  `skipped 12` and does not fail.

What does not: the six other tests, and the test page. A page loads
none of the sixteen files.

## Checked, and not

Run here, `node --test` (`profiles-own.test.mjs`, 18 tests), in a copy
of `browser/pacific/workloads` outside the repository whose `build/cache`
held the sixteen fetched files: 18 passed, none skipped. In the
repository's own directory, where nothing was fetched: 6 passed and 12
were skipped with the line that names the fetch command.

Six tests need no upstream file and always run:

- the lock: every entry has an address made of the repository, the
  whole commit id and the path, or of the package, an exact version and
  the path, with a size and a SHA-256; each package's licence file is
  among them, and the text of the W3C licence beside the registry's;
  the change for the draft schema is one operation on one pinned file;
  `NOTICE.md` names what is fetched and holds no licence text; and of
  the files git has or would add under the workloads directory
  (`git ls-files`; without git, every file but `build/`), none has the
  bytes of a pinned file, none has the name of one or lies in a
  directory called `upstream` (a `LICENSE.md` of this repository's own
  may be anywhere but in this directory), and no `.json` file of this
  directory is a JSON Schema document (has a `$schema` or `$id` key);
- the fallback lists, the game pad class (every profile begins with the
  layout of `generic-gamepad`), the Sense's layout, and the test page's
  profile list for each pad;
- that `stage.mjs`, the page and `locks/three.json` are wired to the
  staged tree.

Twelve need the fetched files:

- the fetched files are the pinned bytes, and no file that git has or
  would add under the workloads directory is one of them with changes
  under another name: of the lines of 30 characters or more that the
  sixteen have, no file has three (today every file has none); the draft
  schema differs from upstream's in line 12 only;
- every profile against the upstream schemas, as above, and every asset
  profile against the asset schemas and through the upstream build code;
- every model parses as binary glTF, holds every node its profile names
  with min, max and value as siblings inside their component, and is
  under the size limit; the generator reproduces the files byte for byte;
- the upstream motion-controllers library (1.0.0, the published file,
  as fetched) builds a `MotionController` from every profile, and with
  a stand-in for the scene graph that does what
  three.js's `XRControllerModel` does each frame: every button moves its
  own nodes to the max node and no other control's, every axis reaches
  both ends, every touch point shows while its surface is touched, and
  the parts move the way the control does (a stick pushed right tilts to
  +x, away to -z; a trigger swings towards the body; a touch at x 1 is
  at the right edge);
- the test page's view of a pad, read by that library, and the tree
  `tools/build.mjs` writes.

Run here on a desktop, not in the tests: headless Chromium, the staged
site, `pad-models.html?api=webgl2&models=profiles` with the page-script
stand-ins. three.js r188's `XRControllerModelFactory` and `GLTFLoader`
loaded each of the seven models and moved it; the page read back from
the scene graph which nodes had left their place at rest. The six device
models were loaded for the page's stand-ins, the two of the Sense in an
emulated immersive session. The `generic-gamepad` model was loaded for a
pad of an unknown vendor that the driving script put behind
`navigator.getGamepads()`, because every stand-in of the page has a
known one. The numbers are in the workloads README.

Run here in the same way, with one file of the staged tree withheld:

- `profilesList.json` answered 404: the page records one error,
  `status.profiles.state` reads `missing: ...: HTTP 404`, and every
  model is the page's own primitive shape.
- The list there and one model file (the DualShock 4's) answered 404,
  or cut to 3,000 bytes: **that pad is not drawn, and the page does not
  fall back to its primitive shape.** three.js's factory throws
  `Asset ... missing or malformed.`; the text is in `status.errors`, and
  the observer's entry for the pad says `drawn: false`. `stage.mjs`
  builds the tree afresh on every run, so a normal stage does not leave
  it so.

Run here, once, outside the repository: upstream's own gulp builds
(gulp 4.0.2, ajv 6.15.1, fs-extra 8.1.0, under Node.js 22.23.5) in the
registry and asset packages as they are at the pinned commit. The
registry package held its 46 profiles and the seven of this directory:
its build passed, with 53 profiles in its output. The asset package held
the six asset directories of this directory and none of upstream's own:
its build passed, and its `dist/profiles` was byte for byte the tree
`tools/build.mjs` writes (14 files).

Not checked:

- Anything on a headset, and any real controller. The shapes were
  compared with no device.
- Any browser that reports one of these ids. The Sense id reached the
  page only from a page-script stand-in; the game pad ids only from the
  page's own table.
- Upstream's whole build and test run from the repository root
  (`npm run build`, `npm test`: lerna, the motion-controllers and viewer
  packages, jest, the linter). The gulp builds of the registry and asset
  packages are the part that was run.
- The asset build with upstream's own asset directories beside these.
- The registry's viewer page with these models.
- The prediction of what Chromium reports for a Sense. It is the lab's
  (`SIM.md`), from reading; the profile follows it.

## Licences

The profiles, the models, the tools and the change for the draft schema
are this repository's own work under its licence (MIT, `LICENSE` at the
root), so that the owner can offer them upstream. No upstream file is
kept here. `NOTICE.md` says which upstream files are
fetched, from where and under which licence, where the licence files
go, and where the text of the W3C licence comes from, which the
registry's licence file names by its address only: it is fetched and
staged beside that file, in its 2015 wording.
