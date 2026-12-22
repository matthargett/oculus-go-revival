# Verify first and last flat-shading colors

This small arm64 APK tests VK_EXT_provoking_vertex using the Android Vulkan
loader. It needs the isolated Android 14 guest and the opt-in
[format-list adapter](../format-lists/PROVOKING.md) under test. The APK
fails on a missing extension, inconsistent KHR and core feature queries,
a failed API call, a fence timeout or a single wrong pixel.

Set ANDROID_NDK_HOME, ANDROID_JAR (API 34), BUILD_TOOLS and JAVA_HOME
(JDK 17). SHADER_TOOLS may point to a directory containing glslc. Use
a temporary private output directory containing the existing disposable
guest.keystore with the Android debug password.

```sh
bash build.sh "$PRIVATE"
```

Stage provoking.apk at /data/local/tmp/apks/provoking.apk in the RAM
guest and run run.sh as the guest shell. The launch script only stages
the activity. Check the PacificPVTest log for six zero-mismatch records,
passed=6/6 and result=PASS before accepting a run. A successful package
install or launch does not imply success.

Each test creates default, first and last pipelines in one batch with a
shared cache. It alternates the pipelines in one render pass across 24
cells. Even rows draw vertices 0, 1, 2 directly. Odd rows index vertices
2, 0, 1. Indexed strips additionally discard an incomplete primitive via
restart. The expected colors are independent of the driver output.

| Draw | Default | First | Last |
| --- | --- | --- | --- |
| Direct | Red | Red | Blue |
| Indexed | Blue | Blue | Green |

The application verifies all 192 × 128 RGBA8 pixels including black
background pixels. It repeats both triangle lists and triangle strips
using linked, instance and device pipeline creation entry points. This
checks 144 draws and 147,456 pixels. Run the dedicated Vulkan CTS group
separately for other topologies and feature coverage. This APK does
not require a display swapchain, a browser or an OpenXR session.
