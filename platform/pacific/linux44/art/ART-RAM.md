# Run ARM64 ART and Go Cinema Java code in recovery

Use the authenticated Lineage 21 RAM lab with a matching, verified
Lineage system image. Keep the donor, staging directory and all
device-specific files private. This needs no Google services or mounted
Android storage.

The stock recovery linker configuration does not export a namespace
for the shell's staged VM. Without it, this ART build aborts with
`Failed to get system namespace for loading libc.so`. The lab adds
a separate linker section for `/data/local/tmp/art/bin`, with the
default namespace visible. Keep the exact directory name. Never add
shell-writable library directories to recovery init or system services.

## Build privately

Use an expanded ext4 `system.img` with sparse filesystem holes allowed.
The extractor reads ext4 files and ZIP-contained APEX payloads without
mounting them. It expects the tested Android 14 ICU 72 layout. Prepare
Python with `dissect.extfs`, NDK `llvm-readelf`, JDK 17, Android build
tools D8 and an Android SDK platform JAR. Export `JAVA_HOME`,
`D8_JAR` and `ANDROID_JAR`. From this directory, use a fresh private
output directory outside the repository.

```sh
python3 -B stage-art.py "$SYSTEM" "$PRIVATE/art" --readelf "$TOOL/llvm-readelf"
sh build-art-dex.sh "$PRIVATE/art" ../../../../govr/cinema
```

The donor used 41 ARM64 libraries, seven DEX-bearing boot JARs, the
interpreter and ICU/timezone data. The bundle is about 67 MiB. Recovery
provides bionic. The VM runs interpreted code without loading a donor
boot image or requiring dex2oat. Its cache and scratch space live in
the lab's tmpfs.

## Check on the Go

Use only the authenticated, verified RAM recovery transport. Confirm the
shell runs as UID 2000 and that `/data` is tmpfs before pushing. Never
run the staged VM as root.

```sh
adb -s PACIFICRAM push "$PRIVATE/art" /data/local/tmp/
adb -s PACIFICRAM shell sh /data/local/tmp/art/run
adb -s PACIFICRAM shell sh /data/local/tmp/art/run --cinema
```

Require exit zero from both commands. The first loaded an independent
DEX with PathClassLoader on aarch64, passed a direct-buffer sum of
523776 and printed `PACIFIC_ART_OK`. The second ran the original
Go Cinema StereoLayout and StereoLayoutTest code. It printed
`Stereo container, name, squeeze, eye order and preview tests passed.`

These tests cover the interpreter, class loading, Java file I/O and
Cinema's layout detection. They do not launch an Activity, decode
video or exercise Android's graphics and audio services. Full app startup
also needs the framework boot class path, zygote, system_server, display
and input services. The donor's OMX service is 32-bit even when the app
is ARM64. It needs the corresponding 32-bit linker and libraries,
hardware service manager, Binder devices, allocator, ION and VIDC.
