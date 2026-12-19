#!/system/bin/sh
# Run with Android sh. Emit an allowlist of facts on stdout, never a full getprop,
# kernel command line, process list or raw device data.
printf 'schema=pacific-1\n'
printf 'release=%s\n' "$(uname -r)"
printf 'arch=%s\n' "$(uname -m)"
printf 'selinux=%s\n' "$(getenforce 2>/dev/null)"
for key in ro.hardware ro.board.platform ro.product.device ro.build.version.sdk \
    ro.product.cpu.abilist ro.boot.slot_suffix ro.treble.enabled ro.vndk.version; do
    printf '%s=%s\n' "$key" "$(getprop "$key")"
done
for path in /proc/device-tree/model /sys/class/graphics/fb0/virtual_size \
    /sys/class/graphics/fb0/mode /sys/class/kgsl/kgsl-3d0/gpu_model; do
    if [ -r "$path" ]; then
        printf '%s=%s\n' "$path" "$(tr -d '\000' < "$path" 2>/dev/null)"
    fi
done
for path in /dev/binder /dev/hwbinder /dev/vndbinder /dev/ion /dev/kgsl-3d0 \
    /dev/graphics/fb0 /dev/dri/card0 /dev/lsm6dsl /dev/bmi055-accel /dev/bmi055-gyro \
    /dev/lis2mdl /dev/uinput /dev/uhid /sys/fs/bpf /vendor/manifest.xml /vendor/etc/vintf/manifest.xml; do
    if [ -e "$path" ]; then
        printf '%s=visible\n' "$path"
    else
        printf '%s=unseen\n' "$path"
    fi
done
for mount in /vendor /system /; do
    if grep -q " $mount " /proc/mounts; then printf 'mounted.%s=yes\n' "$mount"; fi
done
# Enumerate HAL filenames only. Never load the libraries.
for prefix in /system /system/vendor /vendor; do
    for lib in lib lib64; do
        for hal in hwcomposer gralloc sensors vulkan audio.primary; do
            for path in "$prefix/$lib/hw/$hal".*.so; do
                if [ -f "$path" ]; then printf 'hal.%s=visible\n' "$path"; fi
            done
        done
    done
done
# Linux exports sector counts in units of 512 bytes. Do not open block devices.
for part in boot_a boot_b system_a system_b vendor_a vendor_b vendor vendor_boot_a \
    vendor_boot_b init_boot_a init_boot_b super vbmeta_a vbmeta_b; do
    for base in /dev/block/bootdevice/by-name /dev/block/by-name /dev/block/platform/*/by-name; do
        [ -L "$base/$part" ] || continue
        node=$(readlink -f "$base/$part") || continue
        size=/sys/class/block/${node##*/}/size
        if [ -r "$size" ]; then
            printf 'sectors.%s=%s\n' "$part" "$(cat "$size")"
        fi
        break
    done
done
for dir in /system/usr/keylayout /vendor/usr/keylayout /system/vendor/usr/keylayout; do
    for path in "$dir"/Generic.kl "$dir"/Vendor_054c_Product_*.kl; do
        if [ -f "$path" ]; then printf 'layout.%s=visible\n' "$path"; fi
    done
done
if [ -r /proc/config.gz ]; then
    zcat /proc/config.gz 2>/dev/null | grep -E '^(# )?CONFIG_(ARM64|HID|HID_GENERIC|HID_SONY|SONY_FF|HID_PLAYSTATION|PLAYSTATION_FF|HIDRAW|UHID|BT_HIDP|INPUT_FF_MEMLESS|INPUT_UINPUT|PACIFIC_BOARD|OCULUS_MINISENSOR_SPI|OCULUS_LIS2MDL_I2C|MSM_KGSL|QCOM_KGSL|FB_MSM_MDSS|ION_MSM|ANDROID_BINDER_IPC|ANDROID_BINDER_DEVICES|ANDROID_BINDERFS|BPF|BPF_SYSCALL|BPF_JIT|CGROUP_BPF|NET_CLS_BPF|NET_ACT_BPF|NETFILTER_XT_MATCH_BPF|SYNC|SYNC_FILE|SECCOMP_FILTER|SECURITY_SELINUX|DM_VERITY)(=| )'
fi
printf 'end=pacific-1\n'
