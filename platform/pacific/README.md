# Pacific portability checks

The [4.4 port](linux44/) prepares a separate source tree. The audit tools here
inspect an existing Go installation and compare trusted kernel sources on
the host. The audit never installs an image, changes security policy,
opens input devices or modifies the supplied source trees. See the separate
[Sony controller and FF notes](SONY.md) for the experimental kernel patches.

## Collect a baseline

Run these commands from this directory on a host with Python 3.9 or newer.
The shell script reads an allowlist of properties, HAL and layout filenames,
device visibility, partition sizes from sysfs, and selected kernel settings
if accessible. It never reads block devices. Keep snapshots and backups local.

```sh
private=$(mktemp -d)
adb shell sh < snapshot.sh > "$private/go.txt"
python3 audit.py "$private/go.txt" > "$private/audit.json"
python3 test_platform.py
```

An unseen path could be permission-restricted. Missing config options remain
unknown. For a fuller check, point `GO` and `PIXEL` at the roots of the
[Pacific kernel](https://github.com/facebookincubator/oculus-linux-kernel/tree/9475755c1a328a7b873721897ef339a8ad35c86a)
and [LineageOS 21 Marlin kernel](https://github.com/LineageOS/android_kernel_google_marlin/tree/81dd0ed4bd78799e5313771e7abd9f13293fcf83).
Optional `--config` accepts a plain-text running kernel config. Optional
`--boot` reads an existing, original Pacific v0 boot backup. It checks the
gzip boundary, parses the appended device trees and skips the ramdisk.
It cannot identify which panel the bootloader selected.

```sh
python3 audit.py "$private/go.txt" --config "$GO_CONFIG" --boot "$GO_BOOT_BACKUP" \
    --pacific "$GO" --marlin "$PIXEL" > "$private/expanded.json"
# TOOL is the Android NDK toolchains/llvm/prebuilt/<host>/bin directory.
for target in aarch64-linux-android25 aarch64-linux-android34 armv7a-linux-androideabi25; do
    python3 uapi.py "$TOOL/$target-clang" "$GO" "$PIXEL" > "$private/$target.json"
done
```

The compiler check evaluates direct ioctl macros and selected record sizes
in LLVM IR. It never runs an ARM executable or sends an ioctl. Use only
trusted headers. On NDK r30 all **49 KGSL and 43 MDP** Pacific ioctl values
matched on those targets. The donor adds six sparse GPU commands and
`MSMFB_SET_PERSISTENCE_MODE`. Equal encodings say nothing about field order,
buffer layout, supported operations, fence semantics or presentation timing.
The Pixel donor lacks both Pacific sensor headers. On ARM64 the packed
minisensor and LIS2MDL payloads begin at bytes 20 and 16. Register-operation
records are 24 bytes on ARM64 and 16 on ARMv7.

## What the first unit showed

One unlocked Go reported Pacific EVT, msm8996, Android API 25, Adreno530v5
and a 3.18.31 kernel. The selected boot slot was B. Both boot slots measured
64 MiB and each system slot held 1,932,734,464 bytes. No separate vendor
mount was seen. Both ABI variants of gralloc, hwcomposer and sensors were
under `/system`. KGSL, ION and binder were visible. The shell could not see
hwbinder, vndbinder or a vendor VINTF manifest. The capture was permissive.

The original boot backup had 4096-byte pages and two DTBs, Pacific CNC and
EVT. The EVT unit exposed BMI055 accel/gyro and LIS2MDL nodes. The shared
DTS also describes an LSM6DSL. Match the actual board and node availability
before choosing sensor drivers. The BOE and JDI definitions include 60 and
72 Hz timings. A further BOE entry mentions 90 Hz. Its presence in source
does not establish a usable mode.

## Android 14 engineering sequence

1. **Start with the right donor.** Google's [Android 10 Pixel kernel](https://android.googlesource.com/kernel/msm/+/android-msm-marlin-3.18-android10/Makefile)
   is 3.18.137. The [LineageOS 21 Sailfish board](https://github.com/LineageOS/android_device_google_marlin/blob/138a79b14becad662f0fd20e22550e1bd6fbf4cd/sailfish/BoardConfig.mk)
   selects [4.4.302 m1s1_defconfig](https://github.com/LineageOS/android_kernel_google_marlin/blob/81dd0ed4bd78799e5313771e7abd9f13293fcf83/arch/arm64/configs/m1s1_defconfig).
   Start a separate Pacific target from its msm8996 kernel and legacy Android
   adaptations. Carry over the Go's boot geometry and choose gzip plus
   appended DTBs. Keep UFS and ICE with Pacific wiring. The EVT Go tested here
   boots via `624000.ufshc`. Drop the Pixel HTC sensor hub, panel,
   dedicated vendor layout and telephony assumptions. Check actual image
   sizes and recovery paths offline before planning any hardware boot.
2. **Restore board devices first.** Rebase [Pacific board definitions](https://github.com/facebookincubator/oculus-linux-kernel/blob/9475755c1a328a7b873721897ef339a8ad35c86a/arch/arm/boot/dts/qcom/oculus-pacific.dtsi)
   and [EVT wiring](https://github.com/facebookincubator/oculus-linux-kernel/blob/9475755c1a328a7b873721897ef339a8ad35c86a/arch/arm/boot/dts/qcom/oculus-pacific-v1.1.dts).
   Build both DTBs. Check regulators, reserved memory, thermal limits,
   battery, USB and suspend before graphics. Move the Pacific-specific
   [backlight duty and timing calculations](https://github.com/facebookincubator/oculus-linux-kernel/blob/9475755c1a328a7b873721897ef339a8ad35c86a/drivers/video/msm/mdss/mdss_dsi_panel.c#L234)
   into the donor's `drivers/video/fbdev/msm` path with the two panel files.
   Port the [SPI, I²C and FIFO drivers](https://github.com/facebookincubator/oculus-linux-kernel/tree/9475755c1a328a7b873721897ef339a8ad35c86a/drivers/staging/oculus)
   plus UAPI. Re-run the header checks. Measure interrupt timebase, dropout,
   axis signs, bias, suspend fences and recovery before enabling head tracking.
3. **Bring up Android services separately.** The Go config explicitly
   disables `CONFIG_BPF_SYSCALL`. [Android 14 BpfLoader](https://android.googlesource.com/platform/system/bpf/+/android-14.0.0_r1/bpfloader/BpfLoader.cpp#296)
   needs a working array map and critical programs. The donor enables BPF
   syscall, JIT and cgroup support. Test the exact framework fork's loader and
   networking. Check binder contexts, storage, init, linker namespaces and
   SELinux labels. Compare generated manifests with `checkvintf` and test
   enforcing policy before release. This is a legacy port, with no claim of
   meeting [Android 14 launch requirements](https://android.googlesource.com/platform/hardware/interfaces/+/android-14.0.0_r1/compatibility_matrices/compatibility_matrix.8.xml).
4. **Prove the display path.** The donor's [HAL manifest](https://github.com/LineageOS/android_device_google_marlin/blob/138a79b14becad662f0fd20e22550e1bd6fbf4cd/manifest.xml)
   identifies allocator 2.0, mapper 2.1 and HIDL composer. Check actual Pacific
   HWC interfaces before choosing an adapter. Validate allocation and import,
   stride, fences, buffer lifetime, scan direction, panel timing and sleep
   recovery. Re-run the repository's GLES and Vulkan probes. Compare 60/72 Hz
   pacing with hardware presentation timestamps or an optical measurement.
   Front-buffer rendering needs its own tear and latency test.
5. **Then replace VR services.** Implement a 3DoF tracking driver, lens
   correction and late rotation in an OpenXR runtime such as Monado. Test
   ARM64 loader discovery, unmodified `hello_xr` with GLES and Vulkan,
   stereo alignment, WebXR and hardware video separately. Gate each
   extension on device tests. [Android XR's OpenXR documentation](https://developer.android.com/develop/xr/openxr)
   describes an app-facing target. An Android 14 build alone supplies no
   evidence of Android XR runtime or extension support.

See the [Android 14 bring-up sequence](ANDROID14.md) for the next device tests.
