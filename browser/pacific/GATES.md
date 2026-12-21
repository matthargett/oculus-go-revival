# Adreno 530 and ChromePublic 162

The question is whether a modern browser will even consider this Vulkan
driver. Run the following in this directory using the Android 14 guest's
[graphics inventory](../../platform/pacific/graphics/README.md).

```sh
python3 -B test_gates.py
python3 -B gates.py ../../platform/pacific/graphics/results/go-android14.json --android-api 34
```

These checks target the [Android ARM64 snapshot at Chromium revision
1779132][rev], Chromium `b8b3d567f935b5119cf60ac377e3b9cfcc8bc657` and
Dawn `08ce7086e35ffafb3058289d36752e6a2882fb54`. Recheck both source
trees before drawing conclusions about a different version.

* On the Go, the app sees Vulkan loader 1.3.0 and Adreno 530 device
  1.1.87, Qualcomm vendor ID `0x5143`. The [built-in Qualcomm rule][android]
  rejects Vulkan on Android below API 31. This guest runs API 34. The
  [default adapter patterns][patterns] contain no matching Adreno 530
  veto. Overrides from browser configuration can still apply.
* Both `missingSelectedGates` and `missingCoreOnly` are empty for the
  guest report. The [loader version check][version], [base features and
  core extras][features], [numeric comparisons][limits] and [Dawn
  defaults][defaults] include robust access, dynamic indexing, ETC2 and
  ASTC LDR, four bind groups and sample masks for 1× and 4×. Several
  limits have no headroom. The recorded 65,536-byte uniform range,
  four storage images per stage and 2,048-byte vertex stride are exactly
  the core floors. The script covers Qualcomm Vulkan 1.1/1.2 before
  maintenance4. A core-only failure can still permit compatibility mode.
* The guest queried properties of a 64×64 RGBA hardware buffer
  successfully. In Android's Vulkan path [Chromium][sharing] additionally
  needs [Dawn's shared AHardwareBuffer feature][ahb]. Querying buffer
  properties in a separate process cannot verify Chrome's function table,
  successful memory import, cross-API fences or stereo presentation.
* [Adapter selection][selection] tries Vulkan before GLES by default
  on Android. GLES requires ANGLE. A WebGL renderer string cannot reveal
  the WebGPU backend. Capture a real adapter, device and verified WGSL
  result, then check XR support and a separate immersive session. Keep
  normal blocklist and sandbox policy enabled.

[rev]: https://storage.googleapis.com/chromium-browser-snapshots/Android_Arm64/1779132/REVISIONS
[android]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/config/webgpu_blocklist_impl.cc#L127-L133
[patterns]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/config/webgpu_blocklist_impl.cc#L37-L64
[version]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/vulkan/BackendVk.cpp#L369-L374
[features]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/vulkan/PhysicalDeviceVk.cpp#L249-L293
[limits]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/vulkan/PhysicalDeviceVk.cpp#L765-L976
[defaults]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/Limits.cpp#L42-L140
[sharing]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/config/gpu_info_collector.cc#L1343-L1360
[ahb]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/vulkan/PhysicalDeviceVk.cpp#L658-L663
[selection]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/service/webgpu_decoder_impl.cc#L1779-L1848
