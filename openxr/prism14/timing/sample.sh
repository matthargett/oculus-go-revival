#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Read-only side sample during one uninterrupted Prism run on Pacific.
export PATH=/system/bin
gpu=/sys/class/kgsl/kgsl-3d0
fb=/sys/class/graphics/fb0
cpu=/sys/devices/system/cpu
sample() {
    v=na
    if [ -r "$2" ]; then IFS= read -r v <"$2" || :; fi
    toybox printf ' %s=[%s]' "$1" "$v"
}
toybox printf 'XR_HW_CONFIG'
sample clocks "$gpu/gpu_available_frequencies"
sample max "$gpu/max_gpuclk"
sample online "$cpu/online"
toybox printf '\n'
i=0
while [ "$i" -lt 9 ]; do
    toybox printf 'XR_HW'
    sample up /proc/uptime
    sample mdss "$fb/measured_fps"
    sample panel "$fb/dynamic_fps"
    sample hz "$gpu/gpuclk"
    sample busy "$gpu/gpubusy"
    sample byclock "$gpu/gpu_clock_stats"
    sample khz0 "$cpu/cpu0/cpufreq/scaling_cur_freq"
    sample khz2 "$cpu/cpu2/cpufreq/scaling_cur_freq"
    sample ticks /proc/stat
    toybox printf '\n'
    i=$((i+1))
    if [ "$i" -lt 9 ]; then toybox sleep 1 || exit 1; fi
done
