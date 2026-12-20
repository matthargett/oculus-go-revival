# Probe Sailfish composition on the Pacific framebuffer

The [framework test](ZYGOTE.md) can start SurfaceFlinger but stalls on
the first request for android.hardware.graphics.composer@2.1::IComposer.
The optional composer profile supplies the vendor Binder manager and
the donor HIDL service. Use only a development Go with a charged battery,
a known way back to stock and the independent reboot guard. Keep the
headset off your head for display tests. Do not run a second framebuffer
client or use the shell panel mode at the same time.

Build another volume using [the allocator procedure](ALLOCATOR.md) with
`--composer` added to stage_display.py. The two profiles have separate
pinned digests. The graphics drivers, service declarations and allocator
are identical. The composer profile adds the vendor Binder manager and
its service contexts.

```sh
python3 -B stage_display.py "$SYSTEM_IMG" "$VENDOR_IMG" "$PRIVATE/stage/framework.json" \
  "$PRIVATE/composer" --composer --readelf "$TOOL/llvm-readelf"
```

Use the temporary [Zygote procedure](ZYGOTE.md) with `--composer` added
to the recovery builder. Use the new volume for both the builder's
`--allocator` argument and the display.sqfs upload. Keep the same
framework volume. This profile retains the Pacific panel and MDSS,
gives the graphics service group access to fb0 and imports vndbinder
into the private device tree. The display sysfs tree stays read-only.
No phone boot image, fstab, physical block device, camera, sensor,
network or audio service is needed for this test.

Check the private startup log, process table and Binder service list.
A process entry alone cannot establish display readiness. Request
`dumpsys SurfaceFlinger --display-id` and `dumpsys display` inside the
framework before testing a managed activity. Check both boot hashes
and stock completion after the timed reboot.

## Device observations

The physical display registered as ID 0. SurfaceFlinger reported
1440×2560, power on, orientation 0 and a 13,888,888 ns period. The HWC
reported the Go split-panel framebuffer and the kernel exposed a 60–72 Hz
range. The composer listed just one mode, 72 Hz. A 60 Hz SurfaceFlinger
mode and low-latency scheduling remain open. The system logged scheduling
permission failures and continued without the optional color manager.

On the first combined boot, Zygote skipped a JAR which appeared later.
Waiting for APEX startup and checking every boot-classpath path before
starting Zygote restored all 17,299 classes. With display and permissions
services the guest reached 32 registered Binder services. The first
boot then waited for precompiled files on a second system volume. There
is no such volume in this lab. Setting ro.cp_system_other_odex to zero
enabled a real package scan and reconciliation pass over 145 packages.

The mount namespace separates Android recovery init from the guest.
The guest prepares private RAM directories for user 0. Recovery init
controls the lifetime of the signed idmap2d overlay daemon via a
system-UID-only socket. The listener accepts no paths or commands.

The next run registered idmap, scanned 165 system packages in 3.433 s,
and reconciled 145 without app-data creation failures. The system server
stopped at BatteryService because the default IHealth service was absent.
The display services remained available. No APK was installed or launched
through Activity Manager during this test.

## Go display clock budget

On BOE hardware, the phone composer sent a single 1440-wide source pipe
for the entire portrait framebuffer. Capturing the Android layer worked
even as the panel driver rejected pipe 64 with E2BIG. The vendor service
logged MSMFB_ATOMIC_COMMIT error 7 and invalid present fences.

The BOE timing includes 4,183 vertical lines at 72 Hz. The kernel computes
1440 × 4183 × 72 × 1.05 = 455,378,112 Hz, above the 412,500,000 Hz MDP
limit. Advertising a 720-wide maximum to the composer's
[split routine](https://github.com/LineageOS/android_hardware_qcom_display/blob/lineage-21.0/msm8996/sdm/libs/core/resource_default.cpp#L426-L448)
asks it to divide the portrait framebuffer along the DSI link boundary.
Each pipe now needs 227,689,056 Hz. Each eye still spans **both** links.

The change is limited to the temporary composer profile. Check that the
kernel and both DTBs are unchanged apart from qcom,max-pipe-width on the
display node. Capture frame completion counters, the actual stereo layer
and any MDSS validation failures. A mode list or vsync alone cannot
establish visible output.

## Test the SDM strategy plugin

The dynamic display extension isn't a link-time dependency. Without
it the single opaque Prism layer was composed through RenderEngine even
when no rotation was requested. On the same headset, the native portrait
Vulkan layer reached DEVICE composition with the plugin. A layer requiring
ROT_90 stayed on the GPU. Check the current HWC layer table and the
actual latches. A library load message alone cannot establish scanout.

Use the existing private `--health` volume, the same pinned March 2024
Sailfish vendor image as stage_display.py and the same SquashFS toolchain.

```sh
python3 -B - "$VENDOR_IMG" "$OUT/libsdmextension.so" <<'PY'
from pathlib import Path
import sys
from stage_framework import VENDOR, verified
with Path(sys.argv[1]).open("rb") as source:
    donor = verified(source, VENDOR)
    blob = donor.get("lib64/libsdmextension.so").open().read()
with Path(sys.argv[2]).open("xb") as out:
    out.write(blob)
PY
bash extend-display.sh "$HEALTH/display.sqfs" "$OUT/display.sqfs" "$OUT/libsdmextension.so"
```

Pass `--sdm-extension` with `--health --composer` and the new
`--allocator "$OUT/display.sqfs"`. Use that same file as the shell
upload. Keep the extracted plugin and both volumes private. The stock
system and the two boot partitions need no changes.
