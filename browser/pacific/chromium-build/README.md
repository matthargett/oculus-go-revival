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
| `profile` | Not run by default. Merges recorded profiles by `profile-weights`, described under [Optimised builds](#optimised-builds) |
| `pgocheck` | Not run by default. After a `pgo-use` or `official` build, checks that the build read its profile |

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
| 12 | Chromium | pgo-browser-profile (optional, never compiled) | `pgo-browser-profile.patch`, see [What records, and where](#what-records-and-where) |
| 13 | ANGLE | angle-multiview (optional) | [`../angle/native.patch`](../angle/README.md) |
| 14 | webxr-samples | view-instancing-sample | generated |

[`../media-delivery/immersive-delivery.patch`](../media-delivery/README.md)
does not apply after the foreground patch. Both add a line at the same two
places in `xr_session.h` and `xr_session.cc`. The combined patch here is
the same change with those two hunks moved. The host test checks that its
added and removed lines are identical to the original.

Leave out optional entries with `PACIFIC_SKIP=adreno-clear,angle-multiview`.
`pgo-browser-profile` changes one file that is compiled only into the
`pgo-gen` variant, so it has no effect on the other three. Skip it if it
does not compile, and read what is lost below.
The script adds `angle_pacific_multiview_test = true` to the build
arguments only when the ANGLE patch was applied, because that patch is
what declares the argument.

```sh
python3 -B -m unittest test_series test_profiles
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

Each statement below says how it is known. "Read" names a file and line
of the pinned source: Chromium `b8b3d567`, V8 `8834c1c4`, LLVM
`87a9299d`. "Measured" names the command. Measurements used the pinned
LLVM commit's `clang++` and `llvm-profdata` built for the x86-64 host,
on small programs. Nothing was measured on an Android build of this
tree, because none exists yet.

The plain build matches the installed snapshot: `-O2`, no link-time
optimisation, no profile. `PACIFIC_VARIANT` selects one of four builds.
Each has its own output directory, so a second variant needs about 25 GB
more disk and a full recompile.

| Variant | Adds | Output | Deliverables |
| --- | --- | --- | --- |
| `release` | nothing (default) | `out/Pacific` | `deliver/` |
| `official` | ThinLTO, Chrome's stock Android arm64 profile, V8's builtin profile | `out/PacificOfficial` | `deliver-official/` |
| `pgo-gen` | profile recording (slow, for training runs only) | `out/PacificPgoGen` | `deliver-pgo-gen/` |
| `pgo-use` | ThinLTO, the profile merged by the `profile` stage, V8's builtin profile | `out/PacificPgo` | `deliver-pgo/` |

`gen` records the resolved optimisation arguments in
`optimisation-<variant>.txt`. Check there that `use_thin_lto` and
`chrome_pgo_phase` are what the variant promises before spending hours
on the build.

### Where the stock profile comes from

* Read: an official arm64 Android build uses a profile by default.
  `build/config/compiler/pgo/pgo.gni:27-32` sets `chrome_pgo_phase = 2`
  when `is_official_build && is_high_end_android`, and
  `build/config/chrome_build.gni:33` makes every arm64 target high end.
* Read: `gn` finds the file by running
  `tools/update_pgo_profiles.py --target android-arm64 get_profile_path`
  (`build/config/compiler/pgo/BUILD.gn:112-113` and `168-170`).
* Read: for `android-arm64` that script returns
  `chrome/android/orderfiles/arm64/pgo_profile.arm64.profdata` and reads
  no state file (`tools/update_pgo_profiles.py:150-156`). It fails if the
  file is absent.
* Read: the file arrives with the CIPD package
  `chromium/chrome/android/orderfiles/arm64`, whose version is in
  `chrome/build/android-arm64.orderfile.txt` (`DEPS:1353-1362`). Its
  condition is `checkout_android and non_git_source`, so every Android
  `gclient sync` fetches it. No hook and no custom variable is involved.
* Read: `chrome/build/android-arm64.pgo.txt` does not exist at the pin
  (`git ls-tree -r --name-only` of the pin lists the other nine
  `*.pgo.txt` files). `docs/pgo.md:109-112` still names it.
* Measured: the package for the pinned version downloads without a login
  and holds the profile.
  `curl -sIL https://chrome-infra-packages.appspot.com/dl/chromium/chrome/android/orderfiles/arm64/+/WWj3o-Pu-ai0tnSSRZO7IR8qdlFMcvpGkyNjmFmoqnkC`
  ends at a 71,695,576 byte zip. Its directory lists
  `pgo_profile.arm64.profdata` (242,334,144 bytes) and `orderfile.arm64.out`.

* Measured: the pinned `llvm-profdata` reads that profile. It holds
  857,386 functions, of which 138,467 ran. Among those that ran, 3,942
  have `dawn` in their name, 75 `webgpu`, 3,711 `wasm`, and none has
  `openxr`, `xrframe` or `xrsession`. The XR code is in the profile with
  every counter at zero: 907 functions with `OpenXr` in the name, 382
  with `XRFrame`, 652 with `XRSession`. None of the 49 `blink::GPUDevice`
  functions ran either. Commands: `check_profile.py hot` and
  `llvm-profdata show --all-functions` on the downloaded file.
* Read and measured: Android profile builds add
  `-mllvm -pgo-cold-func-opt=minsize`
  (`build/config/compiler/pgo/BUILD.gn:210-214`). With that flag a
  function whose profile record holds only zeros is compiled `cold
  minsize` (`test_profiles.py`,
  `test_never_executed_function_is_compiled_cold_for_size`). So the
  `official` variant compiles the OpenXR backend, `XRFrame`, `XRSession`
  and Blink's WebGPU classes for size. The same happens in a `pgo-use`
  build to any code the training runs never reached. How much frame
  time that costs is not measured.
* Measured: a profile recorded on the headset from the Dawn test runner
  merged with the real stock profile at equal shares in 4 seconds
  (`merge_profiles.py`, default weights).

`build.sh` asks the same script the same question, so a later pin keeps
working if upstream moves the file again. The `gen` stage of the
`official` variant stops if the script reports the file missing, and
writes the path into `optimisation-official.txt`.

Upstream's profile script trains Android on Speedometer 3, JetStream 3,
MotionMark and a mobile page set (read:
`tools/pgo/generate_profile.py:1289-1370`). None of them starts an
immersive session.

### V8's builtin profiles

* Read: V8 compiles its builtins with a profile when
  `chrome_pgo_phase == 2` (`v8/gni/v8.gni:377-379`). On arm64 the file is
  `v8/tools/builtins-pgo/profiles/x64.profile` (`v8/BUILD.gn:866-886`),
  and it is passed to `mksnapshot` with `--turbo-profiling-input` and
  `--abort-on-bad-builtin-profile-data` (`v8/BUILD.gn:3423-3432`).
* Read: the files come from the hook "Fetch PGO profiles for V8
  builtins", which runs only when the checkout sets
  `checkout_pgo_profiles` (`DEPS:4788-4799`). The default is `False`
  (`DEPS:178`).
* What `build.sh` does: `fetch` writes `"checkout_pgo_profiles": True`
  into `.gclient`. `gen` for `official` and `pgo-use` runs the hook's own
  command, which downloads nothing when the profiles are already there,
  and stops if `x64.profile` is absent or was made for another V8
  revision than `DEPS` names. A checkout made before this change needs
  no new `fetch`.
* Measured: the profiles for the pinned V8 exist and match.
  `curl -s https://storage.googleapis.com/chromium-v8-builtins-pgo/by-version/16.2.69.0/meta.json`
  names revision `8834c1c4e0b15b18f98500535af3a4026023b206`, the revision
  in `DEPS`. `x64.profile` there is 5,004,195 bytes.
* If they are absent: the profile is a declared input of the
  `mksnapshot` step and nothing in `v8/BUILD.gn` or `v8/gni/v8.gni` tests
  whether it exists (read). Measured with ninja 1.11.1 on a three-line
  build file, a missing declared input stops the build with
  `missing and no known rule to make it`. The comment at
  `v8/gni/v8.gni:375-376` says the optimisation fails silently. Which of
  the two a Chromium build does is not tested, so `gen` checks first.
* `pgo-gen` and `release` do not use them (read: `v8/gni/v8.gni:378`).
* Read: `checkout_pgo_profiles` also turns on hooks that download the
  Linux, Android arm32 and Android desktop x64 browser profiles and two
  sample profiles, about 268 MB with V8's (sizes measured with
  `curl -sI` on the public objects). Those hooks use `gsutil` from
  depot_tools. Not tested.

### What records, and where

The `pgo-gen` variant sets `chrome_pgo_phase = 1`. What follows is read
from the pin unless marked.

* A child process (renderer, GPU, utility) is handed an open file by the
  browser: one of `child_pool-0.profraw` to `child_pool-3.profraw` in
  `<cache directory>/pgo_profiles`
  (`content/common/profiling_utils.cc:44-46`, `91-93`;
  `content/child/child_thread_impl.cc:408-433`).
* A child writes only when the browser asks
  (`content/child/child_thread_impl.cc:439-443`). On Android a child
  that loses its browser leaves without writing
  (`content/child/child_thread_impl.cc:199-206`), so a renderer or GPU
  process that dies before the request loses everything it recorded.
* The request is the DevTools command
  `NativeProfiling.dumpProfilingDataOfAllProcesses`
  (`content/browser/devtools/protocol/native_profiling_handler.cc:23-27`).
  It reaches renderers, the GPU process and the other child processes
  (`content/browser/profiling_utils.cc:53-94`). Upstream's Android
  collection sends the same command and pulls the same directory
  (`third_party/catapult/telemetry/telemetry/internal/backends/chrome/android_browser_backend.py:239-242`;
  `tools/pgo/generate_profile.py:64-65`).
* **Upstream never writes the browser process's counters on Android.**
  No code at the pin gives the browser process a profile file or dumps
  it. Searched: `base`, `content`, `chrome/app`,
  `chrome/browser/android`, `chrome/browser/lifetime`,
  `chrome/android/java`, `components/crash/android` and
  `build/android/pylib`, for `__llvm_profile`, `LLVM_PROFILE_FILE`,
  `WriteClangProfilingProfile` and `pgo_profiles`. The only hits outside
  child processes are test runners and the desktop shutdown path.
* On Android the browser process runs the OpenXR device and the XR
  render loop (`chrome/browser/vr/chrome_xr_integration_client.cc:141-149`;
  `device/vr/openxr/openxr_device.cc:193-197`; the separate XR service
  is desktop only, `content/browser/xr/service/xr_runtime_manager_impl.cc:177-193`).
  So without a change, a profile recorded on the headset holds no
  OpenXR code.

`pgo-browser-profile.patch` is that change. **It has never been
compiled.** When the dump request arrives it also opens
`<cache directory>/pgo_profiles/browser.profraw`, gives it to the
profile runtime with merging on, and writes the browser's counters, on a
thread that may block, before the request is answered. It touches
`content/browser/profiling_utils.cc` only, which is compiled only when
`chrome_pgo_phase == 1` (`content/browser/BUILD.gn:3670-3678`).

* Measured: the function the patch adds, cut out of the patch and
  compiled on the host against the real profile runtime with doubles for
  the `base::` calls, writes `browser.profraw`. A second process adds to
  the same file. Second and third requests in one process write nothing
  and the runtime prints `Profile data not written to file: already
  written`. A process that never gets the request writes nothing.
  Command: `PACIFIC_LLVM_BIN=<dir> python3 -B -m unittest test_profiles`.
* Not tested: that the patch compiles in Chromium, and that the app can
  write the file on the headset.
* If the patch is skipped, `gen` for `pgo-gen` prints a warning, the
  `profile` stage reports `0 browser.profraw files`, and the `openxr`
  row of the summary stays at or near zero. The `pgo-use` build then
  compiles the OpenXR backend for size, as the stock profile does.

Two properties of the runtime shape the training run. Both are read from
`compiler-rt/lib/profile/InstrProfilingFile.c:1185-1190` and `1241-1250`
and measured as above.

* A process writes once. A second dump request in the same browser
  launch adds nothing. Stop the browser between training runs that are
  pulled separately.
* Files are added to, never replaced. Clear the directory before a
  launch whose profile you want on its own.

### The profile round trip

```sh
PACIFIC_VARIANT=pgo-gen bash build.sh gen build collect
```

Install `deliver-pgo-gen/ChromePublic.apk` in the RAM-boot lab. Then, for
each training run:

```sh
adb shell am force-stop org.chromium.chrome
adb shell rm -rf /data/data/org.chromium.chrome/cache/pgo_profiles
```

Start the browser with the lab launcher and the flags the workloads list
for a recording run (the matrix plan section of
[their README](../workloads/README.md)), and run the engine matrix with a
dump and a pull:

```sh
node ../workloads/train.mjs --plan matrix --dump --pull out/profraw
```

1. Recording: every process counts from its start. Nothing is on disk yet.
2. `--dump` sends the DevTools command. Each live child writes its
   `child_pool-N.profraw` and, with the patch, the browser writes
   `browser.profraw`, all in
   `/data/data/org.chromium.chrome/cache/pgo_profiles` on the headset.
   Upstream reads the same directory through
   `/data_mirror/data_ce/null/0/org.chromium.chrome/cache/pgo_profiles`.
3. `--pull` copies that directory to the host as
   `out/profraw/profraw-<milliseconds>.tar` (read:
   `../workloads/train.mjs`, the `o.pull` block).
4. Copy the tar files, or directories holding them, to
   `$PACIFIC_WORK/profraw` on the build machine.
5. Merge and build:

```sh
PACIFIC_VARIANT=pgo-use bash build.sh profile gen build pgocheck collect
```

`profile` unpacks each tar into a directory of the same name, merges by
`profile-weights`, and writes `profile/pacific.profdata`,
`profile/pacific.profdata.own` (the same merge without the stock
profile), `profile/pacific.profdata.weights.txt` and
`profile/summary.txt`. `gen` passes `pacific.profdata` as
`pgo_data_path`. `llvm-profdata` must come from the toolchain that built
the instrumented APK. It is not in Chromium's default clang package
(read: `tools/clang/scripts/package.py:722-731`), so `fetch` sets
`checkout_clang_coverage_tools` and the stage otherwise fetches it the
way `tools/pgo/generate_profile.py:1263-1275` does. Not tested.

### Weights

`profile-weights` decides which recorded files count and how much. Each
line is a pattern and a whole-number weight.

* A pattern is matched against each file's path below
  `$PACIFIC_WORK/profraw`. `*` also matches `/`. The first matching line
  wins. A file that matches no line stops the merge.
* `@stock` is Chrome's stock profile.
* A group's share of all counts in the merged profile is its weight over
  the sum of the weights, whatever its runs recorded. Weight 0 leaves the
  group out. A weight above 0 with no files stops the merge.

The default file gives all headset profiles weight 1 and the stock
profile weight 1, and leaves out anything under a directory named
`cts-<anything>`: the build is trained on engine frames, not on the
conformance suite. To weigh engines against each other, give each its
own browser launch and its own pull directory, for example
`--only babylon-webgl2,babylon-webgpu --pull out/profraw/babylon-1`, and
add one line per directory prefix. A profile file holds everything its
process ran since it started, so engines trained in one launch cannot be
separated afterwards. `PACIFIC_PGO_WEIGHTS` names another file.

`pacific.profdata.weights.txt` lists each group's files, scale, total
count, resulting share and requested share. Scales are whole numbers, so
a share can be off by about half a percent of itself. The file shows the
result and warns when a share misses its request by more.

* Measured: with two real profiles recorded off the headset
  (29,316,597 and 9,553,414,462 counts) the default file gave 50.00% and
  50.00%, and the merged total equalled the sum of the scaled groups.
  Command: `python3 -B merge_profiles.py --profdata <llvm-profdata> --raw <dir> --out <file> --stock <file>`.
* Measured: where the stock profile and the headset profile disagree on
  the shape of a function, the merged file keeps both records and the
  compiler uses the one that matches the source, without a warning. The
  stock profile was recorded from unpatched source at another commit, so
  for patched functions only the headset's counts apply
  (`test_profiles.py`, `test_merged_profile_keeps_both_shapes_of_a_changed_function`).

### Check that a build used its profile

A profile build is quiet by design. Chromium adds
`-Wno-profile-instr-unprofiled`, `-Wno-profile-instr-out-of-date` and
`-Wno-backend-plugin` to every compile that reads a profile (read:
`build/config/compiler/pgo/BUILD.gn:181-196`).

* Measured: with those three flags a source that no longer matches its
  profile compiles with no message and exit code 0.
* Measured: a profile file that does not exist stops the compile with
  `error: Error in reading profile <path>: No such file or directory`.
  This is the only profile message a normal build log can contain.
* Measured: without the three flags the compiler prints
  `warning: <file>: function control flow change detected (hash mismatch) <symbol> Hash = <n> up to <n> count discarded [-Wbackend-plugin]`
  for each function whose profile record is out of date. With
  `-mllvm -pgo-warn-missing-function` it also prints
  `warning: <file>: no profile data available for function <symbol>`
  for each function the profile does not hold.
* Measured: a function that got its counts carries
  `!{!"function_entry_count", i64 <n>}` in the IR.

The `pgocheck` stage uses those facts after a `pgo-use` or `official`
build. It writes `pgocheck-<variant>.txt`, which `collect` copies.

```sh
PACIFIC_VARIANT=pgo-use bash build.sh pgocheck
```

1. It lists, for each of `dawn`, `openxr`, `xrframe`, `xrsession`,
   `webgpu` and `wasm`, how many executed functions carry the word in
   their name and the ten that ran most. Names are mangled and the match
   ignores case: `openxr` matches `device::OpenXrRenderLoop`, `xrframe`
   matches `blink::XRFrame` and `blink::XRFrameProvider`, `webgpu`
   matches the `gpu::webgpu` namespace and file-local functions under a
   `webgpu` directory. Blink's WebGPU classes are named `GPUDevice` and
   so on. List them with `--probe gpudevice gpuqueue gpucanvascontext`.
   A row at zero means training never ran that code.
2. It reports whether `mksnapshot` is given V8's builtin profile.
3. For two Dawn sources, two OpenXR sources, two XRFrame sources and two
   WebGPU sources it takes the compile command from ninja, checks that
   `-fprofile-use=` names the expected profile, and recompiles the
   source to IR in a temporary directory with the three flags removed
   and `-mllvm -pgo-warn-missing-function` added. Nothing in the output
   directory is written. It prints one row per source:

```
 entry>0  defined  stale  missing  source
```

`entry>0` is the number of functions with an entry count above zero, out
of `defined`. `stale` counts the hash-mismatch warning and `missing` the
no-profile-data warning. For `pgo-use`, expect `entry>0` above zero and
`stale` at zero in all eight rows. Any `stale` means the profile was
recorded from different source than the build, and the stage fails. For
`official`, `stale` on patched files is expected and the stage reports
without failing. `missing` is reported and never fails the stage.

* Measured: on a host build directory with the same flags, driven
  through ninja 1.11.1, a fresh profile gave `3 4 0 0` and a changed
  source gave `2 5 1 1` (`test_profiles.py`,
  `test_used_tells_fresh_from_stale`).
* Not tested: against a real Chromium output directory. The lookup
  relies on `ninja -t targets all` and `ninja -t commands -s`, with the
  ninja in `third_party/ninja`.

To list hot functions by hand, with `llvm-profdata` from
`$PACIFIC_WORK/chromium/src/third_party/llvm-build/Release+Asserts/bin`:

```sh
python3 -B check_profile.py hot --profdata llvm-profdata \
    --profile "$PACIFIC_WORK/profile/pacific.profdata.own" \
    --probe dawn openxr xrframe webgpu --top 30
llvm-profdata show --topn=50 "$PACIFIC_WORK/profile/pacific.profdata.own"
llvm-profdata show --counts --function=OpenXr "$PACIFIC_WORK/profile/pacific.profdata.own"
```

Use `pacific.profdata.own` for these: in `pacific.profdata` the stock
profile's functions fill the top of every list. `--function` matches
case-sensitive substrings of the mangled name (measured).

Not covered: the arm64 baseline stays `armv8-a` with no Kryo tuning.
Rust code is compiled without the profile: `enable_rust_pgo` defaults to
false (read: `build/config/compiler/pgo/pgo.gni:40`).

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
arguments were not run through `gn`. That merge was replaced by the
weights file on 29 December 2026.

On 29 December 2026, with the Chromium tree extended by the files
`pgo-browser-profile.patch` names:

* All fourteen entries applied in order, a second run reported the
  series as already applied, and `--reset` left all four trees clean.
  With `--skip pgo-browser-profile` thirteen applied.
* `test_series.py` and `test_profiles.py` passed, 28 tests, with
  `PACIFIC_LLVM_BIN` naming the pinned LLVM commit's host tools. Without
  it 21 run and 7 are skipped.
* The stock profile package for the pin was downloaded, read with the
  pinned `llvm-profdata` and merged with a profile recorded on the
  headset.
* The `profile` and `pgocheck` stages and the profile checks of `gen`
  ran against a stand-in checkout: the pinned `update_pgo_profiles.py`,
  `gn_helpers.py`, `DEPS` and V8 `download_profiles.py`, real profiles
  from a small instrumented host program, nested tar archives, and a
  ninja build directory using Chromium's profile flags. `gen` stopped
  when the stock profile was absent, when V8's `x64.profile` was absent
  and when its `meta.json` named another V8 revision. `gn` itself was
  not available.

Not run: `deps`, `fetch`, `gen`, `build`, `tests`, `collect`, for any
variant. In particular the full-history-free sync, the hooks that
`checkout_pgo_profiles` adds, the download of `llvm-profdata` and the
builds themselves are unproven. No profile has been recorded with a
`pgo-gen` build of this tree.
