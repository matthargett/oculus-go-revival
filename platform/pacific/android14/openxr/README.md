# Android 14 OpenXR discovery experiment

A runtime installed through only a broker is invisible to a default
Chromium build. In [Android ARM64 snapshot 1779132][snapshot],
[Chromium disables OpenXR content providers][flag]. The [loader][loader]
therefore looks for an active runtime file. The signed package's
`libchrome.so` contains the architecture-specific and generic manifest
names and no runtime-broker authorities.

The [pinned SDK][sdk] tries `/product`, `/odm`, `/oem`, `/vendor` and
`/system`, in that order. In each `etc/openxr/1` it checks
`active_runtime.aarch64.json` before `active_runtime.json`. Check for an
earlier entry before debugging a seemingly ignored system manifest.

## Private product experiment

Keep the product fragment out of shipping builds. It provides two
independent test steps. Neither is enabled by default.

1. In a development product defining an arm64 `libpacificxr` shared
   library, set `PACIFIC_OPENXR_LAB := true` before inheriting
   `pacific-xr.mk`. Confirm the actual library exists at
   `/system/lib64/libpacificxr.so`. An app's native namespace, its
   dependencies and SELinux domain must allow loading the library. These
   stubs supply no runtime binary or linker/SELinux exceptions. Prove this
   path with a standard-loader app without a broker or an app-bundled
   runtime. Check the process mappings and negotiation log.
2. For a separate isolated image only, also set
   `PACIFIC_OPENXR_LAB_FEATURE := true` to exercise Chromium's
   [device check][check]. The XML uses the [OpenXR 1.0 encoding][feature].
   This is a test fixture. It establishes neither conformance nor support
   for positional tracking. Do not ship a feature version before testing
   the advertised API. Verify Package Manager with
   `cmd package list features` and look for
   `android.software.xr.api.openxr=65536`.

The disposable Linux 4.4 lab can stage the manifest at
`/odm/etc/openxr/1` with its existing read-only HAL image and an overlay
for activities. Keep `vintf` and `permissions` intact. A lab-only copy can
point at a root-owned read-only bind of the verified arm64 runtime under
the guest's tmpfs `/data`. [LineageOS 21][namespaces] allows that directory
in app classloader namespaces. Never use a writable runtime or a mutable
app-provided path for global discovery.

The stock snapshot requests [OpenXR 1.0][version], [Android creation][android]
and [GLES][gles]. It still asks for [GL_SRGB8_ALPHA8][format] when the
web page uses WebGPU. A callable loader, feature declaration and GL_RGBA8
swapchains alone cannot establish a successful WebXR session.

Run `python3 -B test_profile.py` with Make to check the off, manifest-only
and manifest-plus-feature variants. This exercises the make fragment and
file contents. App discovery still requires an actual image and client.

[snapshot]: https://storage.googleapis.com/chromium-browser-snapshots/Android_Arm64/1779132/REVISIONS
[flag]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/openxr/BUILD.gn#L12-L22
[loader]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/openxr/src_overrides/src/loader/manifest_file.cpp#L685-L705
[sdk]: https://github.com/KhronosGroup/OpenXR-SDK/blob/57af7fc61f9f2d492580cb28aab6d0ea59d8d417/src/common/platform_utils.hpp#L349-L363
[feature]: https://developer.android.com/develop/xr/openxr/get-started
[check]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/public/java/src/org/chromium/device/vr/XrFeatureStatus.java#L18-L20
[namespaces]: https://github.com/LineageOS/android_art/blob/lineage-21.0/libnativeloader/library_namespaces.cpp#L72-L78
[version]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/openxr_platform_helper.cc#L159
[android]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_platform_helper_android_statics.cc#L15-L20
[gles]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#L79-L82
[format]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#L200-L220

## Pacific hardware test

In a temporary Go guest, stage the same architecture-specific manifest
under /odm/etc/openxr/1. Point it at a private, root-owned copy of the
arm64 library bound read-only at /data/pacific-openxr/libpacificxr.so.
This exercises Android discovery without relying on a production linker
namespace change. Package Manager listed the feature as 65536. Neither
broker nor the runtime APK was installed. Both Khronos hello_xr APKs and
the unmodified CTS fell back to the ODM manifest, negotiated interface
version 1 and entered the runtime. The two samples created their own
child surfaces. The system library path in the product fragment still
requires a real product build and policy test.
