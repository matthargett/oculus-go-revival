# Reuse Vulkan warp commands on the Go

A530 command recording repeatedly maps and clears CPU pages in the
Android 14 RAM guest. This optional compositor build reuses executable
commands and writes the late pose into mapped coherent memory on each
submission. The default Vulkan client still records native multiview
passes every frame.

Use the usual [private build environment](../README.md) and hold panel
timing, eye size and lighting options constant. Disable fault probes,
warp readback and timer variants. Build and run the host checks from
the private staging copy.

```sh
export USE_VK=1 USE_IMU=1 PACIFIC_WARP=1 PACIFIC_VK_REPLAY=1
export PACIFIC_WARP_AUDIT=0 XR_PERF=0 XR_GPU=0 PACIFIC_VK_FAULTS=0
python3 -B cache/test_warp.py
python3 -B cache/test_motion.py
mkdir -p build
c++ -std=c++17 -O2 test-retire.cpp -o build/test-retire
build/test-retire
./build.sh
./clients.sh
./default-runtime.sh
./verify.sh
```

The compositor caches by Android window index and left image index.
It checks both bound image views before reuse. Window and eye teardown
invalidate all recordings. The original queue ownership and presentation
semaphores still apply. A slot fence protects the descriptors, command
buffer and two 256-byte dynamic uniform ranges. Warp samples tracking
after CPU waits and cold recording. The cache lazily allocates at most
eight window indices times the configured eye buffer count. Command
buffers and descriptors stay allocated for the device lifetime.

Watch XR_REPLAY rows every 256 submissions. Recordings should plateau
in steady state. Compare per-thread CPU counters, memory and presentation
timing. Shader layout and allocation lifetime change. Rebuild with
PACIFIC_VK_REPLAY=0 for the original warp path.

## Check for a frozen eye

After the timing window, take two raw screencaps from the focused
Vulkan surface about 0.5 to 1 second apart. Keep the headset still.
The host check accepts landscape and native-panel orientations.

```sh
python3 -B cache/motion.py "$TRIAL"/vulkan-{1,2}.raw
```

The test compares green in the central half of each eye along both
axes. More than 0.5% of those pixels must change by more than eight
codes. The two change counts must agree to within a factor of four.
These thresholds apply to the illuminated Prism scene at rest. Motion
alone cannot prove stereo, correct warping or scanout. Also run the
calibrated lens and disparity checks on both frames.

## Read crop and gain directly in the Vulkan fragment stage

With command replay enabled, set `PACIFIC_WARP_UNIFORMS=1` before
building the runtime. This switch defaults to zero. The same per-eye
40-byte payload and slot fences now serve both shader stages. The CPU
converts the source rectangle to center and half extents. When fast
projection is available and enabled, only a full rectangle and a small
rotation can set the negative half-width sentinel. Exact projection
never sets it. No new allocation or descriptor update occurs per frame.

On the Go the previous flat inputs (four crop components and gain)
compiled into five local-memory varying loads per fragment. Compare
the same producer with the flag off and on, recording held A530
local-memory load and bank-conflict events. Also check each eye for
motion, correct orientation and disparity. A lower conflict count
does not by itself imply a shorter frame interval.
