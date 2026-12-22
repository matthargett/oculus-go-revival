# Measure headroom while an app is active

A post-run [five-tick sample](MEMORY.md) can miss the running workload.
In particular, the short Cinema clip exits to the launcher before the
usual counters are sampled. Use the active interval for rendering
comparisons and keep a separate idle snapshot.

```sh
python3 -B test_active_memory.py
python3 -B active_memory.py "$BASELINE" "$EXPERIMENT" > active.csv
```

Each input is a private lab directory for one guest boot, with at most
one run per app. The tool expects these logs.

* `pressure` and `vm` record system-wide samples on the guest uptime
  clock. Start each line with seconds from `/proc/uptime` followed by
  space-separated `name:value` pairs. Use KiB from `/proc/meminfo` and
  the original event counts from `/proc/vmstat`. The required fields
  are listed in `FIELDS` and `VM` in [the parser](active_memory.py).
* `timeline-home`, `timeline-vulkan`, `timeline-gles` and `timeline-dawn`
  use the two uptime lines between `BEGIN_PMU` or `BEGIN_TEST` and
  `MEM_BEGIN` that
  bracket presentation sampling.
* `cinema.log` uses the first and last rendered callback times for one
  completed direct stream. The absolute start uses the player open
  timestamp plus the first rendered offset. Run without suspend so the
  guest uptime and monotonic clocks stay aligned.
* For [USB-backed trials](HOST-FRAMEWORK.md), include the complete
  `host.log` and `host-epoch`. Capture the kernel line containing
  `pacific-fw: host backing pid=` early, before the kernel ring wraps.
  This approximates the origin of elapsed host time. The report counts
  completed chunk sends inside the window and again with 0.5 seconds
  added to either side. Missing host inputs give blank fields. A partial
  host log is rejected.

Report medians and minima in MiB along with sample count and largest
unobserved gap in seconds. Short runs can yield just two memory samples.
An interval with no pressure samples has blank memory columns.
A sampled minimum can miss a dip. VM deltas span the outer samples that
bracket the active interval, so they can include launch or teardown.
They do not identify an app or thread. Compare demand reads, direct
reclaim and presentation gaps separately. The measurement excludes idle
and any app transition outside the recorded intervals.
