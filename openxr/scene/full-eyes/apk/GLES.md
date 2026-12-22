# Running the APK's Prism renderers on the Go

The earlier GPU probes compile the renderer sources directly. This test
loads the arm64 `libprism.so` and `libopenxr_loader.so` from each existing
APK unchanged. It uses the two exported OpenXR calls in the test executable
to provide the graphics requirements and three private RGBA8 textures per
eye. Prism creates the EGL context and draws. The executable checks both
outputs and requests a PPM of the first frame.

This is an offscreen C++ ABI test for these particular builds of Prism.
There is no Activity, OpenXR session, compositor, tracking or timewarp.
The separate framebuffer test can show a captured image on the panel.
An APK update that changes the C++ symbols or frame layout needs a new
ABI check. Use only local APKs and backups you trust.

## Host build

Use the same NDK and HyperXR headers as the app. Set `ANDROID_NDK_HOME`,
`HYPERXR` and `SCENE` (the path to `openxr/scene` with `full-eyes/`).
Install Python's `dissect.extfs` in a local environment. Supply the raw
ext4 backup as `SYSTEM_IMG`, an unused private directory as `OUT`, and
the original APK paths as `GLES_APK` and `DAWN_APK`.

```sh
set -eu
umask 077
python3 stock-deps.py "$SYSTEM_IMG" "$OUT"
for backend in gles dawn; do
    case "$backend" in
        gles) apk="$GLES_APK" ;;
        dawn) apk="$DAWN_APK" ;;
    esac
    mkdir -p "$OUT/libs/$backend"
    for name in libprism.so libopenxr_loader.so; do
        unzip -p "$apk" "lib/arm64-v8a/$name" >"$OUT/libs/$backend/$name"
    done
done
bash build-gles.sh "$OUT/libs/gles" "$OUT/run-gl7"
(cd "$OUT" && shasum -a 256 -c SHA256SUMS)
```

Keep all generated files private. On the tested image the extractor yielded
the following groups. It never modifies the backup.

| Directory | Files | Purpose |
| --- | ---: | --- |
| egl | 9 | Input for the recovery image builder's `--egl` argument |
| gld | 21 | Go GPU dependencies |
| go-bionic | 4 | Original linker64, libc, libdl and libm |
| go-libs | 63 | Original libandroid and remaining dependencies |
| extra | 11 | Additional libmediandk dependencies for the private Vulkan HAL |

The Go's `/system/vendor/lib64/egl/libEGL_adreno.so` differs from the file
with the same name one directory above it. The extractor uses the one in
`egl/`. The APK imports `libandroid.so`. Loading the old dependency tree
with the recovery linker failed at `android_getaddrinfofornet`. This build
selects the stock ELF interpreter by absolute path for this one process.
It requires no changes to the recovery linker, APK or either boot slot.

## RAM lab

Use the isolated recovery with the Go EGL files already in its ramdisk,
KGSL working, and a fresh tmpfs at `/data`. Stage `libs`, `gld`, `go-libs`,
`go-bionic` and `run-gl7` under `/data/local/tmp`. Ensure the interpreter
and executable are executable by shell. In the authenticated recovery
shell as UID 2000, run each backend in its own process.

```sh
set -eu
d=/data/local/tmp
cd "$d"
for backend in gles dawn; do
    TMPDIR="$d" LD_LIBRARY_PATH="$d/libs/$backend:$d/gld:/vendor/lib64/egl:$d/go-libs:$d/go-bionic" ./run-gl7
done
```

Check for `APK_GLES PASS` and `APK_DAWN_GLES PASS`. Preview export is
optional and skips existing files. Use fresh `prism-full-apk-gles.ppm` and
`prism-full-apk-dawn-gles.ppm` for comparisons. Each is RGB, 2560 × 1440,
left eye first. The old linker warned about DT_FLAGS_1 and completed both
tests. No Google services were involved.

## Observed results

In the 4.4 RAM boot with Android 14 recovery and the stock Go process
libraries, both renderers used Adreno 530 GLES 3.2. Each drew a fixed pose
with a 63.5 mm eye separation at animation times 0, 1 and 0 seconds.
Both source and target were 1280 × 1440 per eye. Every result was opaque
and nonblack. The last frame repeated the first frame's two hashes.

| APK backend | Frame 0 left / right | Frame 1 left / right | Different stereo pixels on frame 0 |
| --- | --- | --- | ---: |
| GLES | 550b0c9c / 1628876d | 26366fbc / 2866c3ba | 521,230 |
| Dawn GLES | ff35989d / ad4d466c | db3aa9bd / ab3f8a83 | 521,229 |
| Vulkan, separate provider | ffec19fc / 266057f9 | e915a59b / 12e8d6ca | 521,125 |

All three first-frame PPMs matched their corresponding standalone GPU
probe exports byte for byte. The separate panel test replayed each capture
raw and with the RGB distortion mesh, at both 60 and 72 Hz. All 12 runs
passed left/right DSI checks and recorded 90 vsync intervals each with
none outside 5% of target. These results describe scanout of staged stills.
Sustained app frame rate and motion-to-photon latency remain unmeasured.
