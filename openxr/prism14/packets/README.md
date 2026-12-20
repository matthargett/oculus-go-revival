# Capture the Prism client's Adreno programs

Use this diagnostic only for a disposable RAM guest containing test assets.
It copies CPU-visible KGSL mappings of **this process**, which can include
application data, textures, compiled code and addresses. Keep the directory
private and out of version control. Do not share raw mappings, use this on
a personal account, or collect another app's mappings.

From the Prism 14 directory, use the usual client build environment and
the same resolution, lighting and timing options as the comparison build.
Run the pressure control separately. It replaces the Vulkan APK in the
build output directory.

```sh
python3 -B packets/test_probe.py
PACIFIC_PACKET_PROBE=1 ./clients.sh gles vulkan dawn
# After collecting those three runs
PACIFIC_PACKET_PROBE=pressure ./clients.sh vulkan
# Keep the pressure report and APK separate from the relief control
PACIFIC_PACKET_PROBE=relief ./clients.sh vulkan
python3 -B packets/test_pressure.py
```

The default is `0` and builds the ordinary clients. The diagnostic
settings cannot be combined with GPU timing, page-fault or scene
replay instrumentation. The preparation script edits only build copies.
Use fresh build output directories for separate experiments.

## Collect a snapshot

In the disposable guest, launch one client and allow it to draw at least
12 frames. On frame 12 it waits for the Vulkan producer fence or finishes
the GLES commands (including Dawn's OpenGLES backend). It then attempts
one snapshot. Exclude the diagnostic frame and its neighbors from timing
analysis. Nothing here serializes other contexts or traces GPU execution.

Watch for `XR_PACKET complete=1` and inspect the count of omitted
mappings. The helper creates a new directory named `prism-kgsl` beneath
`ANativeActivity::internalDataPath`. It refuses to reuse an existing
directory. The directory is private to the app, with files created
exclusively and without following links. It reads only readable shared
non-executable mappings of `/dev/kgsl-3d0` listed by `/proc/self/maps`.
Limits are 512 files, 2 MiB per mapping, 32 MiB total and 32,768 map lines.
Set `PACIFIC_PACKET_VSC=1` during the diagnostic build to allow a single
4,198,400-byte mapping within that same total budget. This is the observed
size of sixteen Vulkan visibility streams plus one page. The size match
alone does not prove its contents. Leave the option off for shader-only
runs. An incomplete scan or failed write suppresses the completion marker.

Use privileged access **inside the guest's mount namespace** to copy
only this app's `prism-kgsl` directory into a new private host directory
with a restrictive umask. On user 0 check the app's internal files under
`/data/user/0/org.gorevival.xr14.vulkan/files` for Vulkan, substituting
`gles` or `dawn` for those clients. Ordinary ADB shell access to the host
namespace may not see those files. The helper does not relax permissions,
publish a provider or export the capture to shared storage. Verify
`complete.txt` and the number of binary files before analysis.
Start a new guest for the next collection to avoid mixing runs.

The optional [host parser](../../../platform/pacific/linux44/SHADER-ISA.md)
reports private accesses and varying loads. Discard the raw snapshots
after inspection. Do not distribute these APKs.

## Positive controls

Only the three-vertex fullscreen draws use modified code. The multiview
vertex shader fills 128 floats and dynamically indexes that array. This
tests private memory access independently of register pressure. The
resolve vertex shader builds 281 dependent scalar values and consumes
them in reverse order without an indexed array. A compiler may spill,
recompute or transform them. Check the generated ISA and private allocation
before calling either a spill. Both controls feed clip-space depth within
the valid range, leaving XY, UV and the fragment programs unchanged.

### Recompute the prefix

The relief control keeps the indexed-array test unchanged. In the
resolve vertex shader it consumes the upper 161 values first and then
recomputes the initial 120 values before finishing the same reverse-order
reduction. The recomputation depends on the current accumulator. Every
step takes the fractional part of a finite nonnegative input, so converting
the accumulator to an integer produces zero and preserves the vertex ID.
Both paths use the same precise FP32 expressions.

Run `test_pressure.py` with `SHADER_TOOLS` set to the pinned compiler
directory. It validates optimized SPIR-V and checks all three vertex IDs.
The expected peak of simultaneously live fractional results falls from
281 to 161. Each multiply, add and fractional-part count rises from
561 to 681, plus conversion and index arithmetic. This deliberately trades
extra computations for lower peak register demand. Use the ISA reports
to compare private accesses on each device. These control shaders are
synthetic and cannot establish frame-rate gains for normal content.
