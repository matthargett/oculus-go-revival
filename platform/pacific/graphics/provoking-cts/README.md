# Android 14 provoking-vertex check

Use the [Google Android 14 r10 arm CTS archive](https://dl.google.com/dl/android/cts/android-cts-14_r10-linux_x86-arm.zip)
and extract the signed com.drawelements.deqp.apk. The build checks its
SHA-256 and signature and copies the unmodified arm64 library. A local
NativeActivity shell selects the original createTestActivity entry point.
No CTS binaries, test keys or vendor assets belong in the repository.

Set JAVA_HOME, BUILD_TOOLS and ANDROID_JAR for JDK 17, Android build
tools and android-34. Use a new private temporary output directory
with an expendable Android development key at guest.keystore.

```sh
bash build.sh /absolute/path/to/com.drawelements.deqp.apk /absolute/path/to/output
```

Include deqp14.apk in the disposable guest's apks directory and run
run.sh as a shell activity probe. Save its complete output including
the QPA between BEGIN_QPA and END_QPA, then run
`python3 report.py captured.timeline`. A launch, an empty log or a
partial run cannot pass. Run the host parser tests with
`python3 -m unittest test_report`.

The [rasterization group](https://android.googlesource.com/platform/external/deqp/+/refs/tags/android-14.0.0_r1/external/vulkancts/modules/vulkan/rasterization/vktRasterizationProvokingVertexTests.cpp)
uses nine topologies. On this driver, expect twenty supported draw cases
across default, first, last and per-pipeline modes. Sixteen adjacency
cases require geometry shaders. Twenty-seven transform feedback cases
require separate driver support. The host checker is deliberately
specific to this group and driver. This is a focused compatibility run,
not a full Vulkan conformance submission.
