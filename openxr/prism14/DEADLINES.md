# Trace a missed Prism presentation

A missing SurfaceFlinger presentation can follow a timely warp. This
offline diagnostic joins one app's native window [history](HISTORY.md),
overlapping SurfaceFlinger latency windows and, optionally, an ftrace
recording from the same launch. It requires a 72 Hz Pacific guest and
a single ordered window producer. Keep raw files private.

```sh
python3 -B -m unittest test_history test_deadlines
python3 -B deadlines.py "$run/vulkan.log" "$run/timeline-vulkan" \
    --trace "$run/trace2" > "$run/deadlines.json"
```

Check the recording order. Trace numbers do not identify apps. The
command accepts a trace with an intact ftrace header. For bounded
filtered trace_pipe recordings, additionally provide
`--trace-log "$run/trace-log"`. This checks file size, truncation,
the final line, loss notifications and all four CPU rings. Leave out
both trace options if only frame history and layer timestamps exist.
A rejected capture should be recorded as missing diagnostic coverage.

## What can be inferred

* Timing triples are median, 95th percentile and maximum milliseconds.
  `matched` counts presented buffers joined by exact acquire fence.
  `missing_slots` estimates missed panel intervals from successive
  presentation gaps. A 36 Hz producer using a 72 Hz warp should repeat
  most app pairs once. A reused pair with a new warp is different from
  holding the previous presentation for an extra scan.
* `posted_and_ready_at_prior_latch` counts successors whose swap had
  returned and acquire fence had signalled by the prior actual latch.
  This is evidence of queued work. It does not prove that the buffer
  transaction was eligible for that latch. A phase shift estimate assumes
  all work moves together and costs remain fixed. It uses only ordinary
  consecutive posts and asks what fraction would have at least 1 ms
  to spare before the previous latch.
* `estimated_first_latch` extrapolates the missing opportunity from the
  last presentation plus one panel interval minus the median observed
  latch-to-presentation time. It uses a ±1 ms uncertainty band. Exact
  SurfaceFlinger timing is available only inside the trace. The advisory
  native window deadline alone cannot establish a dropped frame.
* In `trace`, compare `marker_latches` and `counts.intervals` against the
  complete history. Each layer latch marker must match an actual frame
  ID inside the same commit. The native latch must fall between group
  entry and the matching per-layer marker, allowing 0.1 ms of timestamp
  uncertainty. Without a group marker only a latch within 3 ms before
  the matching layer marker is accepted. A commit without that layer's latch
  is distinct from a long commit interval. A gap with consecutive commits
  and latch intervals no greater than 1.5 scans is grouped under
  `after_latch`. Inspect `gaps` to see when frame readiness, dispatch,
  hardware composer validation and presentation happened relative to
  commit entry. The first stage after the estimated next scan is an
  ordering check. It does not identify which thread caused a stall.
  The closest primary MDP commit within 1 ms of a present
  is a timing cross-check. No timestamp here measures emitted light.
* Optional compact scheduler records describe the SurfaceFlinger main
  thread from commit until entry into presentAndGetReleaseFences.
  They distinguish scheduled, runnable, asleep and unclassified time.
  Scheduled time can include interrupts. No off-CPU cause is assigned
  to incomplete transitions.
* KGSL batches are joined on context and nonzero command timestamp.
  A PrismWarp queue event must fall between pose sample and swap return.
  When ftrace loses a task name, the analyzer uses only a unique observed
  name on the same thread and GPU context. It reports these in
  `matched_warp_inferred_comm`. A missing SurfaceFlinger name is accepted
  only for a uniquely identified main thread with a named commit marker.
  `warp_wait_active` spans hardware submission ticks to execution start.
  `warp_active` spans start to retire. `other_active` includes all
  non-warp batches, which can include unrelated clients.
  `shared_nonwarp_active` limits that distribution to other batches in
  contexts where PrismWarp enqueued work. Check `shared_nonwarp_batches`
  and the trace's task names before attributing it to the producer.
  Separate-context producers will not appear in this subset. The default
  19.2 MHz rate can be changed with `--gpu-hz`. Inspect
  `median_contiguous_mhz` for a consistency check against adjacent
  retire events. GPU ticks can pause during idle and cannot provide
  absolute wall-clock times. Incomplete and implausible samples are
  counted separately.

For a 12 ms wake lead and nominal 1 ms SurfaceFlinger phase, the optional
`same_context_queue_order` breakdown splits warp batches at 13 ms from
pose sample to signalled acquire. It counts how often the preceding
non-warp queue entry on the same context was less than 4 ms earlier.
These fixed comparison bins test a queue ordering hypothesis. Neither
threshold is an observed latch deadline. Compare both counts with their
totals and check which tasks used the context. When producer and warp
use different contexts, the breakdown can be empty.
