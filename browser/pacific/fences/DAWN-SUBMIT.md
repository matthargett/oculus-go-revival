# Where does the GPU queue run dry inside Dawn?

Use the paired, monotonic traces from README.md including
`disabled-by-default-gpu.dawn`. The KGSL trace needs to cover the
whole Chrome trace. Do not publish the raw logs.

```sh
python3 -m unittest test_dawn_submit
python3 dawn_submit.py chrome.jsonl kernel.kgsl > summary.json
```

The `dawn` section groups complete CrGpuMain HandleDawnCommands spans
by wire payload size and count of nonzero KGSL queue events on that
same thread. These sizes do not identify API calls. The zero-based
`before_N` windows extend from the preceding queue event to the current
one, beginning at call entry for N=0. The tail ends at call return.
`no_submitted` excludes the union of all contexts' submitted-to-retired
intervals, including the compositor. This measures gaps in observed
KGSL coverage. It is not a hardware utilization counter. The driver may
retire late and other GPU clients can run concurrently.

Each CPU lower bound charges the call's entire off-thread duration
to the one window being examined. It does not localize CPU execution
to the uncovered part of that window. The batch elapsed times use
19.2 MHz start-to-retire ticks and can include preemption. All reported
durations are milliseconds. Do not add overlapping metrics.

In one traced Android 14 input selection session, 249 of 250 queue
events landed inside complete Dawn calls. All 68 2520-byte calls
queued two batches with median elapsed times of 0.074 and 18.926 ms.
The inter-queue window averaged 8.254 ms, with at least 4.834 ms of
thread CPU on average. There was no submitted work for 288.501 ms
between the queues, 82% of the 352.211 ms uncovered inside these calls.
The 83 848-byte calls had no uncovered time. Trace overhead affects all
of these values. The two queues in one span need not be two JavaScript
submissions. To test CPU overlap, compare against the split stereo
control in ../samples/GPU-PASSES.md. Measure throughput separately
without tracing.
