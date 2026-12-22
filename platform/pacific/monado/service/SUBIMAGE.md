# Keep each eye inside its projection rectangle

A single projection layer can give Monado two subimages of a packed
texture. Chrome uses this layout even when the WebGPU application
sees a two-layer array. Distortion and timewarp take some rays outside
the eye. The mesh shader samples the entire image, so an internal eye
edge has no sampler border. A small portion of the other eye appears
along the nose. This is separate from the normal colored rim due to the
three channel-specific lens mappings.

Use PACIFIC_SUBIMAGE=1 with the usual service build. The mesh fragment
shader reads the existing post-transform from binding 1. Both stages
already have access. For a subrectangle, clamp each sample to valid
texel centers and multiply it by the linear filter weight on that side
of the edge. This reproduces the original separate image's transparent
black border for RGB at mip zero. Both the scale and origin matter for a
flipped GL subimage. An entire image still uses the original samples.
This change covers the graphics mesh path for single projections.
The compute compositor and multilayer scratch passes are separate.

## Regression checks

Run these from the service directory. Use the same calibration as the
service build. Keep private captures and calibration outside the tree.

```sh
python3 -B -m unittest test_subimage
python3 -B check_subimage.py "$PACIFIC_MESH" panel.raw
```

Capture a stationary, fully lit Prism scene using Android screencap
without PNG compression. Take it during a dedicated run after startup,
never use that frame for timing. The checker probes an eight-pixel grid
in both eyes. It requires all RGB rays to be beyond the same source edge
by at least .02 tangent units before counting a sample as outside.
It also requires a lit center to reject a blank frame or startup scene.

On boot 271 the two separate native swapchains had zero lit samples at
1,949 out-of-bounds inner locations. The packed browser projection lit
all 1,949. Both had zero lit samples among 450 outer and 6,143 vertical
locations and lit all 19,244 center probes.

With the modified service, the run 274 browser panel had **zero** lit
samples among all 1,949 inner, 450 outer and 6,143 vertical locations.
Both center regions were still lit at all 19,244 probes. The full
2560 × 1440 panel capture showed the expected black separation through
the middle. The browser completed 106 callbacks and released the session.
Boot 273 had independently passed the browser row check with this service.
The three lines had 737, 373 and 787 distinct positions between eyes.
This validates the panel path on a stationary test headset. The sparse
grid does not test every UV or substitute for a moving through-lens test.

## Full-height horizontal stereo

Build with both `PACIFIC_SUBIMAGE=1` and `PACIFIC_ATLAS_SEAM=1` to
test a cheaper atlas filter. For an even-width image split exactly in
half, each eye fills the image vertically, including a possible Y flip.
Monado uses clamp-to-black for the whole image. Only the inner vertical
edge can sample the other eye. Clamp each of the three chromatic X taps
to the last valid center independently and apply its bilinear weight.
Use the existing paths for full images, odd widths and arbitrary crops.

`python3 -B -m unittest test_atlas test_subimage` compares with the
general filter over both eyes, flips, partial taps and out-of-range
coordinates. The checks cover the mathematical filter. They do not
measure hardware interpolation precision.

In three ten-second 72 Hz Go WebGPU trials the new build recorded
median warp GPU durations of 3.614, 3.769 and 3.632 ms. With a separate
load-aware clock experiment they were 3.387, 3.415 and 3.402 ms.
The shader path was compiled into the tested APK. We have no branch
counter, temperature-matched baseline or through-lens comparison for
this specialization. Keep it opt-in.
