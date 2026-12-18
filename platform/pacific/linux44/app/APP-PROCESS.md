# Prism APK checks with Android 14 app_process64

On the Go, the Lineage 21 RAM lab ran the donor's ARM64
`app_process64` as shell UID 2000 on SDK 34. Android read all three
Prism packages, and fresh native processes linked each package's own
libraries. These are command-mode tests. No APK was installed and no
Activity or XR session was started.

## Build

Use the verified Sailfish framework image and the originating build's
authenticated recovery. Keep images, generated binaries and raw logs
private. Use trusted, locally built `prism-pixel.apk`, `prism-gles.apk`
and `prism-dawn.apk` in `$PRISM`. The native test runs shared-object
constructors. Its hash manifest detects transfer errors and does not
establish the provenance of those APKs.

Set `JAVA_HOME` to JDK 17, `D8_JAR` to Android build tools lib/d8.jar,
`ANDROID_JAR` to an SDK platform JAR for API 25 or later, and `CC25` to
the NDK aarch64-linux-android25-clang executable. Build into a new
directory outside the checkout.

```sh
sh build.sh "$PRISM" "$PRIVATE/apptest"
```

## Lab setup

The supervisor mounts the verified SquashFS tree read-only, mounts all
32 APEX payloads and supplies a dedicated linker configuration inside
the chroot. The loader needs the runtime APEX, a visible default namespace
and exported APEX namespaces including `com_android_tethering` for
connectivity JNI. The running recovery supplies the property area and
devices. All caches, classpath exports and test files live on tmpfs.

Place the built directory at `/data/local/tmp/apptest`. Set files to
0444 except `check-native`, which needs 0555. Drop supplementary groups,
GID and UID, set no-new-privileges and close privileged descriptors before
running the script as shell. The default supervisor command is

```sh
/system/bin/sh /data/local/tmp/apptest/run
```

`derive_classpath` writes the donor's ordered, SDK-filtered classpaths
to `/data/local/tmp/classpath`. The script accepts four named exports.
It starts `app_process64` with the resulting framework boot classpath.
The VM checks native Parcel I/O and resolves `android:string/ok` from
system resources. The checker expects the supervisor's final exit and
signal record in the captured output.

```sh
python3 -B verify-framework-app.py "$PRIVATE/log-1"
```

Use the same explicit flag for the script and checker when selecting
another mode.

| Mode | Manifest and package checks | Native loading |
| --- | --- | --- |
| Default or `--lite-native` | AssetManager binary XML and PackageParser.parseApkLite | Yes |
| `--assets-native` | AssetManager binary XML | Yes |
| `--full` | PackageParser.parsePackage | No |
| `--native` | PackageParser.parsePackage | Yes |

## Results and limitations

The default and `--assets-native` modes both returned exit 0 and
signal 0. All three APKs declared minimum and target SDK 25, an exported
`android.app.NativeActivity`, native library `prism` and VR mode
`vr_only`. ApkLite also verified each package name, version code 1
and SDK levels.

The ARM64 libraries were DEFLATE-compressed. The probe extracts just
the required files into a fresh RAM directory per APK. Each variant
runs in a separate helper process to avoid libraries with identical
SONAMEs being reused. The helper uses `dlopen` with immediate relocation,
then verifies each symbol's defining file through `dladdr`. All three
resolved `ANativeActivity_onCreate` in their own `libprism.so` and
`xrGetInstanceProcAddr` in their own `libopenxr_loader.so`. The Pixel
variant also resolved `vkGetInstanceProcAddr` in `libgo_vk.so`.
No entry point was called. This leaves GPU initialization, display,
frame pacing, input, audio and media services untested here.

The full parser stopped at `ActivityThread.getPermissionManager()`.
The system Binder client sent a SYST header to the recovery service
manager, which expected RECO. A compatible service manager and a real
permission service are required for that route. The lighter modes run
different framework APIs and never substitute a permission response.

## Run the actual GPU code on Android 14

Use the [verified allocator lab](../ALLOCATOR.md) and
[renderer providers](../../../../openxr/scene/full-eyes/apk/README.md).
Supply the existing Pixel and GLES APKs and the updated Dawn APK containing
the robust EGL fallback. Export the same build variables as above plus
ANDROID_NDK_HOME, HYPERXR and SCENE (the openxr/scene directory). Use
`bash build-render.sh "$PRISM" "$PRIVATE/apptest"` instead of build.sh.
Set check-native, run-vulkan and run-gles to mode 0555 in the RAM stage.
Keep other inputs read-only. Upload display.sqfs first, then framework.sqfs.
Use the [framework supervisor](../FRAMEWORK-LOOP.md).

The generated launcher requests --render. In a shell-UID Android 14
app_process64, Android's framework reads the package manifests and verifies
the entry points. For each package it extracts a private set of libraries,
executes the renderer in a fresh API 34 child with an 18-second deadline
and deletes the extraction. The Vulkan provider resolves system Vulkan
before the APK's legacy compatibility dependency. All GPU dispatch uses
the system and vendor libraries in the two verified images.

Run `python3 -B verify-framework-app.py "$PRIVATE/log-1" --render`.
Retrieve the first frames named prism-full-apk-vulkan.ppm,
prism-full-apk-gles.ppm and prism-full-apk-dawn-gles.ppm from
/data/local/tmp. Each should be 2560×1440 with the left eye first.
All three matched the independent references byte for byte.

This test exercises renderers directly. The normal Android activity
lifecycle, launcher, input routing, real XR session and scanout require
separate tests.
