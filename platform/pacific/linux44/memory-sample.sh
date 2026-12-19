#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Read-only. Run just after a timed window while the same activity is focused.
(
    PATH=/system/bin:/system/xbin
    t=/system/bin/toybox
    echo "MEM_BEGIN sdk=$(getprop ro.build.version.sdk)"
    i=0
    while [ "$i" -lt 5 ]; do
        echo "MEM_TICK $i"
        "$t" cat /proc/uptime /proc/meminfo
        "$t" grep -E '^(pgmajfault|pswpin|pswpout|allocstall|compact_stall|pgscan_direct_[a-z]+) ' /proc/vmstat || :
        i=$((i+1))
        if [ "$i" -lt 5 ]; then "$t" sleep 0.25; fi
    done
    echo MEM_END
    for k in extra_free_kbytes min_free_kbytes; do
        if [ -r "/proc/sys/vm/$k" ]; then echo "$k=$("$t" cat "/proc/sys/vm/$k")"; fi
    done
    # OOM output differs by release. Keep headers to distinguish RSS from PSS.
    echo MEM_PROCESSES
    dumpsys -t 3 meminfo --oom 2>&1 | "$t" grep -E \
        '^Total (RSS|PSS)|org\.gorevival\.(prism|xr14)|TIMED OUT|Permission Denial' || :
    echo MEM_DONE
)
