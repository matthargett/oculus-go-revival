# Off-device training workload for kernel PGO

A QEMU workload that looks more like an OpenXR frame loop than
`bench/bench.c` does, used to train a clang PGO profile and to measure how
well profiles transfer between workloads. **Everything here ran under QEMU
`virt` only. No kernel from it has run on a Go.**

## What runs in the guest

- Debian 13 (trixie) arm64 userland, glibc 2.41, on the 4.4.302 `virt`
  kernel. Root is an ext4 image on virtio-blk.
- `monado-service` 25.0.0 (Debian package) with the simulated HMD driver
  (`SIMULATED_ENABLE=1`) and the **null compositor**
  (`XRT_COMPOSITOR_NULL=1`, read in
  `src/xrt/targets/common/target_instance.c`).
- Mesa 25.0 lavapipe as the Vulkan driver for service and client.
- `xrloop.c`: an OpenXR client using `XR_KHR_vulkan_enable2` that submits a
  fixed number of stereo projection frames through Monado's IPC socket.
- `hello_xr -g Vulkan2` from the OpenXR SDK package, for 20 s, in training
  runs only. It has no frame limit, so it is not used for measurement.
- `andtests.c`: binder, ashmem and sw_sync loops with plain ioctls.
- `faxinit.c`: PID 1. It runs the steps, resets and dumps the PGO counters
  (training) or reads the kernel-only instruction counter around a window
  of 300 frames (measurement).

Limits of the stand-in:

- The null compositor paces at 20 Hz with 320x240 views and never touches
  the submitted images. The main compositor was tried and cannot start
  without a display: it logs `Failed to connect to Wayland display` and
  `Could not open X display`, and the session fails. Running it under Xvfb
  was not tried.
- Monado reports `external_fence_fd: false` and
  `external_semaphore_fd: false` on lavapipe, so no fence file descriptor
  crosses the IPC socket. Swapchain images do cross it as file descriptors:
  the training run passed descriptors over the socket 14 times and called
  `memfd_create` 16 times.
- All rendering is user-space CPU work. Nothing here reaches a GPU, display
  or ION driver: `/dev/ion` does not exist on `virt` because the msm ION
  driver needs its device tree node. There is no ION test.
- Per submitted frame the client makes about 18 IPC round trips
  (`sendmsg` + `recvmsg`) and about 30 `futex` calls (from `strace -c`,
  `fax.strace=1`).

## Kernel configuration

No kernel option was changed. All kernels use the `virt` config that
`tools/mkvirt.sh` produces. Only the QEMU command line differs from
`tools/qrun.sh`: 2048 MB of memory, two virtio-blk disks (root image,
profile output) and `root=/dev/vda rootfstype=ext4 ro init=/fax/faxinit`.
Training runs use `-smp 4 -accel tcg,thread=single` without `-icount`;
measurement runs use `-smp 1 -icount shift=0` like `tools/qrun.sh`.

## Profile coverage

Functions with a non-zero counter (`cover.py`), of 54,440 instrumented.

| Group | Functions | Syscall profile | Monado only | Monado + Android | Merged |
|---|---|---|---|---|---|
| scheduler | 873 | 151 | 247 | 250 | 251 |
| futex | 43 | 17 | 17 | 17 | 17 |
| epoll | 30 | 16 | 16 | 16 | 16 |
| unix sockets | 75 | 0 | 30 | 30 | 30 |
| shmem/memfd | 68 | 22 | 30 | 32 | 34 |
| binder | 159 | 0 | 0 | 57 | 57 |
| ashmem | 14 | 0 | 0 | 7 | 7 |
| sync | 74 | 0 | 0 | 30 | 30 |
| ion | 218 | 0 | 0 | 0 | 0 |
| kgsl/adreno | 1,116 | 0 | 0 | 0 | 0 |
| mdss | 1,652 | 0 | 0 | 0 | 0 |
| all | 54,440 | 1,449 | 2,176 | 2,336 | 2,549 |

"Monado + Android" is the training run used for the kernels below
(400 + 30 frames of `xrloop`, 20 s of `hello_xr`, 200,000 binder round
trips, 10,000 ashmem and 30,000 sw_sync iterations). "Monado only" is a
second run without `andtests`. Static inline helpers from headers count in
the file that includes them.

- The workload cannot reach ION, kgsl/adreno or mdss. Those drivers have no
  device on `virt`.
- binder, ashmem and sync are reached only by `andtests.c`.
- The Android tests supply about 89% of the total count of the training
  profile (664.6 M against 70.1 M for the Monado part alone).
- With four emulated CPUs the multi-core scheduler paths run:
  `scheduler_ipi` 428,182 times, `load_balance` 140,612, `set_task_cpu`
  2,440.

## Transfer matrix

Kernel-mode instructions (`perf_event_open`, `exclude_user`), percent change
against the kernel without a profile, spread over the runs in parentheses.
QEMU `-smp 1 -icount shift=0`. All profiles have their all-zero records
dropped (`dropzero.py`), and all were trained on the non-LTO instrumented
kernel.

- `syscall`: sum of the ten tests of `bench/bench.c`.
- `xr_frames`: 300 submitted frames of the Monado loop, service and client.
- `xr_setup`: service start to the 30th frame.
- `binder`, `ashmem`, `sw_sync`: 20,000, 2,000 and 5,000 iterations.

No LTO:

| Profile | syscall | xr_frames | xr_setup | binder | ashmem | sw_sync |
|---|---|---|---|---|---|---|
| none (instructions) | 1,392,694,022 | 138,783,842 | 201,975,587 | 400,273,373 | 112,631,246 | 125,777,312 |
| none, spread % | 0.58 | 1.06 | 0.30 | 0.05 | 0.15 | 0.48 |
| syscall | -14.30% (0.00) | -7.55% (1.33) | -9.30% (0.44) | -9.42% (0.03) | -9.60% (0.18) | -6.19% (0.75) |
| Monado + Android | -10.94% (0.55) | -10.17% (0.88) | -11.81% (0.62) | -12.39% (0.07) | -13.66% (0.24) | -9.83% (0.27) |
| both merged | -13.75% (0.41) | -10.89% (0.21) | -11.91% (0.95) | -12.70% (0.04) | -13.75% (0.32) | -10.11% (0.55) |
| Monado only | -11.59% (0.03) | -9.70% (0.51) | -13.09% (0.57) | -9.25% (0.11) | -13.05% (0.08) | -6.26% (0.66) |

ThinLTO, against ThinLTO without a profile:

| Profile | syscall | xr_frames | xr_setup | binder | ashmem | sw_sync |
|---|---|---|---|---|---|---|
| none (instructions) | 1,383,039,080 | 137,505,173 | 200,020,606 | 398,796,133 | 111,099,432 | 124,471,896 |
| none, spread % | 0.23 | 0.31 | 0.67 | 0.10 | 0.20 | 0.88 |
| syscall | -15.56% (0.77) | -8.64% (0.54) | -11.06% (0.41) | -10.14% (0.08) | -10.61% (1.33) | -7.22% (0.71) |
| Monado + Android | -12.42% (0.38) | -11.55% (3.01) | -12.75% (0.79) | -13.21% (0.03) | -15.56% (0.25) | -12.50% (0.29) |
| both merged | -14.98% (0.21) | -12.20% (1.96) | -13.00% (1.24) | -13.55% (0.06) | -15.37% (0.34) | -12.93% (0.59) |

- Runs: four per kernel for the Monado columns and three for `syscall`
  (three and two for the Monado-only profile).
- ThinLTO without a profile is 0.4 to 1.4% below no LTO without a profile
  in every column.
- About three quarters of the gain survives a mismatch. Measured on the
  frame loop, the syscall profile gives -7.6% and the matching profile
  -10.2%. Measured on the syscall benchmark, the Monado + Android profile
  gives -10.9% and the matching profile -14.3%.
- binder gains 9.4% from the syscall profile and 9.3% from the Monado-only
  profile, neither of which ran binder. Training on binder adds three
  points.
- The merged profile is within 0.6 points of the better of its two inputs
  in every column.
- `xr_frames` is noisier than the other columns. The loop idles between
  frames. Runs of one kernel differ by up to 1.3% without LTO and by up to
  3.0% with ThinLTO, where two kernels each had one run 1 to 3% above their
  other three. Do not read differences under one point in that column.
- All kernels booted and gave the same functional output in every run
  (330 frames submitted, the same binder, ashmem and sync results).
- clang warns `Profile in binder_ioctl_write_read partially ignored,
  possibly due to the lack of a return path` in the builds whose profile
  contains binder, and the same for `worker_thread` and
  `generic_make_request_checks`. The cause was not investigated.
- One function, `credit_entropy_bits`, loses its profile in every build
  that uses the new profiles (`hash mismatch`, 157 counts discarded). The
  instrumented kernel was built before the `__cold` commit and the later
  ones. An instrumented `random.o` compiled from the current tree carries
  the hash the profile-use build expects; the old one carries the hash in
  the profile. Rebuild the instrumented kernel before the next training
  run.

## Sizes

`tools/sizes.py`, bytes. `CONFIG_DEBUG_ALIGN_RODATA=y` aligns the segments
to 2 MiB.

| Kernel | .text | resident_content | vs none, KiB | resident_span | vs none, KiB |
|---|---|---|---|---|---|
| no profile | 14,064,816 | 27,082,709 | | 28,348,416 | |
| syscall profile | 14,237,024 | 27,209,725 | +124.0 | 30,445,568 | +2,048 |
| Monado + Android profile | 14,286,144 | 27,258,837 | +172.0 | 30,445,568 | +2,048 |
| both merged | 14,327,216 | 27,299,973 | +212.2 | 30,445,568 | +2,048 |
| Monado only profile | 14,360,400 | 27,333,429 | +244.8 | 30,445,568 | +2,048 |
| ThinLTO, no profile | 14,113,968 | 27,150,693 | +66.4 | 28,344,320 | -4 |
| ThinLTO, syscall profile | 14,282,048 | 27,277,773 | +190.5 | 30,441,472 | +2,044 |
| ThinLTO, Monado + Android profile | 14,339,360 | 27,330,981 | +242.5 | 30,441,472 | +2,044 |
| ThinLTO, both merged | 14,380,432 | 27,372,117 | +282.6 | 30,441,472 | +2,044 |

- The kernel without a profile ends its text 89 KiB below a 2 MiB boundary.
  Every profile-use kernel grows `.text` by more than that, so the reserved
  span grows by a full 2 MiB while the contents grow by 124 to 283 KiB.
- The Monado-only profile gives the largest non-LTO `.text` although it
  enters fewer functions than the Monado + Android profile. Not
  investigated.

## Reproducing

```sh
export K=/path/to/workdir REPO=/path/to/this/repository
F=$REPO/platform/pacific/linux44/lto-study/facsimile

$F/mkroot.sh                                  # $K/fax/root.img
$REPO/platform/pacific/linux44/lto-study/tools/mkvirt.sh out-virt-pgogen -e PGO_CLANG

# training: -smp 4, about 7 minutes
$F/qrun-fax.sh out-virt-pgogen fax/train.log train $K/fax/fax.profraw 3000 \
    "fax.frames=400 fax.warm=30 fax.hello=20"
llvm-profdata merge -o fax.profdata $K/fax/fax.profraw
llvm-profdata merge --text -o fax.proftext fax.profdata
python3 dropzero.py fax.proftext fax-nz.proftext
llvm-profdata merge -o fax-nz.profdata fax-nz.proftext
K=$K python3 $F/cover.py new=fax.proftext

# measurement of a kernel built with KCFLAGS=-fprofile-use=.../fax-nz.profdata
$F/qrun-fax.sh out-virt-x fax/m-out-virt-x-run1.log measure - 1800 \
    "fax.frames=300 fax.warm=30"
$REPO/platform/pacific/linux44/lto-study/tools/qrun.sh out-virt-x fax/q-out-virt-x-run1.log
python3 $F/xfer.py $K/fax base=out-virt-base x=out-virt-x
```

- `mkroot.sh` needs `mmdebstrap`, the Debian archive keyring, an aarch64
  cross gcc and e2fsprogs. It extracts packages without running maintainer
  scripts, so the host needs no arm64 emulation. `liblapack.so.3` and
  `libblas.so.3` are then missing as alternatives links; `faxinit.c` sets
  `LD_LIBRARY_PATH` for them.
- `dropzero.py` is in the work directory of the study, not in this
  repository yet.
- `fax.mode=dry` runs the training sequence on a kernel without PGO.
- Emulated kernel code is slow: one binder round trip takes about 1 ms of
  host time. The training loops are sized for that.

## Not done or not verified

- No Xvfb run of Monado's main compositor.
- No ION, GPU or display path. A device profile is still needed for those.
- One training run per profile. Run-to-run stability of the profile itself
  was not measured.
- The merged profile adds raw counts. No weighting was tried.
- The scripts were moved here from the work directory. `mkroot.sh` and
  `qrun-fax.sh` were run from this location; the reproduction block above
  was not run as one script.
