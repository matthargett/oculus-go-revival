#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Record the kernel's GPU scheduling events while a workload runs, with the list of GPU
# contexts and their flags.
#   ./gpu-preempt-trace.sh NAME SECONDS
# Start the workload first and let it reach steady state. Output: NAME/ and NAME.tar.gz.
# Changes on the device: trace settings under /sys/kernel/debug/tracing. The trace buffer is
# emptied at the start and the end; buffer size and the on/off switch are put back. Do not run
# it while another tool is using the kernel trace buffer.
set -uo pipefail
cd "$(dirname "$0")"
name=${1:?name}; secs=${2:?seconds}
mkdir -p "$name"
T=/sys/kernel/debug/tracing
adb root >/dev/null 2>&1; sleep 2
snapshot() {
    adb shell 'for f in /sys/kernel/debug/kgsl/kgsl-3d0/ctx/*; do echo "== $f"; cat $f; done' >"$name/contexts-$1.txt" 2>&1
    adb shell 'cd /sys/class/kgsl/kgsl-3d0 && for f in preemption gpu_model gpuclk max_gpuclk min_pwrlevel max_pwrlevel default_pwrlevel thermal_pwrlevel idle_timer force_clk_on force_bus_on force_rail_on ft_long_ib_detect; do echo "$f=$(cat $f 2>&1)"; done;
               echo "governor=$(cat devfreq/governor 2>&1)"; echo "preempt_style_override=$(cat /sys/module/msm_adreno/parameters/preempt_style_override 2>&1)"' >"$name/gpu-state-$1.txt" 2>&1
}
snapshot before
adb shell "ls $T/events/kgsl/" >"$name/events-available.txt" 2>&1
was_kb=$(adb shell "cat $T/buffer_size_kb" | tr -dc '0-9\n' | head -1); was_on=$(adb shell "cat $T/tracing_on" | tr -dc '01')
echo "before: buffer_size_kb=$was_kb tracing_on=$was_on" >"$name/trace-settings.txt"
adb shell "echo 0 > $T/tracing_on; echo > $T/trace; echo 16384 > $T/buffer_size_kb; echo mono > $T/trace_clock 2>/dev/null;
           for e in adreno_cmdbatch_queued adreno_cmdbatch_submitted adreno_cmdbatch_retired adreno_preempt_trigger adreno_preempt_done kgsl_context_create kgsl_context_detach adreno_cmdbatch_fault kgsl_pwrlevel; do
               [ -e $T/events/kgsl/\$e/enable ] && echo 1 > $T/events/kgsl/\$e/enable && echo enabled \$e; done;
           echo 1 > $T/tracing_on" >"$name/events-enabled.txt" 2>&1
cat "$name/events-enabled.txt"
sleep "$secs"
adb shell "echo 0 > $T/tracing_on"
snapshot after
adb shell "cat $T/trace" | gzip >"$name/trace.txt.gz"
adb shell "cat $T/per_cpu/cpu*/stats | grep -i 'overrun\|dropped'" >"$name/trace-drops.txt" 2>&1
adb shell "echo 0 > $T/events/kgsl/enable; echo > $T/trace; echo ${was_kb:-1408} > $T/buffer_size_kb; echo ${was_on:-1} > $T/tracing_on"
python3 gpu-preempt-report.py "$name/trace.txt.gz" "$name/contexts-after.txt" >"$name/report.txt" 2>&1
head -60 "$name/report.txt"
tar czf "$name.tar.gz" --exclude=trace.txt.gz "$name"
echo "Summary archive (without the raw trace): $name.tar.gz   Raw trace kept in $name/trace.txt.gz"
