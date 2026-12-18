# From a 4.4 RAM boot to a standalone OpenXR headset

Target an arm64 Pacific product on Android 14 using the [LineageOS 21
Marlin adaptations](README.md#android-14-engineering-sequence). Omit Google
apps, Play services and cloud provisioning. The first useful milestone is
an Android system that starts a local activity on the Go with Wi-Fi off.
Google's [Android XR OpenXR documentation](https://developer.android.com/develop/xr/openxr)
describes an app-facing target. The Pacific runtime must supply its own
hardware integration and report only implemented features.

The [device results](../../docs/pacific-lab.md#native-graphics-on-44)
establish that native graphics, single-frame video and DSP loading are
viable on this kernel. These targeted probes run independently. Nothing
yet checks whether they coexist under sustained load.

## Boot and test in this order

1. **Early userspace.** Build a minimal arm64 Android 14 userdebug target
   on a [Linux builder](https://source.android.com/docs/setup/start/requirements).
   Retain the tested kernel and Pacific DTBs. Start init, property service,
   logd, USB configfs FunctionFS and adbd from a separate test root. Check
   cold attach, reconnect and recovery. Keep the original userdata, boot
   and system slots outside the test mount table. Use disposable data
   and evaluate a separate read-only development root over USB once the
   transport works. The tiny RAM lab cannot carry a full system image.
2. **Framework.** With the actual product image, run checkvintf, inspect
   service registration, BPF loader and network logs, APEX mounts, memory
   reclaim and Zygote. Confirm an offline user can reach a HOME activity
   without account setup. The [kernel interface tests](linux44/ANDROID-ABI.md)
   do not exercise these services. Plan for absent memory PSI, the Go's
   combined system/vendor layout and its 1,932,734,464-byte system slots.
3. **Display and motion.** Verify gralloc and HWC imports, acquisition and
   release fences, SurfaceFlinger and 60/72 Hz scanout on the actual panel.
   Verify sensor timestamps, coordinate axes, bias, recenter and suspend.
   Compare time-to-photon with the stock path using the same optical rig.
   The 4.4 MDSS clock warning still needs investigation.
4. **Video and audio.** Exercise the hardware decoder via MediaCodec into
   a Surface. Check long-GOP AVC and HEVC, color, stereo eye order, buffer
   ownership, timestamp continuity, seeking and dropped frames. Check
   24 fps at 72 Hz and 30 fps at 60 Hz, with fractional rates measured
   separately. Resolve the [sound card dependencies](linux44/AUDIO.md).
   Test jack detection and silence into a dummy load, then low-level
   left/right PCM, AudioTrack, underruns and A/V drift. Validate speaker
   calibration and protection before enabling the speakers.
5. **XR.** Bring up a local OpenXR runtime with an Android broker and
   loader. The [7.1 runtime](../../openxr/runtime/README.md) depends on
   VrApi composition. For a replacement runtime, implement orientation
   tracking, the Go's lens mesh, predicted display times and late rotation.
   Start with VIEW and LOCAL spaces. Report position tracking only if
   actually measured. Run unmodified hello_xr on GLES and Vulkan, then
   Prism and both Dawn paths. Compare each eye, motion, frame delivery,
   GPU fences and repeated HOME transitions with the stock baseline.
   Repeat with audio and video playing. Test WebXR after the runtime can
   sustain compositor presentation.
6. **Release checks.** Re-run the supported OpenXR and graphics
   conformance cases, measure thermal steady state, validate enforcing
   policy, verify rollback and audit which components can be redistributed.
   Keep proprietary inputs private throughout development.

The 4.4 kernel is a legacy port outside the [Android 14 common kernel
matrix](https://source.android.com/docs/core/architecture/kernel/android-common).
A working prototype would still need security maintenance and independent
compatibility testing.
