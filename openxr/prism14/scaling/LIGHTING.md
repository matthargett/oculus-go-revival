# Spend the Prism scene budget on a larger source

The moving objects, colored shadows and mirror hits are evaluated inside
one fragment stage. A timed Vulkan window at 640×720 on Pacific boot 160
spent 19.5 ms in that stage, 1.5 ms on six-tap GI and under a millisecond
in the original linear resolve. Even removing the entire GI stage would
have recovered only a small fraction of the total. The high-detail floor
resolve has a different cost.

This opt-in profile runs the scene at 640×720 per eye with the settings
below. That raises the moving object and reflection pixel count by 56.25%
over a 512×576 source. The analytic [near checker](DETAIL.md) uses the
1280×1440 eye resolution. Reflection rays are updated on every rendered
frame. They keep both directional lights, the reflected checker and
the moving ceramic objects. The indirect pass uses two opposite pairs
of samples, conserving the average weight of the previous three pairs.
Four samples can produce less directionally uniform indirect light.

In the private build environment run

```sh
export XR_RENDER_WIDTH=640 XR_SHADOW_CULL=1 XR_DETAIL=1 XR_BEAM_LOD=1
export XR_GPU=1
unset XR_EYE_WIDTH
c++ -std=c++17 -O2 -Wall -Wextra -Werror scaling/test-lighting.cpp -o build/test-lighting
build/test-lighting
./clients.sh
./verify.sh
```

Look for `source=640x720`, `ssgi=4`, `floor_detail=1` and `beam_lod=1`.
Measure the same source with `XR_BEAM_LOD=0` on a subsequent launch to
isolate this change. Rebuild the clients with `XR_GPU=0` for cadence tests.
The shader settings affect all three clients and leave the compositor
untouched. A 576×648 source is a separate fallback for slower devices.

## Geometry and limits

* The projected caster bounds are specific to this sculpture and its
  animation. They allow an eye origin within 5 cm of the local vertical
  and depth origin. Outside that box the primary intersection shortcuts
  and upper-sky shortcut are disabled. Both eyes retain the original
  tracking-space rays.
* The upper sky skips solid visibility and shadow volumes after evaluating
  derivatives. It keeps both directional in-scattering terms and omits
  the grazing specular term. A second projected bound tests each
  pyramid before its original soft half-space clips.
* For unit ray and light directions the squared distance between their
  lines is the squared dot of the offset with their cross product,
  divided by the squared length of the cross product. The shader reuses
  this value to recover the cylinder chord, including both endpoint clips.
  Normalizing the light axis changes some results because the original
  light vectors are slightly shorter than one. The test compares the
  formulas with and without that normalization.
* Near parallel light and view axes require care. For these four casters
  the transverse separation from the eye exceeds one meter. A 5.5 m ray
  with sine of the angle below 0.01 sweeps less than 55 mm perpendicular
  to the light, well short of the largest 0.49 m radius. Explicit rejection
  avoids a false long fog chord when the cross product approaches zero.

The host test samples 2.4 million volume queries including near-parallel
and parallel directions. It compares the projected silhouette bound with
1.2 million full pyramid shadow queries. It is a double-precision reference.
Measure visible image changes, GPU duration, headroom and delivered frames
on the headset before selecting a profile.
