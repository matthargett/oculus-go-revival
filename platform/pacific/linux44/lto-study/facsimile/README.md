# Off-device training workload for kernel PGO (draft)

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
- lavapipe does not offer sync-file fences or semaphores, so no fence file
  descriptor crosses the IPC socket. Swapchain images do, as memfd.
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

## Profile coverage

Functions with a non-zero counter (`cover.py`), of 54,440 instrumented.

<!--COVER-->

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

<!--NOLTO-->

ThinLTO, against ThinLTO without a profile:

<!--THIN-->

<!--NOTES-->

## Sizes

`tools/sizes.py`, bytes. `CONFIG_DEBUG_ALIGN_RODATA=y` aligns the segments
to 2 MiB.

<!--SIZES-->

- The kernel without a profile ends its text 89 KiB below a 2 MiB boundary.
  Every profile-use kernel grows `.text` by more than that, so the reserved
  span grows by a full 2 MiB while the contents grow by 124 to 283 KiB.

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
