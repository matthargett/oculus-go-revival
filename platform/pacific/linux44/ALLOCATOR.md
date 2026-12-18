# Sailfish graphics allocation under Android 14

The Go's 7.1 libraries cannot supply native Android 14 hardware buffers.
This test adds just the matching 64-bit HIDL graphics services, drivers
and dependencies to the [framework lab](FRAMEWORK-LOOP.md). Build the
volume from the two pinned partition images. Keep the results private.

```sh
python3 -B stage_display.py "$SYSTEM_IMG" "$VENDOR_IMG" "$PRIVATE/stage/framework.json" \
  "$PRIVATE/display" --readelf "$TOOL/llvm-readelf"
python3 -B audit_symbols.py "$SYSTEM_IMG" "$VENDOR_IMG" "$PRIVATE/stage/framework.json" \
  "$PRIVATE/display/dependencies.json" --readelf "$TOOL/llvm-readelf"
bash ahb/build.sh "$PRIVATE/ahb-gl"
"$TOOL/aarch64-linux-android34-clang" -O2 -mcpu=kryo ahb/vkinfo.c -lvulkan -o "$PRIVATE/vkinfo"
"$TOOL/aarch64-linux-android34-clang" -O2 -mcpu=kryo ahb/eye-buffers.c -landroid -o "$PRIVATE/eyes"
```

Use the normal temporary recovery image builder with
`--framework full --kgsl "$FIRMWARE" --allocator "$PRIVATE/display/display.sqfs" --hold 150`.
Keep the system EGL wrappers from Android 14 in the framework. The GPU
volume is 11,538,432 bytes, 25 files. The older allocator-only volume
is an offline comparison and cannot be substituted. Both volumes are
copied to sealed anonymous files and checked before mounting. Only
the two Binder managers and graphics allocator start. They run as
UID 1000 with a limited set of device nodes. The composer stays inactive.
The service processes have no framebuffer access.

Use this short command file as apptest/run in the framework test.
Place its executables in /data/local/tmp and push display.sqfs to
/data/local/tmp/display.sqfs **before** framework.sqfs. The timer runs
from boot. Inspect /data/local/tmp/log-1 for the per-test results.

```sh
set -e
cd /data/local/tmp
./vkinfo
./eyes
./ahb-gl
./ahb-gl --ahb-array
```

The Go reported Vulkan 1.1.87 with multiview and Android hardware buffer
external memory. The independent CPU write and readback covered all
pixels in two simultaneous 1280×1440 buffers. The [GPU checks](ahb/AHB-GL.md)
verified GLES rendering into the real buffers and multiview on a native
two-layer allocation. All 14,745,600 comparisons matched, including two
direct passes. The diagnostic lshal listed the allocator but then crashed
while enumerating process details as shell. The checks here use actual
allocations and readbacks. No lshal or privileged client is required.
