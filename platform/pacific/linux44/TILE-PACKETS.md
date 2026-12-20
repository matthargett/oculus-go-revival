# Check the Prism render path after the queue fence

The A530 driver can keep both tiled and direct render target templates
in memory. Counting every template can misclassify a direct render as
a tile spill. This offline diagnostic follows references from candidate
command streams and keeps visibility storage, tile color storage and
shader scratch separate.

Use a private capture of the test app's own CPU-visible GPU allocations
taken after its submission fence. Each file contains the little-endian
allocation bytes, named by its hexadecimal GPU base address followed by
`.bin`. Keep captures and filenames private. They may contain proprietary
shaders, textures and process data. The analyzer has no device interface
and returns only aggregate measurements.

Use the GMEM capacity in bytes from the same run's
[held counter report](TILE-COUNTERS.md). For a Go reporting 1 MiB, run

```sh
python3 -B -m unittest test_tile_packets
python3 -B tile_packets.py "$PRIVATE/capture" --gmem-bytes 1048576
```

## Interpreting the report

* Packet type, header parity, reserved bits and bounds are checked.
  A candidate must contain three consecutive valid packets. Indirect
  calls are followed one level and require an exact packet boundary.
  Counts include reused templates and can include stale ones. They
  cannot give a per-frame traffic rate or prove submission order.
* `direct` requires a draw, RB bypass, an origin-based scissor and the
  enabled system-memory MRT group used by this driver. A matching
  GMEM template in an inactive group contributes nothing.
* `modified_between_direct_calls` counts target blocks written once by
  CP_MEM_WRITE between two calls to the same draw IB within one stream,
  with bytes still equal to the write payload after the fence.
  `unique_second_layer_targets` also requires consecutive templates whose
  color and flag addresses both advance by the same layer stride. Check
  a fresh recording against repeated submissions with per-eye readback.
  Other command streams, host writes and future restores are outside this
  test. Never modify driver command memory as a workaround.
* `resolve` describes the recognized RGBA8 1× color attachment, including
  pitch times tile height and its excess over the device's capacity.
  `single_color_draw_resolve_pairs` checks the referenced bin, draw
  and resolve together for MRT0 only, single-sample raster state, matching
  pitch and no depth or stencil storage. Treat incomplete pairs, missing
  IBs or unsupported layouts as unknown. A final color store is expected.
* `vsc` joins bin-data calls to the configured pipe and size-table
  addresses. It reads each distinct mapped size entry once. Pipe lengths
  are programmed in bytes. The size field is shown in raw units because
  its unit on this driver has not been confirmed. These are visibility
  buffers in system memory. They do not consume the tile color allocation.

## Go example

Two independent RAM boots with the same native Vulkan scene and different
warp shader builds yielded identical results. Both captures had 166
CPU-visible mappings, 18 direct draw references and six still-modified
target blocks. Two unique layer-one targets matched the color and flag
stride of 1,855,488 bytes. The warp templates contained 80 single-color
draw and resolve pairs and 80 referenced stores. All 16 distinct
visibility entries were mapped and matched. Their size fields ranged
from 32 to 44 with 262,144 bytes configured per pipe.

The 384 × 640 warp tile used a 1,536-byte row pitch, for 983,040 bytes
of color storage. The measured 1,048,576-byte GMEM left 65,536 bytes
unused by that attachment. No captured color layout exceeded capacity.
This measures programmed storage. It cannot count transient hardware
overflows, detect every implicit transfer or measure register spills.

For packet and register definitions see Mesa's
[PM4 definitions](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/registers/adreno/adreno_pm4.xml),
[A5xx register map](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/registers/adreno/a5xx.xml)
and [A5xx tile code](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/gallium/drivers/freedreno/a5xx/fd5_gmem.c).

## GLES and Dawn on the GL backend

The GL command stream uses CP_SET_RENDER_MODE. In tiled mode the restore
IB referenced by CP_CONTEXT_SWITCH_YIELD supplies the RB dimensions.
The driver then calls separate indirect buffers for the fast clear,
attachment, draw and color store. `gl_clear_draw_store` requires all four
steps to agree on a tile. Bypass clears are counted separately. Direct
draws require a bypass mode and matching scissor, format and row pitch.

A GLES capture contained 72 clear-draw-store sequences at 384 × 640.
The Dawn capture contained 71 at that size and 76 at 640 × 384. Both
tile shapes use the same 983,040 bytes for color. Both captures had
16 matched visibility entries with field values 32–44 and 4,096 bytes
per pipe. GLES had six unavailable indirect references and one
unclassified resolve. Dawn had six unclassified resolves. The bounds
apply only to decoded attachments.

These explicit clears are a plausible source of extra GMEM write events.
A visibility entry or an event count alone cannot identify a spill.

## Check for visibility data near a pipe boundary

The opt-in Prism probe can include the 4,198,400-byte allocation for the
native Vulkan visibility streams. Enable `PACIFIC_PACKET_VSC=1` in the
private diagnostic build. The analyzer still works without that mapping
and reports zero mapped pipes and unknown extents when it is absent.

`visibility_extent` measures the end of the last nonzero dword in each
mapped pipe, the last 64 bytes of every pipe and the 64-byte gaps between
consecutive pipes. It compares the end with the size field under a byte
interpretation. It never prints stream bytes.

A third native Vulkan capture with this allocation included and both
GL captures gave identical observations. Across 16 pipes in each
capture the last nonzero dword ended at bytes 24–36. The size field
exceeded that by 4–8 under a byte interpretation. All 16 terminal
regions and all 15 inter-pipe gaps were zero in each capture. We saw
no evidence of a full visibility buffer. These snapshots cannot
establish the in-flight high-water mark. Active data can contain zeros,
old writes can leave nonzero bytes and the gaps have no known sentinel.
