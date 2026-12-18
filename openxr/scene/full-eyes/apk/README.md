# Run the renderer from each original Prism APK

A standalone build could behave differently from the APK. These providers
link the original ARM64 shared objects and use real GPU images to verify
their output. They exercise the C++ renderer boundary. They deliberately
omit NativeActivity, the XR session and timewarp. Keep the ABI, header
revision, APKs and private driver dependencies together.

Use the [GLES and Dawn instructions](GLES.md) to prepare the private
working directory from a Go system backup. The same setup serves Vulkan.
Add the original Pixel variant as follows.

```sh
mkdir -p "$OUT/libs/pixel"
unzip -j "$PIXEL_APK" 'lib/arm64-v8a/*.so' -d "$OUT/libs/pixel"
bash build-vulkan.sh "$OUT/libs/pixel" "$OUT/run-vk7"
```

Use the authenticated [recovery test](../../../../platform/pacific/linux44/LINEAGE-GPU.md)
with a private tmpfs. Supply the additional media libraries to resolve
the Pixel driver's libmediandk dependency. Keep all extracted files
outside system paths.

```sh
cd "$OUT"
adb -s PACIFICRAM push -Z libs gld go-libs extra go-bionic run-vk7 run-gl7 /data/local/tmp/
adb -s PACIFICRAM shell '
  set -e
  d=/data/local/tmp
  cd "$d"
  chmod 0555 go-bionic/linker64 run-vk7 run-gl7
  export TMPDIR="$d"
  for backend in gles dawn pixel; do
    exe=run-gl7
    if [ "$backend" = pixel ]; then exe=run-vk7; fi
    LD_LIBRARY_PATH="$d/libs/$backend:$d/gld:/vendor/lib64/egl:$d/go-libs:$d/extra:$d/go-bionic" ./"$exe"
  done'
```

The Vulkan provider checks the selected GPU and uses three separate
RGBA8 images for each eye. A fence and readback barrier protect the host
copy. Every output pixel must have full alpha and nonzero RGB. The
left/right hashes must differ and the animation must return to its
original hashes. The observed first Vulkan frame had 521,125 different
pixels. The PPM matched the independent Vulkan probe byte for byte.
The private dispatch library expects the Go's native-window bridge.
It cannot be mixed with Android 14's system implementation in one
linker namespace.

The command runs on the Go's older process libraries in a LineageOS 21
RAM boot. It does not exercise Android 14 system GPU dispatch.

## Optional frame sequence on Android 14

Build both providers with `-DPRISM_MOTION` for the separate Android 14
system-dispatch test. In a fresh RAM-only directory at
`/data/local/tmp/motion`, the Vulkan, GLES and Dawn GLES providers
publish each stereo frame as `MODE-i.ppm` after closing the whole file.
The modes are `vulkan`, `gles` and `dawn-gles`. Indices 0, 1 and 2
represent scene times 0, 1 and 0 seconds.

A separate shell process draws each frame to a SurfaceFlinger layer,
captures the display and creates the corresponding `MODE-i.ok`. Each
wait is bounded at 12 seconds. Use only one producer and consumer on a
trusted offline system. Existing outputs or acknowledgments stop the run.
The client must still compare the captures on the host. This exchange
adds file I/O and CPU readback and is unsuitable for timing XR frames.

Run `python3 -B test-motion.py` here to exercise row order, left and
right placement, frame publication, acknowledgement and stale files
with a host C++17 compiler. The normal build keeps the single preview.
