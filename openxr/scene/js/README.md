# Prism from JavaScript: V8 and Dawn with no browser

Three clients now draw the same six passes through Dawn. Each adds one
layer to the one before, so the steps between them can be priced.

| Client | Frame encoded by | Process |
|---|---|---|
| [P3](../ipc/p3/README.md) | C++ calling Dawn | one |
| PJS, this directory | JavaScript in V8 calling Dawn's WebGPU binding | one |
| P5, [browser](../../../browser/pacific/samples/PRISM.md) | the same JavaScript in Chromium | renderer, GPU and browser |

PJS is P3 with one file replaced. [host.cc](host.cc) takes the place of
P3's renderer. OpenXR, the Vulkan device shared with the runtime and the
bridge that binds the acquired eye images are P3's, unchanged. The
script it runs comes from [bundle.mjs](bundle.mjs): the browser page's
own `renderer()` function, the same WGSL, and a frame function.

The base is Dawn's own `dawn_standalone_cts_runner`, which statically
links V8 and Dawn's Node binding and has an Android arm64 build. It is
present at the revision the browser pins, `08ce7086`. BabylonNative was
considered and set aside for now: on 24 Dec 2026 its Dawn plugin drew
only on Windows and was marked transient, its XR backends were ARCore
and ARKit, and its Android V8 was a prebuilt 11.x that cannot be rebuilt
with these flags. It becomes the right host once engine workloads, not
Prism, are the question.

## What is checked, and what is not

```sh
npm install webgpu            # Dawn's Node binding, any directory
NODE_PATH=/that/node_modules node test.mjs
```

Node is V8 and that package is the same binding. The test runs the
generated script as the host would, feeds it the fixed frame of the
[ladder](../ladder/README.md) check, and requires the result to match
the reference for rungs 0, 2 and 5. It passes on Mesa llvmpipe.

**host.cc, BUILD.gn and build.sh have not been built or run.** The
C++ sources pass a syntax-only check with the NDK compiler against
V8 16.2 and Dawn's headers; nothing was linked. They
are written against Dawn `08ce7086` and need a machine with a Dawn and
V8 checkout, about 40 GB. Expect to adjust BUILD.gn on the first build;
the likeliest places are marked in it. Nothing here has run on the
headset.

The Vulkan bridge was proven with P3 on Dawn `8160642a`, six days
before the pin in Dawn's history. Read at the pin, Dawn still finds
`vkGetInstanceProcAddr` with `dlsym` and still calls
`vkCreateFramebuffer` and `vkCmdBeginRenderPass`, which are the calls
the bridge intercepts. Whether `--wrap=dlsym` survives this link with
ThinLTO is not known until the first build.

## Build with Chrome's toolchain, ThinLTO and a profile

Both Dawn clients are built in one Dawn checkout so they share one Dawn
revision, compiler and flag set. `is_official_build=true` turns on
ThinLTO for Android.

```sh
git clone https://dawn.googlesource.com/dawn dawn && cd dawn
git checkout 08ce7086e35ffafb3058289d36752e6a2882fb54
cp scripts/standalone-with-v8.gclient .gclient
printf '\ntarget_os = ["android"]\n' >> .gclient
gclient sync
cd -
bash build.sh "$PWD/dawn" "$out" plain
bash build.sh "$PWD/dawn" "$out" instrument
```

Run each instrumented APK on the headset for at least two minutes at
the rung and size to be measured. The app writes
`/data/data/PACKAGE/files/prism.profraw` every 1,080 frames and logs
`PrismProfile wrote=1`. Copy both files off, then merge with the
`llvm-profdata` of the same checkout and rebuild.

```sh
dawn/third_party/llvm-build/Release+Asserts/bin/llvm-profdata merge \
  -o "$out/prism.profdata" p3.profraw pjs.profraw
bash build.sh "$PWD/dawn" "$out" optimize "$out/prism.profdata"
```

Each phase builds Dawn's own `dawn_standalone_cts_runner` first, as a
check of the checkout, and copies it to `$out`. Run instrumented, it
adds the WebGPU conformance suite to the profile. `run-cts standalone
-adb` (Dawn's `docs/standalone_cts_runner.md`) starts the runner from
`/`, where it cannot write its profile, so use `tools/profile-cts.sh`
for this. Merge its files with the two above.

`tools/host-setup.sh WORK` makes everything the script needs on a bare
Linux x86-64 machine (depot_tools, the checkout above, `llvm-profdata`,
the NDK's `native_app_glue`, the Khronos loader and headers, Android's
public test key for signing) and writes `WORK/env.sh` to source. It records the commands
of the 28 December build; as a script it has been run only over an
existing checkout, so its `gclient sync` step is untested in that form.

`.github/workflows/prism-build.yml` runs these builds on GitHub's
machines and puts the files on a pre-release: round 1 is the plain and
profile-recording builds with the conformance tools, round 2 the
optimised builds (Chrome's levels, Os, O2, O3, and rung 0) from the
`go-*.profraw` files attached to that release, merged by
`tools/merge-profiles.sh`. Which profiles count, and how much, is in
`ci/profile-weights`: the two clients drawing frames count equally and
the conformance runner's profile is left out, because the builds are
meant to be trained on frames and not on the test suite. Each job is
`tools/ci-build.sh`. Start a round from the Actions page, or by changing
`ci/request` on the branch the workflow names. It reports on the
branch's pull request. Round 2 completed on 29 December 2026 in about
70 minutes, from the two clients' headset profiles.

`tools/profile-cts.sh` runs the instrumented runner on the headset over
`adb`, one process per line of `tools/profile-queries.txt`, and pulls
the profile back. Tested against the off-headset rig with a stand-in
`adb`. Its one headset run (Gate 14) failed: the lab's `adb` bridge
starts a shell without `timeout` and `grep`, and 26 of the 67 queries
it started exited 127. Its output is not used for training (weight 0),
so this has not been fixed.

The script was first run end to end on 28 December 2026, on a 4-core
x86-64 Linux machine with 15 GB of memory. The checkout is 11 GB and one
phase takes about 1 h 50 min and 5 GB. It changes the checkout in four
places and leaves them in place: it names the clients in the root
`BUILD.gn`, applies the Dawn fixes of
[`browser/pacific/dawn-fixes`](../../../browser/pacific/dawn-fixes/README.md)
(one of them is what lets an official standalone build compile), and,
when `PRISM_OPT` is set, adds that argument to
`build/config/compiler/BUILD.gn`.

Chrome's own settings at this revision compile Dawn and V8 at `-O2`
for these three binaries and link each with the link-time optimiser's
own passes off (`--lto-O0`); only V8's own executables, such as `d8`,
link at `--lto-O2`. This is read from the generated ninja files.
`PRISM_OPT=s`, `2` or `3` builds a variant with that one level on every
target and the link-time optimiser at level 2, in its own build
directory. Its outputs carry `-Os`, `-O2` or `-O3` after the phase. So
`PRISM_OPT=2` differs from the default only in the link-time passes.
The option's build files generate with the intended flags; no variant
has been compiled yet.

The binaries run off the headset as well, under `qemu-aarch64` with the
stand-in kernel layer of
[`driver-tests/offdevice`](../../../platform/pacific/graphics/driver-tests/offdevice/README.md).
They need a root with Android 10's C library or later (the script
`fetch_root34.sh` there): Chrome's toolchain uses thread-local storage
that Android 9 does not have, and on the Android 9 root V8 stops while
it starts.

Outputs are `p3-PHASE[-OL][-rN].apk` and `pjs-PHASE[-OL][-rN].apk`. Packages are
`org.gorevival.prism.p3` and `org.gorevival.prism.js`. Launch PJS as P3
is launched. Expect `PJS ready`, `PJS Dawn Vulkan ready` and, every 180
frames, `PJS frame=… source=4 eyes=2 submission=1 … ok=1`.

Limits of this profile:

* It covers Dawn, Tint, the binding, the host and V8's C++. V8's
  builtins have a separate profile that Dawn's build cannot use,
  because it turns the V8 sandbox off.
* Code that V8 compiles at run time is not affected by either.
* The Qualcomm driver, where the GPU time goes, is not rebuilt.

`PRISM_V8_FLAGS="--jitless"` builds a control that interprets only.

## Experiment: plain min, max and clamp

`PRISM_MINMAX=plain bash build.sh DAWN OUT plain` applies `experiments/plain-minmax.patch`
to the Dawn checkout and names its outputs `p3-plain-minmax.apk` and so on. Tint then
writes `FMin`, `FMax` and `FClamp` where it normally writes the NaN-aware forms, which the
Adreno 530 driver compiles to about three more instructions each
(`platform/pacific/graphics/driver-tests/offdevice/RESULTS.md`). It is a measuring build:
a result with NaN inputs is then undefined where WGSL allows only one of the operands.
A build without the setting puts the checkout back.
