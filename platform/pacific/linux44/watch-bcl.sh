#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Read-only monitor in the Pacific RAM guest. Redirect output on the host.
set -eu
test "$(uname -r)" = 4.4.302-pacific
test "$(id -u)" = 2000
limit=${1:-660}
case "$limit" in ''|*[!0-9]*) exit 2 ;; esac
test "$limit" -gt 0 && test "$limit" -le 1200
set -- /sys/devices/soc/*bcl*
test "$#" -eq 1
cd "$1"
test "$(cat type)" = bcl_peripheral
for key in mode type freq_max hotplug_mask hotplug_soc_mask high_threshold_ua \
           low_threshold_ua soc_low_thresh vph_high_thresh_uv vph_low_thresh_uv; do
    echo "$key $(cat "$key")"
done
for key in core-limit-temp freq-mitigation-temp freq-mitigation-value hotplug-temp; do
    path=/sys/firmware/devicetree/base/soc/qcom,msm-thermal/qcom,$key
    if test -r "$path"; then echo "$key (big-endian) $(od -An -tx1 "$path")"; fi
done
echo 'uptime_s hotplug_status vph_state ibat_state online'
previous=0
while test "$limit" -gt 0; do
    read -r up rest </proc/uptime
    read -r mask <hotplug_status
    read -r v <vph_state
    read -r a <ibat_state
    read -r online </sys/devices/system/cpu/online
    echo "$up $mask $v $a $online"
    grep -E 'bcl_(vbat|ibat)_interrupt' /proc/interrupts || echo 'PMIC IRQ counters unavailable'
    if test "$previous" != "$mask" || { test "$mask" = 0 && test "$online" != 0-3; }; then
        if test -r /data/pacific-pulse; then
            grep -E 'bcl_|thermal_|hotplug|cpu_frequency_limit' /data/pacific-pulse | tail -40
        fi
    fi
    previous=$mask
    limit=$((limit-1))
    test "$limit" = 0 || sleep .5
done
