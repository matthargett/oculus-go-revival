# Compare stationary Prism captures across OS versions

Use a private working directory and the owner's Pacific calibration. The generated header, executables, raw frames and APKs contain private material. Run from `openxr/prism14` with `REPO`, `PACIFIC_MESH`, `OUT`, `STOCK` and `TRIAL` set to absolute paths. Use a C++17 compiler with zlib and a little-endian host.

Collect three time-separated captures **after** benchmark sampling with each demo focused and the headset stationary. Save Android 7.1 `screencap -p` as 2560×1440 RGBA8 PNGs. Save Android 14 `screencap` as unmodified RGBA/RGBX raw files including the 16-byte header. Verify focus before and after each series and record uptime brackets. Use the same projection and scene configuration where possible.

```sh
umask 077
python3 -B lens.py "$PACIFIC_MESH" "$OUT/lens.h"
c++ -std=c++17 -O3 -I"$OUT" verify_series.cpp -lz -o "$OUT/verify_series"
c++ -std=c++17 -O2 -I"$OUT" verify_lens.cpp -o "$OUT/verify_lens"
for d in vulkan gles dawn; do
    for i in 1 2 3; do
        "$OUT/verify_lens" "$TRIAL/$d-$i.raw" || exit 1
    done
    "$OUT/verify_series" "$STOCK/$d-"{1,2,3}.png "$TRIAL/$d-"{1,2,3}.raw || exit 1
done
```

The host maps the green channel back through each eye's calibrated triangles to a common 1280×1440 projection. It matches 64×64 foreground blocks, requires positive disparity to dominate, and checks swapped and duplicated controls. Each eye must change by more than eight green levels at over 0.5% of its pixels between adjacent samples. Green support overlap must exceed 99% using intersection over union of pixels brighter than three. Stock and the trial clip color channels differently, so compare red and blue coverage separately. Use `verify_lens` only on the trial when its shader implements independent RGB clipping.

For additional negative tests use `python3 -B controls.py "$OUT/verify_series" "$STOCK/vulkan-"{1,2,3}.png "$TRIAL/vulkan-"{1,2,3}.raw` from a private writable directory containing the script. These controls expect landscape trial inputs.

The animation clocks are independent. Screenshot checks cannot establish physical scanout, head motion or through-lens alignment.

## Compare a single post-timing capture

When there is time for only one capture, use a known-good stock PNG
and Android 14 baseline in the same room scene. Preserve their original
files and save the focused Activity name and capture uptime separately.
Both raw readers accept a native 1440×2560 panel or a 2560×1440 surface.
The 16-byte header must identify RGBA8 or RGBX8.

```sh
"$OUT/verify_lens" "$TRIAL/vulkan-1.raw"
"$OUT/verify_series" --single "$STOCK/vulkan-1.png" \
    "$BASELINE/vulkan-1.raw" "$TRIAL/vulkan-1.raw"
python3 -B test_portrait.py "$OUT/verify_series" \
    "$STOCK/vulkan-1.png" "$BASELINE/vulkan-1.raw"
```

The orientation control requires a landscape baseline. The single-capture
check still rejects duplicated and swapped eyes, low coverage overlap and
weak foreground disparity. Rotating an entire image 180° can preserve the
sign of horizontal parallax because it also exchanges the eyes. To catch
this case the checker looks for the pavilion's two illuminated rings in
the upper region of each corrected eye. Use a resting headset facing the
sculpture. A different pitch, exposure or scene can invalidate the check.

The optional conversion below writes a new, uncompressed landscape
screencap for tools that require that layout. For landscape coordinate
(x, y) the portrait sample is at (1439 − y, x). The conversion moves
whole four-byte pixels without resampling and retains format and dataspace.
It refuses to overwrite an existing output.

```sh
"$OUT/verify_series" --landscape "$TRIAL/vulkan-1.raw" "$OUT/landscape.raw"
```

The edge report measures green transitions in the lower floor area
(x 160–1119, y 1176–1383) of the 1280×1440 inverse projection. For each
axis it samples every fourth scanline, requires a contrast of at least
32 codes between two nearly flat plateaus and rejects strongly slanted
edges. It interpolates the 20% and 80% crossings and reports the 25th,
50th and 75th percentiles of the width in pixels. A narrower transition
can indicate sharper detail or more aliasing. The result depends on pose,
contrast, animated shadows, silhouettes, shading and resampling. Compare
the same eye and axis and include the counts. A single frame cannot test
motion stability, staleness over time, optical resolution or scanout.
