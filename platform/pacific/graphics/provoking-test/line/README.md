# Verify line coverage with multisampled attachments

From the parent directory use the same prerequisites and output key as
the provoking vertex test, then build the line APK.

```sh
bash build.sh "$PRIVATE" --lines
```

Stage linesample.apk at /data/local/tmp/apks/linesample.apk in the
isolated Android 14 RAM guest and run line/run.sh as its shell. Use the
[experimental line profile](../../format-lists/BRESENHAM.md). Check
`PacificLineTest result=PASS`, eighteen zero-error records and no
refusal. The loader must report both tested features through the core
and KHR queries and supply the line extension command slot.

Each trial interleaves 24 draws in a 6 × 4 array. Three pipelines in a
single batch select default rasterization with default shading, Bresenham
with FIRST and Bresenham with LAST. Two red and green vertices at
(4, 5) and (28, 19) in each 32 × 32 cell produce a slope of 14/24. Odd
rows reverse the vertices using an index buffer. Diagonal lines separate
the two coverage rules without a tie at pixel centers.

| Samples | Lit default pixels | Partially covered default pixels | Bresenham FIRST | Bresenham LAST |
| --- | --- | --- | --- | --- |
| 1 | 224 | 0 | 192 | 192 |
| 2 | 256 | 64 | 192 | 192 |
| 4 | 368 | 272 | 192 | 192 |

Default uses rectangular coverage at the standard Vulkan sample locations.
The checker permits a one-unit RGBA8 rounding difference for partially
covered color channels only. The Bresenham reference selects the nearest
row at each of the 24 column centers. Every covered pixel must be fully
red or green. A mixture of the two modes in one pass catches global
antialiasing changes. The CPU checks every color, blank pixel and alpha
value after hardware resolve where applicable, transfer and a GPU fence.

Lists use static width 1. Strips set the same width dynamically. Linked,
instance and device entry points run both paths at each sample count,
covering 432 draws and 442,368 pixels. These are strict expectations
for this one driver and geometry. The separate CTS group determines
which other supported modes pass.
