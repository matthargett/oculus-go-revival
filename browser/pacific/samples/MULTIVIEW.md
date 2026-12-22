# Stereo WebXR controls for the Go

The [pinned sample tree][site] has four VR pages with a multiview path.
The separate projection occlusion example needs AR. Each control below
serves edited responses from the local fixture through the [CDP runner](AUTOMATION.md).
The sample archive and Chromium binaries stay unchanged. These runs log
`control-only` to keep them out of the unmodified sample matrix.

| Page | What to compare |
| --- | --- |
| `layers-samples/proj-multiview.html` | Cube Sea on a projection layer. The original entry check accepts OCULUS_multiview only. [An isolated correction](CORRECTIONS.md) also accepts OVR_multiview2. |
| `layers-samples/input-selection-spacewarp.html` | Interactive stereo or the fixed-camera workload. Disable Space Warp. The packed color pass uses one sample. |
| `tests/sponza.html` | Reuse the same renderer across inline and immersive entry. Wait for 69 image resources, the glTF and the binary before activating. |
| `webgpu/input-selection-benchmark.html` | Interactive stereo or the fixed-camera workload with 4× MSAA and animated meshes. |

## Why the native switch is unavailable

The [guest capability dump][dump] includes GL_OVR_multiview2 and
VK_KHR_multiview. ChromePublic 162 run 241 identified the WebGL2 renderer
as ANGLE on Qualcomm Adreno 530 OpenGL ES 3.2. Its XR-compatible context
listed no multiview extension. The WebGPU adapter reported none of the
sample's view instancing or multisampled array features.

* The [GLES backend][gles] uses viewport array functionality from
  GL_ARB_shader_viewport_layer_array or GL_NV_viewport_array2. The Go
  reports neither. Chromium's [command decoder][decoder] also requires
  passthrough.
* The [ANGLE Vulkan backend][vk] requires Bresenham line support as well
  as multiview. The guest has no VK_EXT_line_rasterization.
* Neither of the [sample's two WebGPU view instancing feature names][wg]
  exists in this build's [Dawn API definition][dawn]. Changing the
  WebGL backend does not implement a missing WebGPU API.

Run the following in a disposable Pacific RAM session with the sample tab
open and `--layers --frame-rate` set. The probe checks browser capabilities
without requesting immersive permission. If WebGL2 exposes multiview it
draws red and green to a two-slice texture with one draw and reads each
slice independently. An absent result for `passed` means no successful
native draw was observed.

```sh
PACIFIC_MULTIVIEW_PROBE=1 node cdp.mjs probe.html
```

## Test stereo using instancing

The controls use the standard WebGL2 and WebGPU instanced draw calls.
A single draw submits two instances per primitive. Each instance selects
an eye matrix and maps clip coordinates to that half of the viewport.
A fragment check clips triangles at the inner edge. WebGL renders directly
to the wide XR texture. WebGPU resolves MSAA to a wide app texture and
copies its halves into the two XR slices in the same command buffer.
Chromium [copies the slices back][copy] at frame end. This fallback cannot
establish native multiview or zero-copy presentation.

```sh
for page in layers-samples/proj-multiview.html \
            layers-samples/input-selection-spacewarp.html \
            webgpu/input-selection-benchmark.html tests/sponza.html
do
  PACIFIC_PACKED=scene node cdp.mjs "$page"
done
```

Run Sponza last with 512 MiB of zram or use the [isolated asset fixture](sponza.py).
A renderer kill, failed XR request or missing module proof invalidates
that run. Exit status and `checks` distinguish a completed trial from an
entry click. The runner verifies exact input and edited SHA-256 values,
at least 15 stereo pose callbacks, frames with two-instance draws,
readback dimensions and pixel variation within each eye. Interactive
scenes additionally require differing pixel pairs across the eyes.
Pixel rows are sampled inside XR callbacks before relinquishing the
images. A row comparison cannot verify optical alignment, head tracking,
all pixels or display cadence. Readback can perturb the frame rate.

## Go run 243

All four interactive scenes completed without reported errors. The
readbacks sampled full-width rows in each 1280 × 1440 eye. Each number
in the last column counts unequal RGB pixel pairs out of 1280 at the
same horizontal locations on one row. It does not measure disparity in
pixels or prove full-frame correctness.

| Interactive scene | Stereo callbacks | Two-instance draws | Unequal pairs by row |
| --- | ---: | ---: | --- |
| Cube Sea | 41 | 82 | 1032, 866 |
| WebGL input selection | 32 | 537 | 1117, 810 |
| WebGPU input selection | 39 | 586 | 1117, 1060, 1057 |
| Sponza | 34 | 3774 | 1264, 1094 |

The first WebGPU attempt failed response verification because the
fixture rewrote two CDN URLs. Restore the original URLs before hashing
and apply the local URLs again before responding. The first Sponza
click timed out while the renderer was busy after loading the images.
The retry allowed up to 40 seconds for the click within the RAM deadline.
After a browser restart, set `CURRENT_SAMPLE_ROOT` to the exact
`XRSAMPLE root` URL from the current fixture if a stale tab is still
open. The runner still requires one unambiguous validated loopback tab.

## Isolate workload cost

The two benchmark buttons deliberately override both view matrices.
Use the interactive run above to check disparity. The fixed cameras
cannot prove stereo. The WebGPU controls below preserve the five-second
warmup, first ten-second measurement and 95% target. Inspect
`sessions[].firstLoad.fps` and the sample's own `text`. A passing render
check alone says nothing about reaching the target.

```sh
PACIFIC_PACKED=benchmark node cdp.mjs layers-samples/input-selection-spacewarp.html
for mode in benchmark reference active three-quarter half
do
  PACIFIC_PACKED=$mode node cdp.mjs webgpu/input-selection-benchmark.html
done
python3 -B verify-corrections.py build/samples.zip
node --test cdp.test.mjs controls.test.mjs observe.test.cjs packed.test.mjs
```

Only `benchmark` uses packed instancing. The remaining modes retain
separate passes and count the first frame's compute dispatches and actual
XR target dimensions. `reference` serves the pinned page unchanged.
`active` computes the ripple only on meshes used by visible shapes.
Multiple shapes can use one mesh. `three-quarter` and `half` change only
the projection scale factor, independently of the compute change. Those
trials render 56.25% and 25% of the original pixels respectively.

[site]: https://github.com/immersive-web/webxr-samples/tree/6d548461574f733e2d0578deb32b6f0387735dab
[dump]: ../../../platform/pacific/graphics/results/go-android14.json
[gles]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/gl/renderergl_utils.cpp#L2743-L2745
[decoder]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/service/feature_info.cc#L1546-L1553
[vk]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_caps_utils.cpp#L1314-L1318
[wg]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/js/render/core/renderer-gpu.js#L70-L81
[dawn]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/dawn.json
[copy]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_texture_array_swap_chain.cc#L53-L85
