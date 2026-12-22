# From a 4.4 RAM boot to a standalone OpenXR headset

Target an arm64 Pacific product on Android 14 using the [LineageOS 21
Marlin adaptations](README.md#android-14-engineering-sequence). Omit Google
apps, Play services and cloud provisioning. The first useful milestone is
an Android system that starts a local activity on the Go with Wi-Fi off.
Google's [Android XR OpenXR documentation](https://developer.android.com/develop/xr/openxr)
describes an app-facing target. The Pacific runtime must supply its own
hardware integration and report only implemented features.

See [the queue and memory measurements](../../docs/pacific-queue.md)
for a comparison of the current RAM guest with stock Android 7.1.1.

The [RAM guest tests](../../docs/pacific-lab.md#app-and-media-services-in-a-ram-guest)
now combine the Android framework, system graphics, memory management
and software media stack. The guest unlocks a new user, starts Lineage
HOME and runs all three [Prism Activities](../../openxr/prism14/CAPTURE.md)
with the stock Android OpenXR loader. An opt-in [3DoF build](../../openxr/prism14/LENS.md) adds
per-unit calibration, lens correction and asynchronous rotational
reprojection. See the [hardware runs](../../docs/pacific-lab.md#prism-tracking-and-lens-correction-on-android-14)
and [stereo app menu](../../openxr/prism14/home/README.md). Physical sound,
through-lens tracking checks and production pacing remain open.
None of these packages persist after the temporary boot.

The [movie test](linux44/cinema/DIRECT.md) now exercises the software
primary in low-latency mode. The [software mixer test](linux44/cinema/loop/README.md)
identified 12 of 12 stereo sections twice without spacing changes in
[boot 158](../../docs/pacific-lab.md#verifying-cinemas-decoded-soundtrack).
Both readings cover only software delivery. The real [playback frontend](linux44/avcs/frontend/README.md)
registered with no backend or stream. The [wired path](linux44/avcs/wired/README.md)
still requires review before hardware playback. [Frame measurements](../../openxr/prism14/timing/README.md)
put most of the GPU time in the scene pass at full eye resolution.

## Boot and test in this order

1. **Early userspace.** [Verified Sailfish recovery](linux44/LINEAGE.md)
   provides Android 14 init, secure USB and a shell without a platform
   build. The [read-only framework](linux44/FRAMEWORK-LOOP.md) adds all
   32 APEX payloads. The [allocator](linux44/ALLOCATOR.md) and
   [renderer test](linux44/app/APP-PROCESS.md) run all three ARM64
   renderers in temporary storage. Keep the original userdata, boot and
   system slots outside the mount table. A maintained Pacific product
   will eventually need a [Linux builder](https://source.android.com/docs/setup/start/requirements).
2. **Framework.** [Zygote](linux44/ZYGOTE.md) preloaded 17,299 classes,
   forked one system server and started the Binder service for package
   installation. The APEX daemon activated 32 packages in RAM. In the
   display-disabled test 25 services registered, including activity_task.
   The [display](linux44/COMPOSER.md) and [health](linux44/HEALTH-LAB.md)
   profiles advanced to 92 services including Activity Manager, Package
   Manager and Window Manager. Treat the battery reading as unavailable.
   The [ART profile](linux44/ART-SERVICE.md) reached 106 services.
   A later [activity profile](linux44/ACTIVITIES.md) loads the BPF objects,
   starts netd, statsd, lmkd and storaged, and supplies a single-user
   [RAM volume](linux44/ram-volume/RAM-VOLUME.md). ART completed 49
   optimizations with no failed results on the services image. The Go
   accepted five packages with the normal installer. The subsequent
   [software KeyMint](linux44/ram-keymint/README.md) profile started
   Keystore2 without any hardware-backed keys. Keep the phone partition
   table, boot-control services and fstab out of RAM experiments.
   Treat service readiness, user unlock, installed packages, resumed
   activities and submitted eye images as distinct test outcomes.
   With the actual product image, run checkvintf, inspect
   service registration, BPF loader and network logs, APEX mounts, memory
   reclaim and Zygote. Confirm an offline user can reach a HOME activity
   without account setup. The [kernel interface tests](linux44/ANDROID-ABI.md)
   do not exercise these services. Plan for absent memory PSI, the Go's
   combined system/vendor layout and its 1,932,734,464-byte system slots.
3. **Display and motion.** The [static composition test](linux44/stereo/README.md)
   verified six full-size eyes after rotation through SurfaceFlinger at
   the 72 Hz display setting. The [sequence test](linux44/motion/README.md)
   then verified all 18 full-size eye images on changing layers with CPU
   readback. Direct panel tests also exercised 60 Hz.
   Expose the second mode to Android, verify gralloc and HWC imports,
   then measure acquisition and release fences under sustained load.
   Verify sensor timestamps, coordinate axes, bias, recenter and suspend.
   Compare time-to-photon with the stock path using the same optical rig.
   The Go [pipe width](linux44/COMPOSER.md) and [present fence](linux44/PRESENT.md)
   changes address two panel stalls. Check four remaining scheduler
   warnings and quantify cadence over sustained workloads.
4. **Video and audio.** Exercise the hardware decoder via MediaCodec into
   a Surface. Check long-GOP AVC and HEVC, color, stereo eye order, buffer
   ownership, timestamp continuity, seeking and dropped frames. Check
   24 fps at 72 Hz and 30 fps at 60 Hz, with fractional rates measured
   separately. Resolve the [sound card dependencies](linux44/AUDIO.md).
   Test jack detection and silence into a dummy load, then low-level
   left/right PCM, AudioTrack, underruns and A/V drift. Validate speaker
   calibration and protection before enabling the speakers.
5. **XR.** The [local OpenXR runtime](../../openxr/prism14/README.md) and
   optional device default support managed GLES, Vulkan and Dawn-on-GLES
   launches. The [7.1 runtime](../../openxr/runtime/README.md) depends on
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
