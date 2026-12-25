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

`workloads.json` also lists what this directory does not serve: the lab's
own WebGPU scene, Factotum, and Chromium's benchmark set.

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
