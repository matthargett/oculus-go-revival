# Build the patched browser on a rented machine

**Untested end to end.** The patch series below applies in order to the
pinned sources. No Android compile has run. The source patches were only
ever checked with host stand-ins, so expect compile errors on the first
build and plan for someone to fix them on the build machine.

This directory turns the separate source experiments in `browser/pacific`
into one ordered series, one set of build arguments and one script. It
builds `ChromePublic.apk` and `SystemWebView.apk` from Chromium
`b8b3d567f935b5119cf60ac377e3b9cfcc8bc657`, the revision of the installed
ChromePublic 162 snapshot. Nothing here touches a headset.

## Machine

Linux x86-64 on Ubuntu 20.04, 22.04 or 24.04, with sudo. Android
Chromium does not build on macOS.

| Resource | Minimum the script accepts | Suggested |
| --- | --- | --- |
| Free disk | 100 GB | 150 GB or more |
| RAM | warns below 32 GB | 64 GB |
| Cores | warns below 16 | 32 or more |

The script refuses to fetch with less than 100 GB free. Override with
`PACIFIC_MIN_FREE_GB` only if you have measured the checkout yourself.

## Run

```sh
git clone https://github.com/matthargett/oculus-go-revival.git
```

```sh
bash oculus-go-revival/browser/pacific/chromium-build/build.sh
```

The work directory defaults to `./pacific-chromium`. Set `PACIFIC_WORK`
to put it elsewhere. Stages run in this order and each can be repeated
by name, for example `build.sh build collect` after fixing a compile
error.

| Stage | What it does |
| --- | --- |
| `check` | Host architecture, free disk, RAM and cores |
| `deps` | Bootstrap packages through apt |
| `fetch` | depot_tools, Chromium at the pin without history, Android dependencies, Chromium's own build dependencies, webxr-samples at its pin |
| `patch` | `apply_series.py`, described below |
| `gen` | Copies `args.gn`, runs `gn gen`, fails if OpenXR is not enabled |
| `build` | `autoninja` for `chrome_public_apk` and `system_webview_apk`, log under `logs/` |
| `collect` | Copies the APKs, `args.gn` and the series record to `deliver/` with SHA-256 sums and signing certificates |
| `tests` | Not run by default. Builds `dawn_unittests` and `dawn_end2end_tests` for Android |

`fetch` will not sync once the series is applied. Undo the series first.

## Patch series

`series.json` holds the pins and the order. `apply_series.py` checks that
Chromium, Dawn, ANGLE and webxr-samples are at their pins, generates the
view-instancing patches with [`../view-instancing/prepare.py`](../view-instancing/README.md)
from the pristine trees, then applies each entry after `git apply --check`.
It records what it applied in `src/.git/pacific-series.json`.

| Order | Tree | Entry | Source |
| ---: | --- | --- | --- |
| 1 | Dawn | view-instancing-dawn | generated |
| 2 | Dawn | adreno-clear (optional) | [`../view-instancing/adreno-clear.patch`](../view-instancing/CLEARS.md) |
| 3 | Dawn | monado-ahb-layout-dawn | [`../monado-ahb-layout/dawn.patch`](../monado-ahb-layout/README.md) |
| 4 | Dawn | split-large-blocks-sampled-image | [`../dawn-fixes/split-large-blocks-sampled-image.patch`](../dawn-fixes/README.md) |
| 5 | Chromium | view-instancing-chromium | generated |
| 6 | Chromium | missing-image | [`../missing-image/missing-image.patch`](../missing-image/README.md) |
| 7 | Chromium | foreground | [`../foreground/foreground.patch`](../foreground/README.md) |
| 8 | Chromium | media-delivery | `immersive-delivery-combined.patch` |
| 9 | Chromium | monado-ahb | [`../monado-ahb/chromium.patch`](../monado-ahb/README.md) |
| 10 | Chromium | monado-ahb-layout-chromium | `../monado-ahb-layout/chromium.patch` |
| 11 | Chromium | monado-ahb-layout-blink | `../monado-ahb-layout/blink.patch` |
| 12 | ANGLE | angle-multiview (optional) | [`../angle/native.patch`](../angle/README.md) |
| 13 | webxr-samples | view-instancing-sample | generated |

[`../media-delivery/immersive-delivery.patch`](../media-delivery/README.md)
does not apply after the foreground patch. Both add a line at the same two
places in `xr_session.h` and `xr_session.cc`. The combined patch here is
the same change with those two hunks moved. The host test checks that its
added and removed lines are identical to the original.

Leave out optional entries with `PACIFIC_SKIP=adreno-clear,angle-multiview`.
The script adds `angle_pacific_multiview_test = true` to the build
arguments only when the ANGLE patch was applied, because that patch is
what declares the argument.

```sh
python3 -B -m unittest test_series
python3 -B apply_series.py --src "$SRC" --sample "$SITE" --list
python3 -B apply_series.py --src "$SRC" --sample "$SITE" --reset
```

The per-patch host verifiers in the sibling directories need pristine
sources. Run any you want before the `patch` stage or after `--reset`.

## Build arguments

`args.gn` starts from the arguments of the `android-arm64-archive-rel`
builder at this revision, which appears to be the builder behind the
snapshot archive (inferred from its name, not confirmed): release, no DCHECKs, non-debuggable APKs, no symbols. It turns
off remote compilation and static analysis. It also sets
`enable_android_secondary_abi = false`, where that builder uses `true`,
to avoid compiling the 32-bit libraries. The resulting WebView is 64-bit
only. Set it back to `true` before relying on WebView in 32-bit apps.

## Optimised builds

The plain build matches the installed snapshot: `-O2`, no link-time
optimisation, no profile. At this revision Chromium enables ThinLTO and
profile use only when `is_official_build` is set, and compiles arm64
Android for speed either way (`is_high_end_android`). `PACIFIC_VARIANT`
selects one of four builds. Each has its own output directory, so a
second variant needs about 25 GB more disk and a full recompile.

| Variant | Adds | Output | Deliverables |
| --- | --- | --- | --- |
| `release` | nothing (default) | `out/Pacific` | `deliver/` |
| `official` | ThinLTO and Chrome's stock Android arm64 profile | `out/PacificOfficial` | `deliver-official/` |
| `pgo-gen` | profile recording (slow, for training runs only) | `out/PacificPgoGen` | `deliver-pgo-gen/` |
| `pgo-use` | ThinLTO and the profile merged by the `profile` stage | `out/PacificPgo` | `deliver-pgo/` |

Chrome's stock profile is trained on Chromium's own benchmark set on
Android. It is unlikely to cover WebXR, the OpenXR backend or much of
Dawn, which is where this headset spends its time. The trained path is:

```sh
PACIFIC_VARIANT=pgo-gen bash build.sh gen build collect
# Install deliver-pgo-gen/ChromePublic.apk in the lab and run
# ../workloads/train.mjs there. Copy the pulled tar files to $PACIFIC_WORK/profraw.
PACIFIC_VARIANT=pgo-use bash build.sh profile gen build collect
```

`profile` merges every `.profraw` under `$PACIFIC_WORK/profraw` with the
checkout's own `llvm-profdata`, which must be the toolchain that built
the instrumented APK. By default it then merges Chrome's stock profile,
scaling the headset profile so both carry the same total count. Set
`PACIFIC_PGO_STOCK=0` to use the headset profile alone. It writes
`profile/summary.txt` with counts of executed functions whose names
contain `dawn`, `openxr`, `xrframe`, `xrsession`, `webgpu` and `wasm`.
Zero in any of those rows means the training runs missed that code.

`gen` records the resolved optimisation arguments in
`optimisation-<variant>.txt`. Check there that `use_thin_lto` and
`chrome_pgo_phase` are what the variant promises before spending hours
on the build.

Not covered: the arm64 baseline stays `armv8-a` with no Kryo tuning,
and the instrumented build's profile of the browser process itself is
unverified on Android (see [the workloads](../workloads/README.md)).

## What you get, and what it does not change

* **ChromePublic.apk**, package `org.chromium.chrome`. `collect` prints
  its signing certificate. Compare it with the installed snapshot before
  assuming one can replace the other. [`../stage_chrome.py`](../README.md)
  pins the snapshot APK's hash and needs the new one.
* **SystemWebView.apk**, package `com.android.webview`. At this revision
  WebView turns the WebXR feature off in
  `android_webview/browser/aw_field_trials.cc` with the comment that WebXR
  is not yet supported there. This APK can exercise WebGPU in a WebView.
  It cannot provide immersive sessions.
* The view-instancing features keep the browser's unsafe-WebGPU gate.
  Follow the [device checks](../view-instancing/README.md#device-checks-before-enabling)
  before enabling them, on trusted local pages only.
* Chromium still packs the eye array for presentation unless the
  Monado direct path is enabled and matched by the runtime.

## Checked here

On 23 December 2026, against sparse checkouts of the three pinned trees
that contain every file the patches name:

* `prepare.py` verified its 52 Dawn, 15 Chromium and one sample path and
  produced the three generated patches.
* All twelve entries applied in order, a second run reported the series
  as already applied, and `--reset` left all four trees clean.
* `test_series.py` passed. `build.sh check` refused a 60 GB, 4-core
  machine as intended.

On 25 December 2026 the `profile` stage merged stand-in profiles from a
tar archive and a loose file, applied the equal-weight merge with a
stand-in stock profile, and listed only executed functions. The variant
arguments were not run through `gn`.

Not run: `deps`, `fetch`, `gen`, `build`, `tests`, `collect`, for any
variant. In particular the full-history-free sync, the stock profile
download and the builds themselves are unproven.
