# SurfaceFlinger scheduling comparison

A delayed SurfaceFlinger wakeup can miss a display deadline even if the
GPU has finished. To test that scheduling cost, add `--profile-sf-fifo`
alongside `--profile-display HELPER` and [request two
traces](COUNTERS.md#opt-in-display-harness) with the same foreground
scene, clocks and workload. The scheduling flags default to off.

## FIFO comparison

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

## CPU placement comparison

Use `--profile-display HELPER --profile-sf-fifo --profile-sf-split` to
measure whether separating the compositor and timewarp worker reduces
display delays. This mode replaces the FIFO comparison above. Keep a
single Vulkan, GLES or Dawn Prism demo active between the two requests.

| 2.5 s trace | SurfaceFlinger leader | PrismWarp |
| --- | --- | --- |
| 1 | FIFO 2 on CPUs 0–1 | Existing policy on CPUs 0–3 |
| 2 | FIFO 2 on CPUs 0–1 | Existing policy on CPUs 2–3 |

Both targets must start each capture with all four CPUs available. The
observer checks for one worker in the three known package names and
pins the same process and thread across requests. It verifies the app
directory owner, system app launcher executable, process and thread
IDs, credentials, worker name, normal policy and worker nice −10. It
never accepts a PID or affinity mask from the trigger. The package
checks assume a trusted Prism installation in the disposable guest.

Require `sf_fifo` with `fifo=1 restored=1 ok=1` and `sf_split` with
`matched=1 restored=1` for each trace. Expected CPU masks are `sf=3`
throughout and `warp=f` then `warp=c`. The observer restores the SF
policy first, then the worker and leader masks. It rejects a changed
identity or unexpected mask and retries pending restoration on normal
exit. Discard a failed comparison and let the RAM guest reboot. The
observer cannot recover from a forced kill. Further traces use ordinary
tracing. No service receives a new capability or priority limit.

A private Go trial verified both placements and restoration during two
approximately 61 s Vulkan captures with SF nice −16. The 2.5 s public
variant retains the original nice values and requires the same live
worker throughout. It still needs a device test.
