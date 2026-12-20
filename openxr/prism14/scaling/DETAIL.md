# Shade the near checkerboard at eye resolution

A 512×576 source gives each eye 16% of its output pixel count.
The glossy objects, their reflected floor and the moving lights cost
much more to trace than the directly visible, regularly tiled plane.
At grazing angles the seams become soft and unstable if shaded at
the same low rate as the lights.

The experimental path shades the direct floor pattern and grout at
the output eye rate without allocating another attachment. Lighting,
reflections, cast shadows, six-tap SSGI, the pavilion and object silhouettes
still run at the source resolution. Both eyes update every submitted frame.
The live near-floor pattern uses a separate ray per output pixel.

In a [private build](../README.md#host-build), keep the settings through
verification. Omit `XR_DETAIL` or set it to zero for the matched control.

```sh
export XR_RENDER_WIDTH=512 XR_SHADOW_CULL=1 XR_DETAIL=1 XR_GPU=0
unset XR_EYE_WIDTH
python3 -B scaling/test_detail.py
./build.sh
./clients.sh
./verify.sh
```

Check the launch log for `floor_detail=1`, `source=512x576` and
`eye=1280x1440`. For a literal half-width, half-height reflection and
lighting pass set `XR_RENDER_WIDTH=640`. Measure its cadence separately.
Use `XR_GPU=1` to measure resolve cost and compare against the control.
Check both eyes while looking down, focusing on ground seams, moving
silhouettes and the transition to the far floor.

## How the approximation works

1. Shade direct floor hits using the original neutral albedo up to 5.1 m.
   Blend back to the original checker from 5.1 m to 6.7 m. Keep the
   unmodified material on floor reflections and the original depth encoding.
2. After SSGI, use the otherwise constant alpha channel to mark the
   near ground. Compare the quantized radial range projected onto the
   ground normal with the eye height. The threshold allows half a depth
   step plus rounding. The shader skips sky and far pixels.
3. Reconstruct the direct ground hit from the actual eye position,
   orientation and field of view in the resolve pass. Use the original
   analytic footprint filter and integrate seams at eye resolution.
   Vulkan inverts the texture Y coordinate when constructing its eye ray.
4. If the neutral irradiance result is `L = D * mean + F`, the stored
   channel squared is `c = L/(1+L)`. Replace its diffuse albedo by
   computing `e = c + coverage * (tile/mean - 1) * max(0, c - F*(1-c))`.
   The output is `sqrt(e/(1-c+e))`. The isotropic fog term estimates
   `F`. This is exact for the simplified model at full coverage.

The real shader includes additional reflections, angular scattering,
specular terms and depth-dependent bounce lighting. Checker contrast
can differ where these dominate. A surface almost coincident with
the ground can pass the depth test, and linear filtering mixes the
tag at silhouettes. The host test covers the tag and ideal model.
It cannot establish visual stability or the GPU cost on a headset.

The [lighting profile](LIGHTING.md) trades the third GI pair for a lower
lighting cost and adds scene-specific shadow and intersection shortcuts.

Dawn resolves the two eyes separately. Each final draw already binds
a uniform containing the selected eye in `opts.w`. Use it for the layer,
view and rotation in the detail shader. The preceding multiview passes
still require their varying. If the resolve becomes a multiview draw,
switch it back to a per-view source and repeat both eye checks.
