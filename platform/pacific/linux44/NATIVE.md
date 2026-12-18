# Run an ARM64 graphics check in Pacific RAM

The KGSL packet test leaves an important question open. Can an ordinary
64-bit process load the driver, compile a shader and render both eyes
without the stock Android system running? This option supplies a small
Bionic filesystem for a single process. Only use trusted inputs. The
payload has direct access to the GPU driver.

Follow [LAB.md](LAB.md) for build prerequisites, firmware extraction and
recovery. Work in a private directory outside the checkout. Use a separate
directory for each test. Keep the original vendor libraries, firmware,
local images and full console private.

1. Place the ARM64 PIE in the directory as `probe`, with the Go's
   `linker64`, `libc.so`, `libdl.so` and all required ARM64 shared objects
   as regular files. Use one directory level. Keep license notices beside
   the directory. The packer supplies the directory layout in the initrd.
2. For GLES, include the Go's EGL and GLES libraries, the Adreno drivers,
   **eglSubDriverAndroid.so** and their dependencies. Check explicit
   driver loads as well as ELF dependencies. The first device attempt
   with an incomplete set could not select an EGL config. Include
   `gralloc.msm8996.so` and a second copy named `gralloc.default.so`
   for this environment without a property service.
3. Set `FW` to the private KGSL firmware directory and `PAYLOAD` to
   the staged files. Run from this directory. Use a new destination.

```sh
python3 -B test-native.py
python3 -B lab.py "$OUT" "$TREE" "$CC25" "$BACKUP" "$PRIVATE/test.img" \
    --no-display --kgsl "$FW" --native "$PAYLOAD"
```

Check the intended unlocked Pacific and both boot partition hashes before
the run. Use only `fastboot -s "$SERIAL" boot "$PRIVATE/test.img"`. The
screen can stay blank. No Android partitions are mounted by this system.
After Android comes back, compare the hashes and filter the previous
console for `pacific-lab: native`. Check the renderer's own pass conditions,
`native exit=0 signal=0` and the worker exit. A reboot alone proves nothing.

The program runs with UID and GID 2000, no supplementary groups and
`no_new_privs`. A supervisor limits this worker to 55 seconds and logs up
to 128 lines. The ramdisk must fit below the display reservation with a
2 MiB margin in both board descriptions. The native mode caps expanded
cpio below 48 MiB and compressed input at 16 MiB. If gzip misses that
limit, the builder tries XZ with CRC32 on kernels with XZ initrd support.
Other modes keep their original limits.

This isolates library loading, driver execution and offscreen readback.
It provides no Android framework, OpenXR runtime, display presentation,
tracking service, media service or audio output.
