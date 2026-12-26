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
  the most recent bind or push-descriptor call. It assumes that layout is
  the bound pipeline's layout and that every set index below its count is
  bound.
- Three more predicted faults share that root cause. One wrapper-side rule
  covers all four (see `reports/latent_bugs.md`).
- Fragment density map is hidden by a chip test on every chip except the
  540, in every build.

## Corrections to the reports

- `reports/latent_bugs.md` says Dawn binds every bind group, so WebGPU
  content should not reach the unbound-index fault (LB-3). That is not
  true for a pipeline that skips a group index. At the pinned Dawn
  revision the Vulkan pipeline layout gets an empty set layout at the
  skipped index and no set is ever bound there.
- Dawn's `vulkan_clear_stale_dynamic_descriptor_sets` toggle only clears
  slots that held dynamic-offset buffers. It does not cover the general
  case of the observed crash.

## Files

| Path | Content |
|---|---|
| `reports/trawl_inventory.md` | Builds found, sources, hashes, chip support evidence, compatibility facts |
| `reports/diff_chain.md` | Build-to-build differences from 415 to 502 |
| `reports/latent_bugs.md` | Predicted faults in 512.384, evidence addresses, patch bytes, wrapper rule |
| `reports/crash_sidebyside.txt` | The observed crash site in 384 and 415 |
| `reports/patch_candidates.txt` | The 24-byte patch for the observed crash |
| `reports/patch_unbound_set_384.txt` | Trampoline patch for the unbound-index fault |
| `reports/ext_gating.txt` | Extension table, chip gates and the `qgl_config.txt` mechanism in 384 and 415 |
| `reports/extdefaults384.txt`, `reports/extdefaults415.txt` | Default extension flags |
| `reports/ext_matrix_gpuinfo.txt` | Extensions advertised in public capability reports, by build and chip |
| `reports/quest1_extensions.txt` | Quest 1 extension lists from public capability reports |
| `reports/vk_changed_summary.txt`, `reports/strdiff_chain.txt` | Changed functions and strings |
| `reports/kgsl_ioctl_check.md`, `reports/kgsl_kernel_ioctls.txt` | Kernel ioctl compatibility of the 490 and 502 driver sets with the Go kernel, including sparse memory |
| `tools/` | Scripts used for the 384 to 415 comparison |
| `tools2/` | Scripts used for the wider search and the diff chain |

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
  Reachability from Vulkan entry points is a lower bound, because calls
  through function tables are not followed.
- Performance-relevant changes between builds were not decoded.
- The larger diff steps were sampled for added checks only. The fix lists
  are a sample, not a changelog.
- The Quest 1 drivers (512.529 and 512.555) and the Go's stock driver
  (512.393) were not obtained.
