# Optional per-vertex Prism projection

Build the RGB warp runtime as in [LENS.md](LENS.md), adding
`export PACIFIC_FAST_WARP=1`. Run `python3 -B test_fast.py` from this
directory with the host build environment. The host test always uses
a polynomial fixture. Set `PACIFIC_MESH` to test the unit's optical mesh
as well. Keep that file and compiled copies private.

For full eye textures with a normalized render-to-late rotation quaternion
whose vector part has squared length ≤0.000036 (up to 0.688°), the shader
moves the three perspective divides to the vertices. It uses hardware clamp
to the texture edges. All three color coordinates and masks remain distinct.
The interpolation weights use the green ray's depth, so green retains the
original projection. Larger rotations and subrects retain the per-fragment
path. Optical meshes outside the tested bounds reject the opt-in build.
Use the default build for those devices.

## Coordinate error budget

On a triangle, let λ be screen barycentric weights, z the positive rotated
forward depth for one channel, g the green depth and u that channel's
per-vertex projected tangent coordinate. The exact projected value is
Σ(λ z u) / Σ(λ z). Setting clip w to 1/g gives Σ(λ g u) / Σ(λ g). Under
probability weights λ g / Σ(λ g), the coordinate difference is the covariance
of u and t = z/g divided by the mean of t. For green, t is exactly 1.

The guard bounds every channel radius by m = 4.6 and triangle diameter by
d = 0.93. The red or blue residual from green is at most h = 0.1, with
residual diameter k = 0.023. For the active rotations, s = 0.012 bounds the
length of the horizontal components of the rotated depth axis. Thus all
forward depths are at least Z = 1 − s² − s m > 0.944. Applying the quotient
rule to a pair of vertices gives the conservative ranges

* range(u) ≤ (d/Z)(1 + s(m+s)/Z)
* range(t) ≤ k s/Z + h s² d/Z²
* min(t) ≥ 1 − h s/Z

Cauchy–Schwarz and the bound of half the range on standard deviation give
a per-axis error of at most range(u) range(t) / (4 min(t)). Multiplying by
half the maximum supported eye dimension (1280) gives under 0.105 texel per
axis before hardware floating-point roundoff. Visibility is a binary mask.
A point this close to an edge can change coverage. The bound applies to
coordinates only. Rendered colors may differ at these boundaries.

The CPU test compares the two interpolation rules with single-precision
arithmetic at seven points of every triangle over 90 rotations. It does
not measure GPU cost, physical lens fit or motion latency. Use paired
device measurements to decide whether to enable the option.
