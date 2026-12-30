#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Record what the Vulkan driver reports with each optional line of its settings file.
#   ./caps-matrix.sh [output-directory]
# The driver reads <dir>/qgl_config.txt once in each process that loads it, so only the vkcaps
# process started here sees a line; the compositor and running apps keep what they loaded.
# Keep the headset idle while this runs: an app started in the second or so that a line is
# present would read it too. The file is removed after every arm and on exit. An existing
# settings file stops the script; it is never overwritten.
set -uo pipefail
cd "$(dirname "$0")"
out=${1:-caps-$(date -u +%Y%m%dT%H%M%SZ)}
mkdir -p "$out"
dir=/data/local/tmp/pacific-driver-tests
cfgdir=${CFGDIR:-/data/vendor/gpu}
cfg=$cfgdir/qgl_config.txt
lines=(
    "VK_EXT_fragment_density_map"
    "VK_KHR_draw_indirect_count"
    "VK_KHR_shader_float16_int8"
    "VK_KHR_16bit_storage"
    "VK_EXT_descriptor_indexing"
    "VK_KHR_depth_stencil_resolve"
    "VK_KHR_image_format_list"
    "VK_KHR_imageless_framebuffer"
    "VK_KHR_timeline_semaphore"
    "VK_EXT_subgroup_size_control"
    "VK_KHR_spirv_1_4"
    "VK_EXT_robustness2"
)
adb root >/dev/null 2>&1; sleep 2
adb shell "mkdir -p $dir" && adb push out/vkcaps "$dir/" >/dev/null && adb shell "chmod 755 $dir/vkcaps"
if adb shell "[ -e $cfg ] || [ -e /data/misc/gpu/qgl_config.txt ]"; then
    echo "A settings file already exists on the device; not touching it." | tee "$out/STOPPED.txt"; exit 1
fi
made=0
adb shell "[ -d $cfgdir ]" || { adb shell "mkdir -p $cfgdir && chmod 755 $cfgdir"; made=1; }
cleanup() { adb shell "rm -f $cfg"; [ "$made" = 1 ] && adb shell "rmdir $cfgdir" 2>/dev/null; }
trap cleanup EXIT
arm() {   # name, file contents
    local since; since=$(adb shell "date +'%m-%d %H:%M:%S.000'" | tr -d '\r')
    if [ -n "$2" ]; then printf '%s\n' "$2" | adb shell "cat > $cfg && chmod 644 $cfg"; fi
    adb shell "ls -lZ $cfg 2>&1" >"$out/$1.file.txt"
    adb shell "$dir/vkcaps" >"$out/$1.txt" 2>&1; echo "exit=$?" >>"$out/$1.txt"
    adb shell "rm -f $cfg"
    adb logcat -d -T "$since" >"$out/$1.logcat.txt" 2>&1
    adb shell 'dmesg | grep -i "avc.*gpu\|avc.*qgl" | tail -5' >"$out/$1.avc.txt" 2>&1
    echo "== $1: $(grep -c '^extension\.' "$out/$1.txt") extensions, settings-file log lines: $(grep -c -i 'QGL Settings' "$out/$1.logcat.txt")"
}
arm baseline ""
all=""
for l in "${lines[@]}"; do
    arm "$l" "$l 1"
    diff "$out/baseline.txt" "$out/$l.txt" >"$out/$l.diff.txt"
    all+="$l 1"$'\n'
done
arm all-together "$all"
diff "$out/baseline.txt" "$out/all-together.txt" >"$out/all-together.diff.txt"
arm baseline-after ""
diff -q "$out/baseline.txt" "$out/baseline-after.txt" && echo "baseline unchanged after the run"
tar czf "$out.tar.gz" "$out"
echo "Results: $out.tar.gz"
