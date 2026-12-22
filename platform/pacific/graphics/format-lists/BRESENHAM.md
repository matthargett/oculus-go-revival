# A5xx line coverage in the private RAM guest

[ANGLE's Vulkan backend][angle] requires Bresenham lines as well as
multiview before it exposes GL_OVR_multiview2. The Pacific guest's
Pixel HAL already handles Vulkan multiview. It lacks the line extension.
This isolated build tests one hardware path through the existing
[format-list and provoking vertex adapter](PROVOKING.md).

## Reproduce

Keep all inputs and binary outputs private. Start from the same display
volume, NDK and squashfs tools as the provoking vertex experiment.

```sh
bash test.sh
bash build.sh "$PRIVATE/sdm/display.sqfs" "$PRIVATE/lines/display.sqfs" --bresenham-test
python3 mapper-test.py "$PRIVATE/lines/display.sqfs" "$PRIVATE/cube-lines/display.sqfs"
```

For the tested combination add `--format-lists --bresenham-test
--mapper-cube-probe` to the isolated SDM activities guest. Use the last
volume both when constructing and when staging the guest. Omitting
`--bresenham-test` at both build and guest selection restores the
standard format-list volume. All original profile digests are unchanged.

| Volume | SHA-256 |
| --- | --- |
| Line test before mapper probe | `2e922b2417901aafe72b0c89208d1c2c7787cb0508b6e449391c1043b2425d68` |
| Line test with mapper probe | `a6adac249766d041f06fb036dede5b8da51ed27c3a99af0c10f6fabcd64119e7` |

## Driver path and limits

The [A5xx register description][su] assigns bit 13 of GRAS_SU_CNTL
(0xe090) to [line mode][modes]. The pinned ICD sets the bit at ELF
offset 0x107ea0 and mirrors it in the per-pipeline word at +0x568.
The packet builder loads that mirror at 0x10a224 and writes it at
0x10a374. The register list follows four type-4 packets and sometimes
an additional four-word record. Before returning a Bresenham pipeline,
check both streams, the list header, four register numbers and the
mirror. Clear only bit 13, keeping culling, winding, line width and
polygon offset. Preflight both line and provoking states before
committing either. The adapter leaves the vendor library unchanged.

Only [VK_EXT_line_rasterization][ext] with bresenhamLines is in scope.
The profile reports the driver's four subpixel bits. It adds no wide
line, stipple, smooth or selectable rectangular features. The required
line stipple entry point has no effect because no supported pipeline
can consume stipple state. Default line coverage remains unchanged.
This is a diagnostic profile. A register check failure is fatal to
that pipeline and disqualifies the experiment.

## Multisampled attachments

Changing only the line mode works on a single-sample target. On a
multisampled target an aliased line needs one whole-pixel coverage
decision while retaining the attachment sample count. The [Turnip
logic][turnip] shows this distinction on A6xx. The A5xx exposes
corresponding GRAS_SC, TPL1_TP and RB controls. For a 2× or 4×
Bresenham line list or strip, check the sample count in all three
RAS and DEST registers, both streams and their CPU mirrors. Then
set bit 2 (MSAA_DISABLE) of only the DEST words. This leaves the
sample-count fields, attachments, sample masks and unrelated
pipelines alone. The operation is scoped to pipeline creation.

## Evidence

Host fixtures exercise both packet layouts, a corrupt second stream
and simultaneous last-vertex changes. They passed with address and
undefined behavior sanitizers. ARM64 RAM run 264 passed the
[independent line sample](../provoking-test/line/README.md) through all
three dispatch paths. The GPU produced exactly 224 default lit pixels
versus 192 FIRST and 192 LAST per trial, with zero color, position or
background mismatches across all 147,456 pixels. Both list and strip
paths worked, including dynamic width one. Each logged update changed
0x2010 to 0x10. The provoking vertex CTS group retained 20 passes and
43 unsupported cases.

The first line CTS runner stopped its own activity during the first
shader compilation. Its truncated report supplies no conformance
evidence. Count completed cases in the QPA report instead of using
process visibility from the guest shell.

Run 265 completed all 36 cases matching
`dEQP-VK.rasterization.primitives*.no_stipple.bresenham_*`. The six
supported 1× cases passed. Both line lists and strips failed fragment
counts at 2× and 4×. Run 266 with the three DEST changes passed all
ten supported cases, with zero failures, warnings or waivers. Eighteen
required wide lines and eight required unsupported sample counts.
All 20 supported provoking vertex cases still passed. These two
groups do not establish full Vulkan conformance.

From the independent sample directory, check the 1× readbacks and
the complete line CTS report with

```sh
python3 verify.py --lines "$PRIVATE/ltest.log" "$PRIVATE/lines.timeline"
```

The checker requires every expected name and status. The truncated
264 report and four incorrect 265 results both fail this check.

[turnip]: https://android.googlesource.com/platform/external/mesa3d/+/refs/heads/main/src/freedreno/vulkan/tu_cmd_buffer.cc#868
[angle]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_caps_utils.cpp#L1314-L1318
[su]: https://android.googlesource.com/platform/external/mesa3d/+/refs/heads/main/src/freedreno/registers/adreno/a5xx.xml#1845
[modes]: https://android.googlesource.com/platform/external/mesa3d/+/refs/heads/main/src/freedreno/registers/adreno/adreno_common.xml#375
[ext]: https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_line_rasterization.html
