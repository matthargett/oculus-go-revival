# A focused OpenXR CTS run on Oculus Go

Use the [unchanged upstream test APK](guest/README.md) on the
Android 14 RAM guest. See [coverage and warnings](../../docs/pacific-xr-product.md)
for the Vulkan2, Vulkan and GLES comparison. The repackaging instructions
below apply to the older Android 7.1 target.

This harness uses [OpenXR CTS 1.1.65.0](https://github.com/KhronosGroup/OpenXR-CTS/releases/tag/openxr-cts-1.1.65.0)
to exercise the API 25 broker, loader and Pacific XR runtime. It runs
a small selection of tests, with local loader and driver changes.
Results are diagnostic only. This harness cannot establish OpenXR
conformance or support a conformance submission.

## Prepare

Follow the [runtime setup](../runtime/README.md) to build and install
the broker and runtime and run `openxr/loader/build.sh`. Keep its
debug keystore. Use the same Android NDK, SDK build tools and JDK.
The scripts also use Bash, curl, Python 3.8 or newer, zip and unzip.

The local build keeps the upstream package name
`org.khronos.openxr.cts` but uses the loader build's debug signature.
Use a dedicated development headset. A separately signed installation
will conflict. No install, uninstall or system changes happen during
the build. Keep all private drivers and APKs local.

Start in `openxr/cts`. Build and install the stock variant for the
system GLES and Vulkan paths.

```sh
./build.sh stock
adb install -r build/cts-stock.apk
./run.sh OpenGLES
./run.sh Vulkan2
```

For the Pixel XL path, first build the extended
[Marlin client](../../vulkan/marlin/app/) with the private dependencies.
Install the local Pixel variant over the local stock variant.

```sh
MARLIN_LIBS=/path/to/private/arm64-v8a ./build.sh pixel
adb install -r build/cts-pixel.apk
./run.sh Vulkan2
```

Use `adb uninstall org.khronos.openxr.cts` to remove the local package
after testing. Reinstalling the stock variant switches back to the
system graphics path without changing the system libraries.

## Scope and checks

* [build.sh](build.sh) checks the upstream release APK's SHA-256 digest
  and signature, verifies the ARM64 conformance test library and replaces
  the API 25-incompatible loader. The stock variant preserves the ARM64
  test library byte for byte.
* The Pixel variant changes one library name in the test ELF to select
  `libgo_vk.so`. The APK includes the client-private Vulkan library and
  its dependencies. The build requires all 74 imported Vulkan functions
  and the image import helpers. Never let the stock loader receive private
  driver handles. The repackager checks the extracted output against each
  replacement before declaring success.
* [run.sh](run.sh) stops the CTS app, supplies a single comma-separated
  Catch2 selector and requests a fresh XML filename. Keep the headset
  awake and connected. The script waits up to `TIMEOUT` seconds, 90 by
  default, and copies the result into `build/`. Pass a different file of
  simple comma-separated test names or wildcard patterns as the second
  argument to use a custom selection.
* [group.txt](group.txt) selects **13 top-level cases** in this release.
  Some selectors match no independent case. Assertions, nested sections
  and top-level test counts differ. [report.py](report.py) uses the
  Khronos `cts:results` fields, cross-checks distinct case names and
  failures in the XML, and validates the runtime, graphics plugin and
  applied filters. For the default group it also checks the expected set.
  A complete run with failures exits 1. An incomplete or mismatched
  report exits 2. Keep the original XML, including any warnings.

To reread a result from this subset, supply the path printed by the
runner and the expected plugin.

```sh
python3 report.py build/example.xml --plugin Vulkan2
```

## Known boundaries

The runtime reports its single projection layer honestly. The
[system properties test](https://github.com/KhronosGroup/OpenXR-CTS/blob/openxr-cts-1.1.65.0/src/conformance/conformance_test/test_xrGetSystemProperties.cpp)
expects at least 16 layers. On stock Vulkan the
[CTS color swapchain helper](https://github.com/KhronosGroup/OpenXR-CTS/blob/openxr-cts-1.1.65.0/src/conformance/framework/conformance_utils.cpp#L1170-L1174)
requests mutable-format images during `xrLocateViews`. The stock VrApi
path cannot request that flag at allocation. The Pixel path supports an
optional import function that requests a mutable-format Vulkan image
and verifies alternate sRGB view creation. Verify the device log and
XML for the actual outcome.
