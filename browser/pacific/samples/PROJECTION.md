# Experimental WebGPU composition into one projection

ChromePublic 162 accepts WebGPU projection layers but its
[XRGPUBinding](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.idl)
lacks the geometry constructors used by the four official image tests.
Use the [ordinary run](AUTOMATION.md) first. Keep the following controls in
**separate logs**. The upstream pages and their own result logic stay
unchanged. The binding, state update, upload and animation callbacks
run through an injected adapter. Report the results as compatibility
experiments only.

```sh
COMPAT=projection node cdp.mjs webgpu/quad-layer.html webgpu/cylinder-layer.html >rect.log
COMPAT=projection VARIANT=stereo node cdp.mjs webgpu/quad-layer.html >stereo-rect.log
COMPAT=projection node cdp.mjs webgpu/cube-layer.html webgpu/equirect-layer.html >sky.log
python3 -B matrix.py rect.log stereo-rect.log sky.log
```

The host restricts this option to four geometric pages. The injected
script checks the actual route again and leaves existing native methods
alone. It supports one static image in local space underneath the
sample's optional grid. If the grid is off, it creates a private
projection. This is a narrow experiment. It lacks general layer ordering,
arbitrary cube orientation, dynamic content, depth and non-local spaces.

The sample obtains a real GPU texture and copies its own source image,
including a separate slice per eye or six faces per eye for cubes. The
adapter tracks complete uploads, then projects rays from the actual
per-eye transform and asymmetric frustum into the layer's local space.
It intersects a quad, cylinder or sphere, or samples a cubemap in the
given direction. The background draw loads the existing projection and
blends behind its premultiplied foreground. Dirty state clears after
both eye commands submit, the validation scope returns clean and the
GPU queue signals completion. Later frames resample the same static
texture using the current pose.

Check the compatibility record in the log. `copies` counts source uploads,
`submitted` counts two-eye command buffers and `validated` counts successful
initial validation and queue completion. Inspect `errors` as well as the
sample's own result. **One native projection remains one layer** regardless
of how many surfaces are drawn inside it. There is no independent layer
reprojection, and an upload or redraw result cannot establish scanout.
The stereo equirect image alone decodes to 64 MiB. Run it separately on
memory-constrained guests.

## Optional graphics check on a development host

Use a trusted local Dawn Node build or an extracted matching
`dawn.node` from the [webgpu package](https://www.npmjs.com/package/webgpu/v/0.6.2).
This test does not need ADB, a guest or any browser permission.

```sh
node compose-readback.cjs /absolute/path/to/dawn.node
```

The check uses synthetic XR frames, texture writes in place of a DOM
image, and real WebGPU shader compilation, draws and GPU readback. It
runs all four stereo shapes with and without an existing foreground.
It checks different source colors in the two eyes, the front cube face,
transparent, half-alpha and opaque foreground pixels, clipping outside
the quad and cylinder and reuse on a second submission. It cannot
validate Android image import, native frame timing or optics.
