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
adds the WebGPU conformance suite to the profile; see Dawn's
`docs/standalone_cts_runner.md` for `run-cts standalone -adb`. It
writes `default_*.profraw` in its working directory on the headset.
Merge those files with the two above.

Outputs are `p3-PHASE[-rN].apk` and `pjs-PHASE[-rN].apk`. Packages are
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
