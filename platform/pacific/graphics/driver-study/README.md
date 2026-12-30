# Static study of the Adreno 5xx Vulkan driver builds

This directory records a static comparison of the Qualcomm Vulkan driver
builds that can drive the Adreno 530 (Oculus Go) and Adreno 540 (Quest 1).
It starts from build 512.384, which the Go runs today, and follows the
publicly obtainable builds up to a July 2024 build of 512.502.

Everything here comes from reading bytes. No driver file was executed or
loaded, no patch was applied, and nothing was run on a device. Treat every
fault described here as a prediction until a reproducer confirms it.

No driver binaries are stored here. The inventory lists where each build
was found, with its size and SHA-256.

## Main results

- Every 5xx-family build contains the Adreno 530 and 540 paths together.
  No 6xx-family build contains any 5xx code.
- Seven builds newer than 512.415 were found: one 512.490 and five
  512.502 builds.
- The draw-time crash seen on the Go is present, unchanged, in every
  build. The driver takes per-set data from the pipeline layout passed to
  the most recent bind or push-descriptor call and assumes that layout is
  the bound pipeline's layout.
- Two more predicted faults share that root cause (LB-2 and LB-4 in
  `reports/latent_bugs.md`). One wrapper-side rule covers all three.
- Extension settings lines in `qgl_config.txt` use the extension name as
  the key. They are applied after the chip test in 384, 490 and 502, and
  every extension support word has a writer.
- All driver settings are global to the device. Nothing in the driver is
  per application, apart from an optional profile library that none of
  the examined sets ships.
- On every A5x chip `VK_KHR_multiview` replays the subpass once per view.
  No settings line selects hardware multiview.
- The 384 driver does nothing extra when `robustBufferAccess` is enabled.
  Build 502 can turn on shader bounds code, but only for every process at
  once, through the `VK_EXT_robustness2` setting.

## Second pass with a decompiler

`reports/recheck.md` records a second pass with Ghidra 11.3.2 (headless,
static only) that resolved calls through function tables and corrected
the first pass:

- The unbound-index fault (LB-3) is withdrawn. Its three loops run only
  when the setting `HwBindlessMode` is 9, and the A5x chip routine forces
  0. Its trampoline patch is not needed.
- The settings file is read from `/data/vendor/gpu/` and then
  `/data/misc/gpu/` only. `/data/local/tmp/vulkan/` is where the driver
  looks for an optional profiler layer.
- Properties use the prefix `ro.vendor.qcom.adreno.qgl.`.
- LB-10 is in a profiling log writer, not the submit path. LB-14 is a
  layout change for three internal formats, not a divide guard.
- The entry-point lists for LB-1, LB-2 and LB-4 are complete.

Two spot checks were repeated outside the decompiler: the `cmp w11, #9`
gate at 0xf0828 in the 384 listing, and that the hashes of fifteen
extension names appear as settings keys in each of 384, 490 and 502c
that has the extension.

### Third pass: what the driver tells the hardware about buffer sizes

`reports/recheck2.md`, static analysis only. In 512.384 and 512.502:

- Storage buffers: the descriptor write stores min(range, buffer size - offset), and every draw and dispatch sends
  that size to the hardware with the buffer address, whatever features were enabled. The public register
  description for this GPU family says the hardware drops loads and stores past the programmed size. The driver
  writes the size in bytes where the open-source driver writes 32-bit words, so the effective limit is either
  exact or four times the range; only a device test can tell.
- Uniform buffers: a 64-bit address and a 16-bit size per binding. A range of 65,536 bytes is programmed as 0.
  The register bit named CONSTOOBCHECKDIS is always set; what it disables was not decoded.
- Texel fetch: no selectable out-of-range mode exists for this GPU family. Storage images always have their
  extent programmed. What the hardware does past it was not decoded.
- The shader compiler in 512.384 does read its robust-buffer-access flag (bit 5 of the third option word) and
  calls extra code when it is set, but the driver never sets it. One instruction decides it (file offset
  0xd550c or 0xd5510). That compiler path has presumably never run with this driver.
- Not obtained: any 512.555 binary. The manufacturer's final firmware for the OnePlus 5 holds 512.415.

## Corrections to the reports

- `reports/latent_bugs.md` says Dawn binds every bind group. That is not
  true for a pipeline that skips a group index: at the pinned Dawn
  revision the skipped index gets an empty set layout and no set is bound
  there. With LB-3 withdrawn this no longer leads to a predicted fault.
- Dawn's `vulkan_clear_stale_dynamic_descriptor_sets` toggle only clears
  slots that held dynamic-offset buffers. It does not cover the general
  case of the observed crash.

## Files

| Path | Content |
|---|---|
| `reports/trawl_inventory.md` | Builds found, sources, hashes, chip support evidence, compatibility facts |
| `reports/diff_chain.md` | Build-to-build differences from 415 to 502 |
| `reports/latent_bugs.md` | Predicted faults in 512.384, evidence addresses, patch bytes, wrapper rule |
| `reports/recheck.md` | Second pass with a decompiler: sparse memory, settings scope, chip routine, robustness, multiview and foveation, corrections |
| `reports/recheck2.md` | Third pass: the OnePlus 5 firmware check for 512.555 (it holds 512.415), who reported which build, and what bounds information 512.384 gives the hardware (storage buffer sizes, uniform buffer sizes, the compiler's robust-access flag) |
| `reports/ext_table_490.txt`, `reports/ext_table_502c.txt` | Per-extension default, chip gate and settings writers in 490 and 502 |
| `reports/crash_sidebyside.txt` | The observed crash site in 384 and 415 |
| `reports/patch_candidates.txt` | The 24-byte patch for the observed crash |
| `reports/patch_unbound_set_384.txt` | Trampoline patch for the withdrawn unbound-index fault, kept for reference |
| `reports/ext_gating.txt` | Extension table, chip gates and the `qgl_config.txt` mechanism in 384 and 415 |
| `reports/extdefaults384.txt`, `reports/extdefaults415.txt` | Default extension flags |
| `reports/ext_matrix_gpuinfo.txt` | Extensions advertised in public capability reports, by build and chip |
| `reports/quest1_extensions.txt` | Quest 1 extension lists from public capability reports |
| `reports/vk_changed_summary.txt`, `reports/strdiff_chain.txt` | Changed functions and strings |
| `reports/kgsl_ioctl_check.md`, `reports/kgsl_kernel_ioctls.txt` | Kernel ioctl compatibility of the 490 and 502 driver sets with the Go kernel, including sparse memory |
| `tools/` | Scripts used for the 384 to 415 comparison |
| `tools2/` | Scripts used for the wider search and the diff chain |
| `tools3/` | Ghidra query scripts, jump-table decoder and settings-name hash tools used for the second pass |

The patch bytes for 512.384 were checked against the file with SHA-256
`f6458b294b40e0d60cb89b831207969896e7082d074b357b9705543526997075`. The
original bytes match at each patch offset, and the padding used by the
trampoline patch is all zero.

## Scripts

The scripts are a record of how the reports were produced. They are small
single-purpose tools without a common entry point. Paths inside them point
at `work/`, which is ignored by git. To rerun one, place the driver files
under `work/` with the directory names the script uses (`v384/`, `v415/`,
`trawl/<set>/`) and run it from this directory:

```sh
python3 -I tools/patchgen.py
```

Driver files are untrusted input. Keep them in `work/`, keep scripts
outside it, and run Python with `-I`.

## Limits

- Function matching uses unwind-table boundaries on stripped binaries.
  Reachability from Vulkan entry points is a lower bound outside the
  functions covered by the second pass.
- Two predicted faults stay partly decoded (LB-9 and LB-11), and whether
  the 384 driver clamps uniform and storage buffer ranges is not decoded.
- Only four settings names are recovered. The rest are known by hash.
- Performance-relevant changes between builds were not decoded.
- The larger diff steps were sampled for added checks only. The fix lists
  are a sample, not a changelog.
- The Quest 1 drivers (512.529 and 512.555) and the Go's stock driver
  (512.393) were not obtained.
