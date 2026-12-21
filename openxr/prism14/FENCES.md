# Prism GPU fence audit

Run with Python 3.9 or newer from `openxr/prism14`. The analyzer uses
`history.py` and `deadlines.py`. Captures with intentional warp deferrals
also require `recovery.py` from the queue recovery change. Set
`PYTHONPATH` to that directory if testing separate branches.

```sh
python3 -B -m unittest test_fence test_callbacks test_present test_overlap
python3 -B fence.py "$REPLAY/200/ref" "$REPLAY/200/boost" "$REPLAY/197/dawn"
python3 -B fence.py --inputs ref.log timeline-ref trace1 trace-log 1
```

Directory mode accepts archive paths of the form `RUN/APP/` containing
`APP.log`, `timeline-APP`, one `traceN` and a sibling `RUN/trace-log`.
Use `.gz` suffixes on compressed inputs. The second example reads files
directly from the unarchived directory. The tool doesn't read a cached
diagnosis.

## How to interpret the result

- Distributions labelled `ms` are median, nearest-rank p95 and maximum.
  Individual gap rows are scalar milliseconds. No addresses, absolute
  timestamps, process IDs or command buffer contents are exported.
- Full layer gaps come from actual display timestamps. Traced intervals
  require exact and unique ready-fence joins on **both** adjacent rows,
  matching native latch timestamps, matching SurfaceFlinger layer markers
  and complete filtered trace coverage. Unmatched rows break the chain.
  Count gaps separately from missing slots. One gap can span multiple scans.
- For a gap with intervening commits, `pending` means that the worker had
  returned from swap by the start of the **last** intervening commit and
  the eventual post's acquire fence was still pending. The start of a
  commit is a reproducible reference point. It is earlier than the actual
  latch decision. `ready_minus_latch_group` compares with the subsequent
  latchBuffers entry when present. The direct interval always names the
  eventual post. Check `prior_ready` and `prior_unknown` before concluding
  that no earlier post was available. A gap with consecutive commits lacks
  this intervening checkpoint.
- A worker GPU batch is unique in its pose-to-CPU-swap window. Its immediate
  predecessor must have the same KGSL context and consecutive sequence ID.
  Only `Thread-2` is an app producer here. GLES uses separate contexts, so
  shared-queue producer claims do not apply. With one producer batch between
  consecutive publication timestamps, the source pair can also be named.
  Check `queued_next_pair` for an upcoming source delaying a pose update
  that still sampled its predecessor. Missing pairs stay unresolved.
- KGSL active ticks wrap at 32 bits and are converted at 19.2 MHz. Worker
  wait is submit-tick to GPU start. Work is GPU start to GPU retire. When
  the producer retires within 5.2 µs before worker start and the host sees
  its retirement after worker enqueue, `producer_overlap` bounds the part
  of the wait spent inside that producer. This is active-tick overlap,
  not a comparison of two absolute clock domains. Implausible durations
  exceeding the wall interval by over 500 µs are discarded.
- `same_app_slot` requires a producer immediately preceding warp and
  queued in the first scan after that worker's due time on the producer
  side of the alternating grid. It describes order, not a timeout. The
  due time reproduces the runtime's rounding, half-step and approved
  one-scan skips. If the before-dequeue and pose samples bound different
  targets, no unique due time is claimed.
- `window_timeout` and `window_busy` identify whole reporting windows
  only. Sparse `XR_TICKET` events directly identify a first-eye attempt
  by upcoming pair and when possible match an actual worker by grid time.
  The producer's timeout includes mutex reacquisition. It may time out
  even when the worker has queued first. Count only proven batch orders
  and inspect unknowns. The worker's begin is the attempt that posted,
  not necessarily its first wakeup.
- `recent_late_repeat` is an exploratory flag. A repeat one or two posts
  earlier took at least 10 ms from pose to swap and its ready fence had
  already signalled at least 5 ms before swap. The thresholds were chosen
  after examining run 201. Swap is timestamped after unlocking, so this
  metric alone cannot isolate the CPU call or scheduling delay.
- Optional `KF` rows carry monotonic timestamps for KGSL register and
  retired callback entry events. Callback timing requires both events
  enabled, complete filtered byte counts, no omitted fence rows and one
  registration and one callback per context/sequence. The retirement
  marker is emitted by the dispatcher. The callback is recorded before
  the kernel signals the timeline. A unique timestamp association is
  useful evidence but is not a file-descriptor identity check.

Normal and gap groups are disjoint. Suffixes `_producer` and `_same_slot`
are nested subsets of the named group, so never add those counts.
Compare across runs only with the corresponding renderer, load, grid
settings and instrumentation identified. These traces cannot prove optical
scanout timing or final user-perceived motion latency.

For builds logging `XR_PRESENT`, `presents` checks how many worker spans
at or above 5 ms have exact pair, begin, pose and swap matches. A small
number of tail rows can lack the six-frame-delayed history. `present_call`
is the wall time bracket around vkQueuePresentKHR. A long call may include
descheduling. `submit_to_present` starts before submit and ends immediately
before present. The prearmed repeat's target must be stable for the possible
pre-unlock timestamp range. Sparse tickets include early attempts and long
producer-lock waits, even if no due ticket existed. These are reported
separately. Run `python3 -B -m unittest test_present` for the extended
coverage checks.


Run 203 logged `submit=0` because the replay generator omitted that marker.
The decoder counts these rows as `missing_submit` and omits `record` and
`submit_to_present` for those rows. The other four measured phases and the
exact history join still apply. A nonzero but unordered timestamp remains
an error. With a missing marker, the longest observed phase may exclude
part of the actual submission.

## Which pending buffers waited for scene work?

Run `python3 -B pending.py "$RUN/ref" "$RUN/boost"` on capture directories
with the same inputs as `fence.py`. Include the matching `recovery.py` on
the module path for deliberate skips. Each JSON line reports one window.
The results narrow down the evidence in stages.

1. Count the pending gaps at commit. Check for the corresponding
   latchBuffers marker. An absent marker gives no evidence of readiness.
2. Keep only buffers still pending at that marker. Exclude intervals
   with an earlier post ready at commit or missing prior post history.
   A marker is earlier than the actual per-layer latch decision.
3. Require the immediate scene predecessor and the contiguous active
   ticks described above. Report all timing ranges using this same set
   of gaps. Count missing periods separately. The two source counters
   distinguish a warp that sampled the producer from a warp delayed by
   work for the next pair. Other or unknown sources can remain.
4. Divide total overlapping scene work by total worker wait, using the
   per-gap times rounded to microseconds. The percentage is undefined
   for zero total wait. This measures queue occupancy during a stall.
   It cannot predict how much earlier the layer would have appeared
   with a different draw order.

An empty set yields null times. The retirement marker can lag actual
hardware completion. A short retirement-to-ready interval alone does
not locate a stall.

See [transaction-level decisions](LATCH-POLICY.md) to check whether
a pending image was eligible for conditional latching.
