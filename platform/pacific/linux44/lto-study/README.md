# Kernel LTO, PGO and GCC build study

Build-and-measure study of the Pacific 4.4.302 tree. **No kernel from this
study has run on a Go.** Pacific-config kernels were only built and
checked; the instruction counts come from a QEMU `virt` variant of the
same config. Nothing here is applied by `prepare.py`.

## Result

| Change | Instructions on the syscall workload | Kernel content | Memory the kernel keeps |
|---|---|---|---|
| clang ThinLTO | -0.5% | +70 KiB | -8 KiB |
| clang full LTO | -4.2% | +1,435 KiB | +2,028 KiB |
| clang full LTO at `-O2` | -9.7% | +6,888 KiB | not tabulated |
| `--gc-sections`, no LTO | not measured | -321 KiB | -20 KiB |
| GCC 16.2 | +1.3% | -205 KiB | +28 KiB |
| GCC 16.2 LTO | +1.0% | -405 KiB | +24 KiB |
| clang PGO | -13.8% | +264 KiB | +2,048 KiB |
| clang ThinLTO with PGO | -15.7% | +255 KiB | +2,044 KiB |
| clang full LTO with PGO | -28.9% | +2,020 KiB | +2,032 KiB |
| `CONFIG_DEBUG_ALIGN_RODATA` off, no LTO | not measured | +12 KiB | -1,216 KiB |

- "Kernel content" sums the text, read-only data, data and bss sections.
  "Memory the kernel keeps" is the span from `_text` to `_end` minus the
  init range, which is what stays reserved after boot. `tools/sizes.py`
  prints them as `resident_content` and `resident_span`.
- The two differ because `pacific_defconfig` sets
  `CONFIG_DEBUG_ALIGN_RODATA=y`, which pads each segment to 2 MiB. The
  baseline text ends 145 KiB below a boundary, so any variant that adds
  more text than that keeps a further 2 MiB, and savings smaller than the
  padding save nothing. See "Segment alignment" below.
- The three PGO rows are from the QEMU config. The other rows are from
  `pacific_defconfig`.
- Baseline is clang 23.1.8 at the tree's `-Os`, no LTO.
- The profile was trained on the measured workload itself, so the PGO
  rows are an upper bound that proves the pipeline. They do not predict a
  device result. See "Profile coverage" below before using any profile.
- Full LTO gains 5 to 6% on futex, pipe, `sched_yield` and open/fstat, and
  costs memory. The memory saving comes from `--gc-sections` or GCC.
- `-mcpu=kryo` shows no change. Instruction counts cannot see tuning.

## Toolchains

- LLVM 23.1.8 (kernel.org build; `llvm-profdata` from the LLVM release).
- GCC 16.2.0 with GNU Binutils 2.47.20260726 (kernel.org crosstool).
- QEMU 8.2.2.

## Sizes, `pacific_defconfig`

Bytes. Every row built without error and passed `check.py`.

| Variant | .text | .rodata | Image.gz-dtb | wlan.ko loaded | Link time | Peak link memory |
|---|---|---|---|---|---|---|
| clang baseline | 14,007,472 | 6,674,567 | 10,891,842 | 3,409,714 | 0:12 | 240 MB |
| clang ThinLTO | 14,060,720 | 6,699,807 | 10,923,723 | 3,059,368 | 1:14 | 709 MB |
| clang full LTO | 15,535,280 | 6,621,999 | 11,482,074 | 3,288,297 | 3:18 | 4.92 GB |
| baseline + gc-sections | 13,798,576 | 6,573,031 | 10,766,285 | | | |
| ThinLTO + gc-sections | 13,827,248 | 6,582,567 | 10,789,814 | | | |
| full LTO + gc-sections | 15,211,696 | 6,474,879 | 11,298,490 | | | |
| baseline `-O2` | 15,383,856 | 6,636,639 | 11,528,345 | 3,602,822 | | |
| full LTO `-O2` | 21,053,520 | 6,585,223 | 13,910,085 | 3,890,431 | | |
| GCC 16.2 | 13,826,472 | 6,630,615 | 10,318,882 | 3,593,127 | 0:21 | 295 MB |
| GCC 16.2 LTO | 13,609,272 | 6,646,367 | 10,355,406 | 3,246,449 | 2:30 | 974 MB |

The GCC LTO link memory is its largest single process; four ran at once.

## Instruction counts

QEMU `-M virt,virtualization=on -cpu cortex-a57 -smp 1 -icount shift=0`.
Percent change against the clang baseline. Baseline is the mean of three
runs, the others of two.

| Test | ThinLTO | Full LTO | PGO | Full LTO + PGO | Full LTO `-O2` | GCC | GCC LTO |
|---|---|---|---|---|---|---|---|
| futex | -0.04 | -4.96 | -15.81 | -29.90 | -11.50 | +0.57 | +0.76 |
| pipe | -0.91 | -6.03 | -19.48 | -33.67 | -12.90 | +1.01 | +1.05 |
| sched_yield | -0.06 | -5.21 | -10.64 | -27.69 | -9.91 | -1.08 | -0.85 |
| mmap fault | -0.28 | -1.49 | -12.58 | -25.11 | -4.63 | +3.53 | +3.08 |
| epoll + eventfd | -0.11 | -2.41 | -15.24 | -34.01 | -8.26 | +2.93 | +2.97 |
| clock_gettime | -0.02 | -0.02 | -2.38 | -9.34 | +0.30 | -1.02 | +0.33 |
| getppid | +0.03 | -4.98 | -1.30 | -18.16 | -21.83 | -1.76 | -1.78 |
| file read/write 4k | -0.92 | -2.54 | -9.84 | -24.11 | -6.29 | +1.35 | +1.13 |
| open + fstat | -2.17 | -5.84 | -13.44 | -35.65 | -12.29 | +0.04 | -1.54 |
| fork + wait | -1.33 | -4.79 | -10.18 | -18.94 | -11.21 | +6.16 | +1.89 |
| Total | -0.54 | -4.23 | -13.82 | -28.88 | -9.74 | +1.25 | +0.97 |

Treat differences under about 1% on futex, `sched_yield` and fork as
noise. Runs are not bit-identical because `-icount sleep=off` hangs this
kernel. Binder is not in the workload.

## Segment alignment

`CONFIG_DEBUG_ALIGN_RODATA=y` aligns the text, read-only data and init
segments to 2 MiB so the kernel image maps with block entries. The
padding stays reserved. In the baseline it is 145 KiB after the text and
about 1.1 MiB after the read-only data. A baseline build with the option
off (64 KiB alignment) keeps 1,216 KiB less. That was built and measured
with `tools/sizes.py`; it was not booted, and the cost in kernel TLB
misses at the segment edges is not measured.

## Profile coverage

The syscall workload entered 1,449 of the 54,440 instrumented functions.
A build that uses the profile as collected marks every other function
cold. In `out-virt-pgouse` the whole of `drivers/gpu/msm` (593 KiB),
`drivers/video/fbdev/msm` (1,075 KiB), `drivers/android` and the ION
driver moved to `.text.unlikely.`, because none of them runs under QEMU.
A device kernel built that way would treat the GPU, display and binder
drivers as cold code.

`tools/dropzero.py` removes the records whose counters are all zero from
a text-format profile, so that a function which never ran has no record:

```sh
llvm-profdata merge --text -o all.proftext vmlinux.profdata
python3 tools/dropzero.py all.proftext used.proftext
llvm-profdata merge -o used.profdata used.proftext
```

Any profile that does not cover the device's own drivers needs this step.

Measured with the study profile filtered this way (QEMU config):

| Build | Instructions | Kernel content | `drivers/gpu/msm` text marked cold |
|---|---|---|---|
| PGO, profile as collected | -13.82% | +264 KiB | all 593 KiB |
| PGO, filtered profile | -13.71% | +136 KiB | none |
| ThinLTO with PGO, as collected | -15.72% | +255 KiB | not tabulated |
| ThinLTO with PGO, filtered | -15.78% | +203 KiB | not tabulated |

The filter keeps the gain and halves the growth of the non-LTO build.
Code without a record is no longer cold, but it is not identical to a
build without a profile: in `drivers/gpu/msm`, 192 of 2,266 functions
changed size, 64 bytes in total, because the inliner behaves differently
once a profile is in use. To leave a directory byte-identical it would
have to be compiled without `-fprofile-use`; that was not tried.

## Off-device training workload

`facsimile/` holds a second QEMU workload and its results: Monado's service with the simulated headset and the
null compositor, an OpenXR Vulkan client on lavapipe, and binder, ashmem and sw_sync loops. It was used to train
a profile and to measure how well a profile transfers to a workload it was not trained on. Summary, kernel-mode
instructions against the no-profile kernel, all profiles filtered with `tools/dropzero.py`:

| Profile | syscall benchmark | 300 XR frames | binder | ashmem | sw_sync |
|---|---|---|---|---|---|
| syscall benchmark | -14.30% | -7.55% | -9.42% | -9.60% | -6.19% |
| Monado + Android loops | -10.94% | -10.17% | -12.39% | -13.66% | -9.83% |
| both merged | -13.75% | -10.89% | -12.70% | -13.75% | -10.11% |
| both merged, ThinLTO (against ThinLTO) | -14.98% | -12.20% | -13.55% | -15.37% | -12.93% |

About three quarters of the gain survives a workload mismatch, and the merged profile is within 0.6 points of the
better of its inputs in every column. The frame-loop column is noisy (runs of one kernel differ by up to 1.3%,
3.0% with ThinLTO). The workload cannot reach ION, the GPU driver or the display driver: `virt` has no such
devices, so those stay unprofiled. Every profile-use kernel pushes `.text` across a 2 MiB boundary in the `virt`
config, so with `CONFIG_DEBUG_ALIGN_RODATA=y` it keeps 2 MiB more for 124 to 283 KiB of content.
Details, coverage by subsystem and limits are in `facsimile/README.md`.

The merged, filtered profile is `facsimile/both-nz.proftext` (SHA-256 `b17817e776cf0460d2f332208fd4ff72a9b6ebc6e74a6eeb197aa39b1c8cefe4`; turn it into the
binary form with `llvm-profdata merge -o both-nz.profdata both-nz.proftext`). It was trained on the `virt`
configuration. Applied to `pacific_defconfig` with ThinLTO and `CONFIG_DEBUG_ALIGN_RODATA` off
(`KCFLAGS=-fprofile-use=...`), the kernel and modules build with the same four profile warnings as under `virt`.
Against the baseline of this study: `.text` +320.2 KiB (+2.34%), kernel content +298.8 KiB, memory the kernel
keeps -904 KiB (the alignment change outweighs the growth). That kernel was not booted anywhere.

The instrumented kernel and the profile-use kernel must be built from the same source: one function
(`credit_entropy_bits`) lost its profile here because the instrumented build predated five commits.

## Patches

`patches/` holds 19 patches on top of the tree `prepare.py` produces.

- 0001 to 0009: clang LTO and ThinLTO plumbing, from the Android 4.9 and
  4.14 kernels and upstream, adapted.
- 0010, 0011: clang PGO infrastructure from linux-next, with the raw
  profile writer rewritten for LLVM 23's format.
- 0012, 0013: make `--gc-sections` selectable on arm64.
- 0014: `gfp_zone()` fix. The vendor tree puts `__GFP_CMA` in
  `GFP_ZONEMASK`, which makes the zone table shift undefined. Full LTO
  with a profile folds the allocation to a null return. Found under QEMU.
- 0015: define `__cold` for clang. It was a no-op in this tree. Measured
  effect is within noise.
- 0016 to 0019: GCC LTO. With 0016 both GCC kernels have the clang
  baseline's initcall order.

## Reproducing

Set `K` to a work directory holding the prepared tree as `kernel`, the
toolchains as `llvm` and `gcc16`, and `REPO` to this repository.
`tools/mkpac.sh` and `tools/mkvirt.sh` build a variant, `tools/qrun.sh`
runs the workload in `bench/bench.c`, and `tools/qtab.py` tabulates the
logs. The scripts were moved here from the work directory and have not
been rerun from this location.

## Not done or not verified

- No kernel was booted on hardware. No module was loaded anywhere.
- `-O3`, GCC PGO and further hot/cold backports were not tried.
- The LTO profile builds used a profile trained on the non-LTO kernel.
- ThinLTO leaves `.llvm.<hash>` suffixes on symbol names in kallsyms.
- Under clang this tree's `unreachable()` falls back to an endless loop,
  for the same version-check reason as `__cold`. Not fixed.

See [PGO-DEVICE.md](PGO-DEVICE.md) for collecting a profile on the Go.

## The compiler LineageOS uses

LineageOS builds its kernels from `vendor/lineage` (`config/BoardConfigKernel.mk`, `build/tasks/kernel.mk`).
For a kernel older than 5.10 the defaults are: compile with clang (`TARGET_KERNEL_CLANG_COMPILE`),
use the AOSP prebuilt clang the platform itself uses (`LLVM_AOSP_PREBUILTS_VERSION`) unless the device sets
`TARGET_KERNEL_CLANG_VERSION`, link and assemble with LLVM (`LLVM=1 LLVM_IAS=1`), and keep the GCC 4.9
prebuilt on `PATH` for the few tools that still ask for it. The marlin device config
(`android_device_google_marlin`, `BoardConfigCommon.mk`, lineage-22.2) sets only the kernel source and
`m1s1_defconfig`, so it takes these defaults. So do wahoo and the OnePlus msm8998 config.

| LineageOS branch | Prebuilt (`build/soong`, `cc/config/global.go`) | LLVM |
|---|---|---|
| lineage-22.2 | clang-r536225 | 19.0.1 |
| lineage-23.0 | clang-r547379 | 20 |
| lineage-23.2 | clang-r563880c | 21 |

Marlin is built officially from lineage-22.2 only.

Measured here: the unmodified prepared tree with `pacific_defconfig`, built by `make.sh` with clang-r536225
(`Android (12701618, +pgo, +bolt, +lto, +mlgo, based on r536225) clang version 19.0.1`, LLD 19.0.1) from
`android.googlesource.com/platform/prebuilts/clang/host/linux-x86`, branch `android15-qpr2-release`.
It builds with 11 warnings and no error, in 14 min 23 s on 4 jobs. Against the LLVM 23.1.8 baseline of this
study its `.text` is 59.9 KiB (0.44%) larger, kernel content 67.8 KiB larger, and the memory the kernel keeps
is the same. It was not booted. None of the patches in this directory is needed to build with this compiler;
they are needed for LLVM 23 or for LTO, or they remove undefined behaviour (`gfp_zone()`); whether this compiler's code for that function is correct was not checked.

The same tree with the six stand-alone fixes (patches 0005, 0006, 0014, 0015, 0017 and 0018) also builds with
clang-r536225, with the same 11 warnings; `.text` grows by 8.0 KiB (0.06%) and the memory the kernel keeps is
unchanged. Built for the QEMU `virt` configuration it boots and completes all 20 workload steps of this study.
Neither build was booted on a Go.
