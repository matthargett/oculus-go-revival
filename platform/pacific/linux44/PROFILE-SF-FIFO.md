# SurfaceFlinger scheduling comparison

A delayed SurfaceFlinger wakeup can miss a display deadline even if the
GPU has finished. To test that scheduling cost, add `--profile-sf-fifo`
alongside `--profile-display HELPER` and [request two
traces](COUNTERS.md#opt-in-display-harness) with the same foreground
scene, clocks and workload. The flag defaults to off.

1. Trace 1 observes the ordinary policy and pins the verified system
   SurfaceFlinger leader using its proc directory, executable, UID and
   parent. Keep the app running between requests.
2. Trace 2 requests `SCHED_FIFO` at priority 2 with `SCHED_RESET_ON_FORK`
   on that same thread for the usual 2.5 s sample. The observer restores
   the original policy including its reset flag and checks priority 0
   before reading the trace. Both traces retain the existing nice value.
3. Require `sf_fifo` lines for both windows in the private trace log,
   with `fifo=0` then `fifo=1`, `restored=1 ok=1` on each and complete
   traces. Requests 3 through 8 use ordinary tracing.

The trial requires the existing 950000 µs runtime per 1000000 µs period.
It leaves the kernel budget, service capabilities, resource limits,
sensor threads, composer and app threads untouched. An identity mismatch
or policy change stops the comparison. If restoration cannot be verified
or the observer dies during the trial, discard the run and let the
temporary guest reboot. The observer cannot guarantee cleanup on a kill.

A private Go prototype verified entry into FIFO 2 and return to the
original policy and priority on the same leader. Its two Vulkan captures
lasted about 61 seconds each and used nice −16 in both windows. The
short public harness needs separate device verification. Its traces
measure display events and do not include the prototype's scheduler
instrumentation.
