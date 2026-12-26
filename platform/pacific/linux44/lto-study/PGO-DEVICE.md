# Collecting a kernel profile on the Go

Untested on hardware. The pipeline ran end to end under QEMU only.

## Instrumented build

Apply the series, then build `pacific_defconfig` with `CONFIG_PGO_CLANG=y`
and no LTO:

```sh
scripts/config -e PGO_CLANG
make olddefconfig
make Image.gz-dtb modules
```

- The instrumented `Image.gz-dtb` was 17,375,354 bytes against 10,891,842
  for the normal build. Check that it fits the boot partition first.
- The kernel needs about 19 MiB more memory while it runs.
- `wlan.ko` is not instrumented. Use the copy from the same build
  directory, because the module signing key is generated per directory.

## On the device, as root

1. `mount -t debugfs none /sys/kernel/debug`, if it is not mounted.
2. Start the workload and let it reach steady state.
3. `echo 1 > /sys/kernel/debug/pgo/reset`. This drops boot and warm-up.
4. Run the workload for the period to optimise.
5. `cat /sys/kernel/debug/pgo/vmlinux.profraw > /data/local/tmp/run1.profraw`
   (about 9 MB).
6. `adb pull /data/local/tmp/run1.profraw`.

Repeat steps 3 to 6 for each workload. The counters are plain increments,
not atomic and not per CPU, so some counts are lost on four cores. That is
normal for this scheme.

## On the build host

```sh
llvm-profdata merge -o vmlinux.profdata run1.profraw run2.profraw
llvm-profdata show --topn=20 vmlinux.profdata
```

`llvm-profdata` must be version 23 (raw profile format 11). The kernel.org
LLVM toolchain does not ship it; the LLVM 23.1.8 release tarball does.
Weight runs with `-weighted-input=3,run1.profraw`.

Build the optimised kernel without `CONFIG_PGO_CLANG`:

```sh
make ... KCFLAGS=-fprofile-use=/absolute/path/vmlinux.profdata
```

LTO can be combined with it.

## Rules that keep the profile valid

- Use the same compiler version for both builds.
- Use the same absolute source directory. Profile names of static functions
  contain the source path; under another path they silently get no profile.
- Keep source and config the same apart from `PGO_CLANG` and LTO. clang
  drops a function whose control flow changed and warns about it.
- Only `vmlinux` is profiled.
- Full LTO with a profile needs patch 0014. Without it the kernel cannot
  fault in anonymous pages.
