# P3 • Prism on native Dawn with OpenXR IPC

Private experiment based on revision `a6cef6458cf217f1f628d7ec1fb9519e41791144`.
This is an opt-in Android 14 arm64 client. It reuses the regular IPC activity,
the Khronos loader, the project’s existing Vulkan queue and eye bridge, and
P5's adapted WGSL. It does not package an OpenXR runtime, GPU driver or
compositor. Its system runtime must expose `XR_KHR_vulkan_enable2` and
mutable RGBA8 sRGB color swapchains with UNORM attachment views.

## Rebuild

From the checkout root use an absolute, fresh private output directory.
Source verification requires Bash, patch, sed and shasum. The script copies
inputs to scratch, applies the regular IPC guest diff, applies the P3-only
changes, then checks the staged files against the measured sources.

```sh
out="$HOME/P3-out"
bash openxr/scene/ipc/p3/build.sh "$out" --source-only
```

For packaging, set these environment variables to absolute paths.

|Variable|Required input|
|---|---|
|ANDROID_NDK_HOME|NDK 30.0.16248370 with the API 34 arm64 compiler|
|ANDROID_JAR|Android SDK platform 34 android.jar|
|BUILD_TOOLS|SDK tool directory with aapt2, zipalign and apksigner|
|JAVA_HOME|JDK for the Android signing tools|
|OPENXR_INCLUDE|Header root containing openxr/openxr.h and openxr/openxr_platform.h|
|KHR_LOADER|Extracted arm64-v8a libopenxr_loader.so from the Khronos 1.1.65 Android AAR|
|P3_KEYSTORE|Local test keystore with a single signing identity. apksigner prompts as needed.|
|DAWN_BUILD|Directory with the pinned Dawn release archive extracted, headers and license|

Use the existing Dawn fetcher if the local kit is missing. It needs Python 3
and downloads the pinned third-party release. The build itself is offline.
These commands use the current checkout root as the working directory.

```sh
export DAWN_BUILD="$out/dawn"
mkdir -p "$DAWN_BUILD"
fetch="$PWD/openxr/scene/dawn/fetch.py"
(cd "$DAWN_BUILD" && python3 -B "$fetch" demo)
bash openxr/scene/ipc/p3/build.sh "$out"
```

The measured kit used Dawn `8160642ae8abc4f428f909e7d8aecfda7bd05dcb`,
release v20261215.210404. The browser series pins `08ce7086`. The recipe
also needs zip. It fails before linking on mismatched source, loader,
Dawn archive or license. The APK contains the Dawn license. No key,
external dependency or generated binary is included in this source patch.

## Launch on a supervised IPC guest

Install the signed `p3.apk` into the running disposable guest. The measured
launch used the following Android shell command.

```sh
cmd activity start -W --user 0 -n org.gorevival.prism.p3/android.app.NativeActivity \
  --ei inner 768 --ei center 10 --ei linear 0 --ei check 2
```

**Pass inner 768 explicitly.** The common IPC default is 1280 without
a property override. The P3 renderer only accepts 768 and 640. The
measured case draws 768 × 864 lighting and GI and resolves to two
1,280 × 1,440 eyes. It uses one sample per pixel and six passes.
Check mode 2 requests transfer-source swapchains, verifies frames 8 and 28
and then continues. Those two captures precede scoring. Mode 1 ends after
30 frames and mode 0 omits inspection. The continuing activity has a
420 s internal window after its initial warm-up. Stop the app after the
external harness ends its own measurement.

Expected logs include `monado-ipc-client`, a Prism client PID in the service,
`Dawn Vulkan ready: enable2 matched instance, device, graphics queue`,
`DVK acquired swapchains n=3/3 WGSL validation errors=0` and two
`DVK acquired XR eyes` lines with `ok=1` in mode 2.

## Identity of the measured artifacts

|Artifact|SHA-256|
|---|---|
|Signed P3 APK|ec6dd856ebba2b18795c62877ac8b600b7fcd1f6d5539a08ac98aa4491c8d1af|
|libprism.so|58055afd95b422981588d5562b12f543d64ba7d824abf97990e770d260f830a1|
|Khronos loader|49a3cb45735a23e596711ba3127e407cd34a0ce2ed09dbd4f1d1839006b96d0f|
|System Monado service APK, same as P2|5cb0fbd4245c4f14f5f0bc915c67ea957817ebade817b750a83c8abbc7f14ab4|

The signed hash identifies that one lab build. Signing identities, build
paths, tool versions and ZIP timestamps can change the package hash.
The staged source checks are independent of those differences.
