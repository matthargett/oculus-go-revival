# Native stereo in WebGPU on the Go

**Source experiment only.** The installed Chrome 162 ran the capability
probe. The changes here have passed patch preparation and host header tests.
An Android build and device validation of the changes remain outstanding.

## Where the installed browser stops

Run 269 in the Android 14 RAM guest exercised an XR-compatible WebGPU
adapter. The same tab passed the WebGL OVR_multiview2 red/green pixel test.
The [Vulkan inventory](../../../platform/pacific/graphics/results/go-android14.json)
reports multiview, six views and maxMultiviewInstanceIndex of 4294967295.
The WebGPU path failed before a stereo draw could reach that hardware.

| Check | Installed browser |
|---|---|
| One layer, 1× and 4× MSAA | Exact red RGBA8 pixels |
| GPUAdapter | Neither view feature spelling, no multisampled array feature, no maxViewInstanceCount |
| WGSL | Recognizes view_instancing but disallows it. The chromium_experimental_multiview spelling is unknown |
| Two layers, 1× | Blink never reads the pass viewCount getter. Dawn rejects the two-layer attachment |
| Two layers, 4× | Dawn rejects the texture at creation because a multisampled texture must have one layer |

[Tint understands the shader syntax][tint]. The pinned [Dawn API][api]
has no device feature or descriptor for view instancing. Its WGSL
language feature for multisampled arrays cannot by itself allocate a
multisampled array attachment. The [benchmark][bench] requires both
device features and a two-view limit. Changing an APK flag or a Vulkan
feature bit cannot add the missing API.

Separately, the [OpenXR GLES binding][xr] calls `gl::DisableANGLE()`
**before** EGL initialization and checks that the implementation is
native. Its comment refers to Cardboard and crbug.com/529457533. That
call runs unconditionally on first initialization. It gives no evidence
of a failed driver probe. The [WebGL renderer](../angle/README.md) can
still use ANGLE Vulkan. Changing this OpenXR call would do nothing for
the missing WebGPU features.

## Prepare a private build

Use clean inputs at the following commits.

* Chromium [b8b3d567f935b5119cf60ac377e3b9cfcc8bc657][xr]
* Dawn [08ce7086e35ffafb3058289d36752e6a2882fb54][api] from that DEPS roll
* immersive-web/webxr-samples [6d548461574f733e2d0578deb32b6f0387735dab][bench]

Run in this directory with Python 3, Git, Jinja2 and a C++20 compiler.
Point SRC and SITE at those private trees. OUT must be a new directory.

```sh
python3 -B -m unittest test_prepare
python3 -B prepare.py --chromium "$SRC" --dawn "$SRC/third_party/dawn" \
  --sample "$SITE" --out "$OUT" --check-headers
git -C "$SRC/third_party/dawn" apply "$OUT/dawn.patch"
git -C "$SRC" apply "$OUT/chromium.patch"
git -C "$SITE" apply "$OUT/sample.patch"
```

Use absolute paths. The preparation script works on temporary copies.
It fetches Rik Cabanier's public reviews for the [Dawn frontend][front],
[Vulkan backend][vk] and [multisampled arrays][msa]. Use `--reviews DIR`
for an offline copy of the decoded Gerrit diffs named 347117.patch,
348095.patch and 341276.patch. It checks all three review hashes and
the input and output bytes of all 52 Dawn, 15 Chromium and one sample
paths. Only the scratch tree receives partial hunks during the rebase.

The local fixes reconcile feature and structure IDs, newer validation
code, limits, transient attachment rules and Vulkan render pass masks.
The Blink changes connect the device features, limits and pass, pipeline
and bundle view counts. The sample requests two views and matches its
pipeline to the existing stereo pass. This targets the experimental
Dawn API, which may diverge from the [draft][draft]. Both features
retain the browser's test-only kUnsafe gate and Dawn's unsafe feature
classification. Use only a private lab build and trusted test pages.

The host check generates actual Dawn C++ headers, syntax-checks the
changed descriptor code, then runs limit, chain lifetime and Vulkan
mask assertions with generated extension structs and stand-ins for
resource-owning descriptors. It does not compile Blink or the Vulkan
backend as a whole.

## Device checks before enabling

1. Build the Android browser and run the Dawn ViewInstancing and
   MultisampledArray validation and Vulkan end-to-end tests.
2. With the [sample harness](../samples/MULTIVIEW.md) running, compare the
   stock build, default feature gates and the opted-in private build.
   Run from the samples directory.

   ```sh
   PACIFIC_MULTIVIEW_PROBE=1 PACIFIC_WG_PROBE=1 node cdp.mjs probe.html
   ```

3. Require accepted WGSL, an observed viewCount and exact red/green
   layers at both sample counts. This probe reads back offscreen pixels.
   In immersive mode check frame IDs in both eyes across clears and
   command reuse. Verify Vulkan viewMask 3 and measure the benchmark
   at unchanged resolution. Chromium still [packs array slices][packing]
   for presentation, so rendering with one pass still incurs copy work.

[tint]: https://dawn.googlesource.com/dawn/+/37bc84bd5b773d1380104054e9f5ff465decd7e5
[api]: https://dawn.googlesource.com/dawn/+/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/dawn.json
[front]: https://dawn-review.googlesource.com/c/dawn/+/347117
[vk]: https://dawn-review.googlesource.com/c/dawn/+/348095
[msa]: https://dawn-review.googlesource.com/c/dawn/+/341276
[draft]: https://github.com/gpuweb/gpuweb/blob/main/proposals/view-instancing.md
[bench]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/input-selection-benchmark.html#L1740-L1752
[xr]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#L97-L137
[packing]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_texture_array_swap_chain.cc#L53-L123
