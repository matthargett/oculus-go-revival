# Focused Vulkan dEQP on Android 7.1.1

This developer test APK runs selected Vulkan cases from Android 10
dEQP against the [private Pixel XL driver](../app/) on Oculus Go.
It tests the graphics driver outside OpenXR and VrApi. It cannot establish
Vulkan conformance, Android compatibility, headset frame pacing or the
behavior of the system Vulkan loader.

## Local build

Use the same Android NDK, SDK build tools, Java environment and private
ARM64 library directory as the [Marlin app](../app/). Install Python 3,
curl, unzip and zip on the build host. From the revival repository root
run

```sh
export MARLIN_LIBS=/path/to/private/arm64-v8a
vulkan/marlin/cts/build.sh
adb install -r vulkan/marlin/cts/build/gocts.apk
```

The build uses HTTP range requests for a single APK in the
[Android 10 R16 ARM CTS archive](https://source.android.com/docs/compatibility/cts/downloads).
It checks the APK against a pinned SHA-256 digest and verifies the
signature before extracting its ARM64 `libdeqp.so`. If a proxy does
not support ranges, extract `android-cts/testcases/com.drawelements.deqp.apk`
from that archive into `build/deqp-10_r16.apk` beside the build script.
Keep the locally signed APK, private drivers and original CTS artifacts
local. The official CTS distribution stays unchanged.

## Run

Wake the Go and connect ADB. Stop unrelated graphics workloads before
running the tests. In the repository's `vulkan/marlin/cts` directory use

```sh
./run.sh info
python3 summarize.py build/info.qpa
./run.sh smoke
python3 summarize.py build/smoke.qpa
./run.sh focus
python3 summarize.py --focus build/focus.qpa
```

The app has a dedicated package name, `org.gorevival.deqp`. Each run
stops that package first, starts Android's native activity and saves the
private result file under `build/`. The retrieval script uses an existing
root ADB shell if available. Otherwise it uses `run-as` with the debug
APK. The tests themselves run under the application's UID. The script
does not change root or SELinux settings. Set the `TIMEOUT` environment
variable to increase the 90 second polling limit for larger groups.
Use `adb logcat -s GoCTS:I dEQP:I` to inspect startup and completion.

| Group | Coverage |
| --- | --- |
| `info` | Device identity, version, platform and memory information |
| `smoke` | Sampler, shader module and four rendering tests |
| `focus` | [41 fixed cases](focus.txt) including the previous groups, multiview, negative viewport height, shader draw parameters, variable pointers and a storage buffer barrier |
| `multiview` | All cases matching `dEQP-VK.multiview.*` in this build |
| `features` | Shader draw parameters and a compute group using variable pointers |

The summary counts each QPA result code separately and returns a failure
status for missing completion markers, invalid reports and outcomes other
than Pass or NotSupported. In `--focus` mode the exact case names must
also match. Keep NotSupported counts separate from passes. The info
group includes informational entries whose message reads
`Not validated` even with a Pass status. The focused set already includes
the smoke and info cases, so do not add the totals.

Check for Adreno 530, API 1.1.87 and driver `0x80180000`. An additional
`GoCTS` line confirms that the private driver opened. Look for both
implicit and explicit clear results when checking multiview against
the [separate layer readback probe](../README.md#verify-two-rendered-layers).
Tests can use different render passes, attachment layouts or clear
mechanisms. A pass here does not rule out the observed A530 clear bug.

To remove the device test and any logs remaining in its private directory,
run `adb uninstall org.gorevival.deqp`.

## Integration boundaries

* The [stock Android test activity](https://android.googlesource.com/platform/external/deqp/+/refs/tags/android-10.0.0_r1/framework/platform/android/tcuAndroidTestActivity.cpp)
  reads its usual `cmdLine` intent extra. This local package includes the
  native test engine and a small [entry point](activity.c), with no
  instrumentation service, network access or external storage permission.
* The build redirects the single `libvulkan.so` string to `libgohalx.so`.
  The [adapter](loader.c) opens the private HAL and passes the engine's
  requested API version, feature chains and extensions through. There
  are no validation layers. The driver receives regular offscreen
  Vulkan work. Application graphics, Android surface creation and
  system loader behavior are outside this test.
* Android 10 dEQP imports five hardware buffer functions unavailable on
  API 25. The private compatibility library supplies allocation and
  reference management. Lock and unlock return an explicit unsupported
  error. Exclude hardware buffer, WSI, and external interop
  cases from this harness. Check logcat for any unsupported AHB access.
  No test result is substituted or rewritten.

The build includes the original Vulkan test assets. A missing shader such
as `VertexFetchShaderDrawParameters.vert` is a harness resource error.
An incomplete file without the final timing block is rejected.

Pacific results with Android 10 r16 tests and the private 1.1.87 driver
were 41 passes in the focused group and 196 passes out of 324 multiview
cases. The other 128 reported NotSupported. Of those, 64 exceeded the
view-count limit, 48 needed geometry shaders and 16 needed tessellation.
The selections overlap.
