# Monado 16-layer screen check

Use a stationary Pacific v1.1 with its own v6 optics file. Capture
2560×1440 RGBA screencaps of [the ordered scene](../../../openxr/layer-test/)
with 16 layers submitted. The flat scene has two projections and
14 quads. In the arcs variant a cylinder and an equirect2 replace
two quads. No cube layer is involved. Check the application logs
for submission success independently.

From this directory run the following with Python 3.9 or newer.
No additional Python packages are needed.

```sh
python3 test_check_layers.py
python3 check_layers.py "$PACIFIC_MESH" layers.raw
python3 check_layers.py --compare "$PACIFIC_MESH" \
    layers.raw layers-vk.raw layers-arcs.raw layers-vk-arcs.raw
```

The Monado path composites in linear space and produces sRGB panel
values. Testing those codes against the linear Prism reference rejects
a correct background. The linear RGB result of 55% black over the
background is (6, 11, 21) in rounded 8-bit units. Applying the sRGB
transfer to the unrounded result gives (44, 60, 80). Boot 244 showed
(43, 61, 81). The Prism verifier remains unchanged.

The checker inverts each calibrated mesh at 252 points per eye. It
tests the three color rows, asymmetric top caps, both alpha conventions,
darkening only the first two columns, clear gaps and both positive and
negative marker positions. A deviation above three 8-bit channel codes
fails. Only use `--compare` for captures with matching poses. It compares
every RGB pixel between bindings, then checks that changing layer
geometry produces significant differences around the two expected
outlines or cap boundaries in each eye. These changes rule out reusing
the same flat frame. They cannot establish exact ray intersections
everywhere or verify movement, optical fit or timewarp.

## Boot 244

All four captures passed 504 probes each. Peak channel error was one
code. Across 3,686,400 pixels per pair, GLES and Vulkan differed at
15,209 flat and 15,243 arcs pixels, with peak channel delta two.

| Binding | Flat to arcs changed pixels | Left cylinder / equirect2 | Right cylinder / equirect2 |
| --- | ---: | ---: | ---: |
| GLES | 7,985 | 1,336 / 2,764 | 354 / 2,494 |
| Vulkan | 8,038 | 1,347 / 2,759 | 366 / 2,483 |

The eye columns count changes greater than two RGB codes. All such
changes fell within the expected outline and cap bands.

## Cube sky in boot 249

The curved clients replace the background projection with a cube.
Use the separate cube comparison for that quartet.

```sh
python3 check_layers.py --compare --cube "$PACIFIC_MESH" \
    layers.raw layers-vk.raw layers-curved.raw layers-vk-curved.raw
```

The projection samples a black border. The cube clamps within the
selected face. Linear filtering brightens a thin rim of the otherwise
identical sky. The checker projects each changing RGB channel through
its own calibrated mesh. It requires a change toward the sky color
within half a 256-square source texel plus one compositor sample of
the boundary. Both eyes must show the transition in all three channels.
Interior shape and cross-API checks still apply.

Compared with the run 244 arcs captures, all changes over two codes
were brighter. The largest increase was 17 codes. Across both APIs,
the larger absolute tangent coordinate for each affected channel
ranged from 0.99598 to 1.00074. The cylinder and equirect2 counts
matched the table above. The new cube pair passed all 1,008 probes,
with a peak cross-API difference of two codes across the whole panel.
