# Prism on Android 14 recovery libraries

Follow [the RAM procedure](LINEAGE.md) and use the [watchdog fix](https://github.com/matthargett/oculus-go-revival/pull/52)
for longer runs. Prepare the private A530 firmware and native graphics
directories from [the native test](NATIVE.md). Build the
[full-eye probes](../../../openxr/scene/full-eyes/README.md) separately.

Append `--kgsl "$FIRMWARE" --egl "$GL"` to the image builder. The image
adds the eight named A530 firmware files under /vendor/firmware and the
EGL dispatchers at their absolute paths. KGSL, ION and ashmem are available
to the authenticated shell during this test. Keep untrusted clients away.

Stage binaries and their non-system dependencies under separate private
directories named vk and gld. Use the Pixel driver set for vk. For gld
omit all EGL and GLES wrappers, vendor EGL drivers, eglSubDriver and
gralloc because the image already provides them. Keep bionic in the
image. Duplicating the wrappers led Dawn to reject the context for a
missing EGL_EXT_create_context_robustness extension.

```sh
adb -s PACIFICRAM push "$PRIVATE/vk" "$PRIVATE/gld" /data/local/tmp/
adb -s PACIFICRAM shell '
  set -e
  export TMPDIR=/data/local/tmp
  for name in vk-prism go-gles go-dawn go-dawn-gles; do
    case "$name" in vk-prism|go-dawn) dir=vk;; *) dir=gld;; esac
    cd "$TMPDIR/$dir"
    LD_LIBRARY_PATH=$PWD:/vendor/lib64/egl ./"$name"
  done'
```

The Go ran all four offscreen probes and the [ART checks](art/ART-RAM.md)
within one 110-second RAM boot. Each renderer produced 1,843,200 opaque
lit pixels per eye. Dawn Vulkan and Dawn GLES matched byte for byte.
The API 34 environment used private vendor libraries. Android has yet
to present these buffers to a display service.
