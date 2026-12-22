# Prefer an idle processor on Chrome frame handoffs

This opt-in RAM experiment sets a per-thread Qualcomm HMP wake hint
for one WebXR session. The candidate threads are the Chrome OpenXR
render loop, GPU main thread and I/O thread, renderer main thread and
I/O thread. Their complete group must match the expected process
names, application and sandbox UID ranges, thread names, browser PID
in the renderer name, and ordinary scheduling class. An extra renderer
or another candidate for any role prevents activation.

On this kernel `CONFIG_SCHED_HMP` selects `select_best_cpu` in
`kernel/sched/fair.c`. `wake_to_idle` checks the flag on both sides of
the wakeup. `env_has_special_flags` suppresses task packing and the
previous-CPU shortcut. This permits different placement without
pinning a task or modifying any nice level, scheduling class, thermal
control, core mask or frequency. A hint can still lose cache locality.
Each trial needs an app score, matched presentations and pose checks.

## Enable the pulse worker

Start from the verified Android 14 activities guest with Chromium and
Monado. The `lineage_lab.py` invocation must already include
`--framework services --activities --composer --zygote --kgsl` and
the corresponding KGSL input. Add **both** `--profile-fences` and
`--webxr-wake-idle` when building the temporary guest. The former
starts the bounded pulse worker in `framework-fences.h`. The latter
compiles in this experiment. The display profiler competes for tracefs
and cannot run at the same time. Keep `trace-gpu` absent during the
scored trial so high-rate trace data cannot exhaust the reader early.

Use only a temporary RAM boot. Neither the flags nor the control script
address a boot partition. Commands below assume this directory on the
host. Check the build options and synthetic scheduler fixtures first.

```sh
(cd .. && python3 -B -m unittest test_display_profile)
bash test.sh
```

The node is `/proc/TID/sched_wake_up_idle`. In the 4.4 source,
`fs/proc/base.c` registers it with mode 0644 in `tgid_base_stuff`,
and `proc_pid_lookup` calls `proc_pid_instantiate` even for a non-leader.
The `/proc/PID/task/TID` view lacks this file. App task nodes belong to
the app or root. During a live Chromium WebXR session the guest
ADB shell (UID 2000) read all five hints as 0. Browser and GPU task
files belonged to the same app UID. Both renderer files belonged to
the isolated UID. All five had mode 0644, so shell lacked write access.
Only the existing root supervisor attempts to modify them. It keeps
task directories open to avoid writing to a replacement task after
numeric TID reuse.

## Measure one session

With [loopback automation](../../../../browser/pacific/samples/AUTOMATION.md)
ready and the temporary guest running, perform the control and enabled
trials on separate boots. Use one foreground browser with one renderer.
You can inspect task visibility without changing any setting during a
separate unscored session.

```sh
adb -s PACIFICRAM shell "$(cat inspect.sh)"
```

Arm just before starting the 10-second or 60-second benchmark.
Use `bash marker.sh on` for enabled hints or `bash marker.sh control`
to sample and verify state without changing any hint. The script checks
the kernel release and shell UID. The shell creates a zero-byte, single-link
file owned by UID 2000 with mode 0600 in the lab's private temporary
directory. Neither mode accepts a PID, command or arbitrary path
from the shell. With no marker there is no task scan.

Run `bash marker.sh off >wake.log` even if the benchmark fails. This
removes both experiment markers and copies the bounded diagnostic
rows. The worker gives up on matching after 35 seconds and restores
modified hints on failed readback, missing target, marker removal,
105 seconds elapsed or worker cleanup. Readback covers the five selected
tasks. A thread that has already exited is reported separately. A
failed restoration invalidates the test. On this kernel a newly cloned
thread may inherit its parent’s flag. The worker leaves other tasks
alone, so end the RAM boot before any control or unrelated workload.

Use `python3 readback.py wake.log` on one trial. Require five selected
tasks and compare the observation times with the actual scored window.
Check that changes were needed in the enabled mode and inspect any
early lost records. The reported per-second CPU, runnable-delay and
timeslice rates include the match-to-last-sample period, which can
include warmup. Thread times overlap. Do not add them to the frame
interval or infer individual fence waits from runnable times.

## Go measurement

Boot 293 applied the hint to all five roles before the scored minute.
The five roles started with zero. The last complete group still had
all five at one after the matched display minute. The OpenXR thread
exited at session end. The worker read back zero on all four surviving
roles. The initial and final boot partition digests matched.

At 1280 × 1440 per eye with the same balanced grid 45, six material
iterations and single sampling, the earlier unhinted minute delivered
35.85 app frames and 35.74 fresh pairs per second. The hinted minute
delivered 43.05 and 42.80 respectively. Missed scans fell from 70 to
37. All six wall and XR windows reached 37 fps with hints. The two
runs reached peak sampled die temperatures of 67.2 and 69.8 °C.
There was no observed clock limit in either run.

The two controls ran in separate RAM guests. The earlier run lacked
the hint worker, so it does not isolate monitoring cost. Repeating the
pair with the read-only marker and reversing the order would test
repeatability. The 72 Hz compositor still missed display intervals.
Do not enable this policy for arbitrary apps or assume a thread
inherits the right hint across task creation and teardown.
