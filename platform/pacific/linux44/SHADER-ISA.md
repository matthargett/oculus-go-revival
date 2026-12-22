# Measure A530 shader private accesses

A spike in local memory traffic can come from flat shader inputs.
The diagnostic pairs shader processor state with actual A5xx programs in
the same app snapshot. It can distinguish private memory from local
varying loads without changing the driver or accessing live registers.

Use a [Prism test build](../../../openxr/prism14/packets/README.md) in the
isolated RAM guest. Keep every capture in its own private local directory.
The probe copies CPU-visible mappings and necessarily misses allocations
that are inaccessible or above its size limit. Exclude the capture pause
from timing. From this directory run

```sh
python3 -B -m unittest test_isa
python3 -B isa.py "$PRIVATE/client-capture" > "$PRIVATE/report.json"
```

The parser is specific to the A530 and the observed driver. It consumes
the same files as `tile_packets.py`. Its JSON excludes GPU addresses and
program bytes. A row with `reason` is incomplete and sets a nonzero exit
code. No recognized shader objects is an error. Verify coverage against
the expected shader stages and render passes before interpreting zeros.

## Interpretation

* Each row corresponds to one vertex or fragment shader object in candidate
  PM4 runs. A vertex program may have a separate binning variant. Duplicate
  hashes indicate identical bytes through the terminal END. Command buffers
  may retain stale state. A snapshot alone does not measure execution counts.
* `slots` counts static 64-bit slots through END, including NOPs. `groups`
  includes zero padding to 16 slots. The parser first bounds the program by
  the next object or mapping end. It also checks the start of the indirect
  constants when present in this region, recorded as `constants_boundary`.
  The observed Vulkan binaries have a single END followed by padding up to
  this boundary. HLSQ instruction length alone was inconsistent on this
  driver. The parser rejects ambiguous ENDs and unexpected layouts.
* `arithmetic` counts selected full-precision input opcodes, expanding the
  instruction's repeat modifier. See Mesa's [category 2](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/isa/ir3-cat2.xml)
  and [category 3](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/isa/ir3-cat3.xml)
  definitions. A static count measures generated code. The MAD mnemonic
  alone does not establish rounding behavior or execution time.
* `full` and `half` are encoded register footprint fields from
  `SP_{VS,FS}_CTRL_REG0`. They describe allocated register ranges. Peak
  live scalar values, occupancy and spill counts need separate evidence.
* `pvt_per_item` and `pvt_total` are programmed private bytes per item and
  per shader processor respectively. GLES can omit both register writes.
  Such sizes appear as `null` and cannot establish private allocation. An
  independent count of validated instructions is still possible.
  `counts.ldp` and `counts.stp` are
  static private load/store sites. All four values zero is evidence against
  a spill to private memory in the captured body. A positive count can
  equally reflect an indexed array declared in the shader. The pressure
  control includes separate indexed and register-only tests for this reason.
* `ldlv` loads a local varying. `ldl/stl` and `ldlw/stlw` use other local
  paths. `sites` lists zero-based slot, mnemonic, scalar type, register
  operand or null, immediate offset and transfer count. These are separate
  from render-target stores to GMEM, per-bin visibility buffers, hardware
  event rates and host page faults.

The decoding follows Mesa's [IR3 control instructions](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/isa/ir3-cat0.xml),
[memory instructions](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/isa/ir3-cat6.xml)
and [A5xx shader registers](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/registers/adreno/a5xx.xml).
The [Freedreno A5xx program setup](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/gallium/drivers/freedreno/a5xx/fd5_program.c)
also illustrates private memory configuration and flat integer varying loads.

## Compare encoded slots

`opcode_slots` counts selected [category 2](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/isa/ir3-cat2.xml)
and [category 3](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/isa/ir3-cat3.xml)
encodings up to END. It counts each 64-bit instruction once, including
both input widths of `cmps.f`. It excludes the alternate category 3
encoding. Unlike `arithmetic`, it leaves repeat modifiers unexpanded.
This measures static program size. A compare or select can be repeated,
skipped by a branch, or predicated. These counts cannot establish dynamic
cost, divergence, private traffic or which compiler transformation
introduced the instructions.

The `cmps.f_same_src_cond5` field is a subset of `cmps.f`. It requires
condition 5 (bits 48–50), identical 16-bit SRC1 and SRC2 fields including
modifiers, and matching source increments for repeated instructions.
When REPEAT is zero the increment bits can encode a delay. Counting a slot
once under these conditions detects the self-compare pattern associated
with NaN handling. It does not determine which source expression produced
the comparison, whether the comparison executed or how many input values
were NaN. Keep these separate from the general compare and select counts
when comparing backends.

## Check the rate against the geometry

A useful cross-check is to count one local-load event per 2×2 fragment
quad per scalar LDLV. Treat this as an empirical model specific to these
draws. For the 640×720 two-pass source at 37 Hz, both
multiview fragment programs read one flat view index. Across both eyes
that predicts `640 × 720 × 2 × 2 × 37 / 4 = 17,049,600` events/s.

The panel warp uses a regular 32×32 mesh per 1280×1440 eye. Each 40×45
cell contains two triangles. A quad crossing their diagonal contributes
to both triangles, and adjacent rows begin on alternating pixel parity.
The portrait transform rotates the grid without changing those counts.
To reproduce the count from sample centers, run

```python
for parity in (0, 1):
    triangles = [set(), set()]
    for y in range(45):
        for x in range(40):
            side = (2*x+1)*45 + (2*y+1)*40 < 2*40*45
            triangles[side].add((x//2, (y+parity)//2))
    print([len(q) for q in triangles])
```

The two orders are 246 + 234 and 234 + 246, hence 983,040 quads per
two-eye warp. At 71.883 warps/s, the five scalar crop and light loads
predict 353.319 million additional events/s. Including the two view IDs
predicts 370.369 million/s, close to the measured 370.28 million/s.
After the warp reads those uniforms directly the model predicts only the
17.050 million/s source contribution, matching the readout to the quoted
precision.

Dawn on this client uses OpenGLES. Its original resolve passed the eye
index as a flat input, causing one more LDLV across both 1280×1440
targets. The model then predicts 51.1488 million/s compared with the
measured 51.1478 million/s. The matching GLES test recorded 17.060
million/s with no flat resolve input.

This comparison is an attribution check. Different counter
windows, clipping, sampling and panel rates can change the measured rate.

## Positive control on the Go

The ordinary client and warp shaders showed zero private instructions.
The pressure control made 281 scalar values live across a reverse reduction
in the resolve vertex shader. Both resolve variants used 24 private
stores. Their 94 and 96 scalar reloads covered 376 and 384 bytes. The
private fields indicated 512 bytes per item. In contrast, the deliberately
indexed vertex array in scene and bounce compiled to one private load
and one private store site inside loops, with 1,024 bytes per item.

Three fragment programs retained their ordinary hashes and zero private
instructions while acquiring the private sizes of the paired vertex
programs. Counting nonzero allocation fields as fragment spills would
misidentify the responsible stage. Count the actual instruction sites
and check for indexed arrays in the corresponding source.

## Check for a shared allocation

A nonzero private size can occur on a stage without private accesses.
For each validated object with a unique nonzero private base, the report
checks for the same base on any validated object of the other stage in
that snapshot. The A5xx registers are SP_VS_PVT_MEM_ADDR and
SP_FS_PVT_MEM_ADDR. Only complete writes of the four consecutive
private size and address words qualify. Missing or ambiguous bases give
a null result. A false result only excludes the observed peer bases.
If a captured allocation starts there, the report includes its length
in bytes. These fields do not establish draw pairing, how often a shader
ran, occupancy, resident bytes or performance cost. Compare static LDP
and STP instructions and the matching shader hashes separately.
