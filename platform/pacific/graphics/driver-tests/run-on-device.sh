#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Push the driver tests to the headset over adb, run every arm, and collect the output.
#   ./run-on-device.sh [output-directory]
# Needs ./out from build.sh and an adb connection that can become root (adb root).
# Nothing on the device is changed apart from files under /data/local/tmp/pacific-driver-tests.
set -uo pipefail
cd "$(dirname "$0")"
out=${1:-results-$(date -u +%Y%m%dT%H%M%SZ)}
mkdir -p "$out"
dir=/data/local/tmp/pacific-driver-tests
adb root >/dev/null 2>&1; sleep 2
adb shell "mkdir -p $dir"
adb push out/bindseq out/boundsprobe out/vkcaps out/ahbprobe "$dir/" >/dev/null
adb shell "chmod 755 $dir/bindseq $dir/boundsprobe $dir/vkcaps $dir/ahbprobe"
{
    date -u
    sha256sum out/bindseq out/boundsprobe out/vkcaps out/ahbprobe
    adb shell 'getprop ro.build.fingerprint; getprop ro.hardware; uname -a'
    adb shell 'sha256sum /vendor/lib64/hw/vulkan.*.so /vendor/lib64/libgsl.so /vendor/lib64/libllvm-glnext.so 2>&1'
    adb shell 'cat /sys/class/kgsl/kgsl-3d0/preemption /sys/class/kgsl/kgsl-3d0/gpu_model 2>&1'
    adb shell 'cat /data/vendor/gpu/qgl_config.txt /data/misc/gpu/qgl_config.txt 2>&1'
} >"$out/device.txt" 2>&1

run() {   # name, command...
    local name=$1; shift
    # Mark the kernel log and note the device time, so only this arm's lines are saved. No log is cleared.
    adb shell "echo 'pacific-driver-tests begin $name' > /dev/kmsg" 2>/dev/null
    local since; since=$(adb shell "date +'%m-%d %H:%M:%S.000'" | tr -d '\r')
    echo "== $name: $*"
    adb shell "cd $dir && $*" >"$out/$name.txt" 2>&1
    echo "exit=$?" >>"$out/$name.txt"
    adb shell 'dmesg' | awk -v m="pacific-driver-tests begin $name" 'index($0,m){buf=""} {buf=buf $0 "\n"} END{printf "%s",buf}' >"$out/$name.dmesg.txt" 2>&1
    adb logcat -d -b main,system,crash -T "$since" >"$out/$name.logcat.txt" 2>&1
    grep -c -i 'kgsl\|adreno' "$out/$name.dmesg.txt" | sed 's/^/   kernel GPU lines: /'
    grep '^summary\|^cost' "$out/$name.txt"
}
run vkcaps                   ./vkcaps
run ahb                      ./ahbprobe
run ahb-1440                 ./ahbprobe --size 1440
run bindseq-direct           ./bindseq
run bindseq-shim             ./bindseq --shim
run bindseq-shim-rebind-only ./bindseq --shim-rebind-only
run bindseq-direct-loops     ./bindseq --loops 200
run bindseq-shim-loops       ./bindseq --shim --loops 200
run bindseq-cost             ./bindseq --cost 20000
run bounds-robust-on         ./boundsprobe --robust 1
run bounds-robust-off        ./boundsprobe --robust 0
tar czf "$out.tar.gz" "$out"
echo "Results: $out.tar.gz"
