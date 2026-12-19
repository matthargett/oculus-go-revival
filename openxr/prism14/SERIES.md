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
