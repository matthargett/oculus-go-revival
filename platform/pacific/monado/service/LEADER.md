# Trace the SurfaceFlinger leader during timewarp

The [ready-frame analysis](STAGES.md) identified both late latches
and long latch-to-refresh intervals. SF history alone cannot distinguish
a thread waiting to run from one that slept or used the CPU.

Add `--profile-fences --profile-sf-leader` to an existing Pacific RAM
activity build. For CPU policy transitions alone use
`--profile-fences --profile-fence-cpu`. Keep the deadlines marker
and [service](DEADLINE.md) controls unchanged. Do not request a
high-rate GPU capture in the same trial. The lab's existing pulse
reader owns tracefs and enforces the 24 MiB output ceiling.

The leader mode checks for a unique system-UID SurfaceFlinger process
when the deadline experiment starts. It installs exact PID filters
for switches and wakeups before enabling either event. Removing the
marker stops capture. Peer priorities and state are retained, peer
names are discarded. The resulting `SL` rows are diagnostic. Even
filtered kernel tracepoints can perturb system scheduling.

After the scored window closes, collect the complete
`/data/pacific-pulse` from the RAM guest. From the service directory run

```sh
python3 -B leader.py LOG TIMELINE PULSE
python3 -B -m unittest test_leader
cc -std=gnu11 -Wall -Wextra -Werror ../../linux44/test-sf-pulse.c -o /tmp/test-sf-pulse
/tmp/test-sf-pulse
```

Use the measured frequency bins only when they span the interval.
A time from switch-in until switch-out includes interrupts. A runnable
wait is measured between a wake and dispatch or after a runnable
switch-out. A sleeping or blocked switch-out is timed only until an
observed wake. Unpaired events remain unknown. An interval outside the
trace stays unscored. Do not infer a specific Binder dependency or a
transaction rejection solely from the leader's state.
