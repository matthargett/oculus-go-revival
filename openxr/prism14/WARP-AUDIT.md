# Verify each eye through lens correction

Set `PACIFIC_WARP_AUDIT=1` alongside the [warp options](LENS.md) in a
private runtime build. Use a full 1280×1440 texture for each eye, no
subrectangles and full brightness. Omit the setting in benchmark builds.
The diagnostic briefly allocates 28.125 MiB for readback and blocks the
worker for one comparison.

## First warped frame

In a dedicated diagnostic build the runtime compares tracker-adjusted rays from each eye's released texture to the first warped window buffer before presentation. Each channel uses its own lens coordinates, bilinear sampling and the recorded render-to-late quaternion. The comparison covers 73,728 sample positions per eye. Hashes and lit counts cover every RGB pixel. Each eye must have mean absolute error below two code values, beat the opposite source and have fewer than 1% of channel errors above eight. The output is tagged `XR_WARP_RGB`. Run `c++ -std=c++17 -O3 -I. test-warp.cpp -o "$OUT/test-warp" && "$OUT/test-warp"` with a generated `build/lens.h` for independent synthetic rotation and channel-order controls. The last two comparisons intentionally reject swapped eyes and reversed rotations.

Captures can stall presentation. Keep diagnostic readback out of performance runs. The animated frames have independent clocks. These checks cannot establish physical scanout, motion-to-photon latency, actual head motion or optical alignment through the lenses.
