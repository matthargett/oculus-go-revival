# Compare rectangular and Bresenham coverage

This independent APK uses the private line experiment. It does not
call a browser, use screenshots or require a compositor. From the parent
directory use the same prerequisites and output key as the provoking
vertex test.

```sh
bash build.sh "$PRIVATE" --lines
```

Stage linesample.apk at /data/local/tmp/apks/linesample.apk in the
Android 14 RAM guest and run line/run.sh as its shell. Require
`PacificLineTest result=PASS`, six zero-error records and no refusal.
The loader must report both tested features through the core and KHR
queries and supply the line extension command slot.

Each trial interleaves 24 draws in a 6 × 4 array. Three pipelines in a
single batch select default rasterization with default shading, Bresenham
with FIRST and Bresenham with LAST. Two red and green vertices at
(4, 5) and (28, 19) in each 32 × 32 cell produce a slope of 14/24. Odd
rows reverse the vertices using an index buffer. Diagonal lines separate
the two coverage rules without a tie at pixel centers.

| Mode | Direct color | Reversed color | Lit pixels per line | Lit pixels per trial |
| --- | --- | --- | --- | --- |
| Default on this driver | red | green | 28 | 224 |
| Bresenham FIRST | red | green | 24 | 192 |
| Bresenham LAST | green | red | 24 | 192 |

The default reference tests perpendicular distance to the segment with
rectangular end caps. The Bresenham reference tests the nearest row at
each of the 24 column centers. Exact coordinates, colors, blank pixels
and alpha are checked on the CPU after a transfer and a GPU fence.
Lists use a static width of 1. Strips set the same width dynamically.
Linked, instance and device entry points each run both paths. These are
strict expectations for this one driver and geometry. The separate CTS
group determines which other supported modes pass.
