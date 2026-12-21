# Frame delivery and gamepad response on one Oculus Go

The Android 14 compositor can latch some ordinary Prism updates one scan earlier.
The largest input gain came from processing the game's D-pad action while the
current stereo frame was still open. Keep the one-submit Vulkan client for now.
The split client is useful for studying the queue.

## What ran

- Temporary Linux 4.4.302 and LineageOS 21 userspace. No boot partition writes.
  Compare the [earlier reference](pacific-pose.md) with seven subsequent RAM boots.
  Both slot hashes matched after each return to Android 7.1.1.
- Same device, native Vulkan Prism load, 1× sampling, screen-space effects,
  640×720 shading per eye resolved to two 1280×1440 images. Each window has
  two 1440×2560 post-warp captures checked for disparity, swaps, duplication
  and motion in both central regions. No through-lens check, physical pad,
  GLES or Dawn comparison in this experiment.
- 13.9038 ms measured period, about 71.92 Hz and 35.96 distinct pairs/s at
  half rate. Approximate durations per window are 80 s of scene counters,
  69 s of layer history and 61 s of scheduler tracing. Count missing periods
  from actual layer intervals. Count gaps in the displayed source sequence
  separately. Neither counts an intentional second warp as a missing frame.
- The timed policy uses SurfaceFlinger FIFO 2 on CPUs 0–1 and the warp worker
  on CPUs 2–3 at nice −10 unless specified. GPU clocks and thermal limits
  stay managed. Full layer results include time outside these temporary
  policies. Interior comparisons trim one second off each trace edge and
  require both sample and present inside. Runs were sequential, fixed order
  and too short to rank rare misses with confidence.
- [Gyro age](../openxr/prism14/PACKET.md) starts at the packet used for the
  warp. Late poses count lookups more than three scans (41.71 ms) before
  presentation. Held poses are excluded from tracked age percentiles.
  Neither metric includes panel illumination.

## What changing SurfaceFlinger bought

The [framework change](../platform/pacific/android14/README.md) keeps one
redundant auto-refresh write eligible under Android's
[AutoSingleLayer policy](https://source.android.com/docs/core/graphics/unsignaled-buffer-latch).
The buffer must be changing and both old and new auto-refresh must be off.
Every other veto and acquire fence still applies.

The guest used an equivalent private ARM64 edit to its exact donor executable,
bound read-only in RAM. It differed by 42 bytes. Emulation exercised 4,096
flag and state combinations plus 44 field checks per binary at each of two
load addresses. The guest hash was checked on each run. A full source-built
OS, other front ends and general app compatibility still need validation.

| Vulkan run | Gaps / periods | Late poses | Gyro median / p95, ms | Fresh pair gyro median, ms |
| --- | ---: | ---: | ---: | ---: |
| 210 original | 9 / 4,991 | 119 | 31.30 / 35.21 | 31.30 |
| 211 modified | 3 / 4,977 | 0 | 31.27 / 31.95 | 31.27 |
| 210 original, later sample | 8 / 4,998 | 100 | 30.87 / 32.09 | 30.37 |
| 211 modified, later sample | 4 / 5,004 | 8 | 30.86 / 31.91 | 30.38 |

Later sampling spends up to 1.25 ms of slack only on an eligible new pair.
The two 211 traces showed 50 candidate transactions and 50 matching native
latches before readiness. No target fence rejection was seen. The controlled
interiors also improved, from 15 / 8,483 missing periods to 7 / 8,480.
A candidate can still finish late. Test against a matching framework rebuild
and repeat with real refresh transitions, dialogs, app switches and resize.

The remaining gaps have different causes. At 211 reference post 937 the warp
worker spent 20.134 ms runnable, including 8.14 ms of observed higher priority
work on CPU 3. Posts 1968 and 2577 swapped 1.60 and 2.02 ms after the prior
panel timestamp. With later sampling, posts 557 and 1269 were ready 11.20
and 23.07 ms before hardware composition started. Time to the end of the HWC
present call was 11.50 and 13.76 ms against a 1.30 ms median. The trace lacks
the full ordinary task schedule and the lower-level composer binder spans.
Instrument both sides of the call before attributing this time to the GPU.

## Giving warp a turn on the Vulkan queue

[Runtime protocol](../openxr/prism14/YIELD.md) and
[client](../openxr/prism14/cache/INTERLEAVE.md). First submit the expensive
multiview scene. Let the worker use the queue once to warp the **previous
published pair**. Both new images stay acquired. Submit lighting and both
resolves, signal one fence, then release and publish the new pair. Both eyes
use a single set of frame constants. The test requires a single producer.
It never presents one newly rendered eye with one old eye.

| Run and phase | Submitted / shown pairs/s | Unseen | Missed periods | Lookup to ready p95, ms |
| --- | ---: | ---: | ---: | ---: |
| 213 one submit | 35.81 / 35.78 | 0 | 4 / 4,973 | 10.92 |
| 212 two submits, 4.5 ms, no yield | 35.90 / 35.91 | 0 | 7 / 4,989 | 17.58 |
| 212 two submits, 4.5 ms, yield | 35.76 / 35.73 | 1 | 3 / 5,002 | 14.12 |
| 213 two submits, 9.5 ms, yield | 35.06 / 34.95 | 1 | 3 / 5,001 | 11.30 |
| 215 repeat 9.5 ms | 35.23 / 35.12 | 1 | 4 / 4,982 | 11.43 |
| 215 measure spacing from scene | 35.81 / 35.75 | 3 | 6 / 4,989 | 11.35 |

Rates use different windows. The two 212 runs included GPU timestamps.
The mean scene / gap / tail was 14.919 / 0.003 / 3.520 ms without yielding
and 14.988 / 2.023 / 3.539 ms with it, 2,880 samples each. The 213 single
control measured 14.925 / 0 / 3.536 ms over 2,856 samples. A gap includes
idle time and unrelated commands. Comparing median GPU job durations would
give a misleading advantage to a split frame.

- 212 handed off 2,784 times and skipped 96, with no errors. Average host
  wait was 5.50 ms. Count complete 72-frame blocks after the final launch
  marker because the prior process can leave final counters in the log.
- Advancing to 9.5 ms gave the GPU more time but the old guard skipped 73
  producer starts. It measured spacing from the short tail. In 215, track
  the expensive submit separately after a successful handoff. Keep the slot
  only with 21 ms of scene spacing and 4 ms since publication. The same APK
  then skipped 14 starts versus 60. All 52 retained starts inside the layer
  window appeared, with one additional retained start outside it.
- Pairs 505 and 1050 overtook unseen pairs 504 and 1049. The worker was
  runnable for 8.76 and 10.50 ms of 10.10 and 11.81 ms spent inside dequeue.
  Handoffs were already 6.02 and 7.28 ms late, beyond the 5 ms cap. Pair 2101
  was also unseen after a 10.06 ms runnable delay. In the worst 21.32 ms
  lookup-to-swap interval, 14.30 ms was runnable time. GPU completion alone
  cannot resolve that wait.

## Scheduling the worker

Two fixed-order comparisons used the same signed client and runtime within
each boot. Only the second window requested FIFO 1 on the warp worker.
The SurfaceFlinger leader stayed one real-time priority higher. Runnable
delays use adjacent wake or preemption to switch-in events in the interior.
The full display window includes scheduler restoration.

| Client and policy | Runnable p95 / max, ms | Over 1 ms | Missed / periods | Late poses | Gyro p95, ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| 214 one submit, ordinary | 0.117 / 7.858 | 34 | 5 / 4,993 | 28 | 31.98 |
| 214 one submit, FIFO | 0.039 / 8.802 | 1 | 6 / 4,999 | 81 | 32.32 |
| 217 revised split, ordinary | 0.117 / 8.132 | 29 | 0 / 5,000 | 0 | 31.95 |
| 217 revised split, FIFO | 0.040 / 0.366 | 0 | 1 / 4,994 | 13 | 32.03 |

217 verified 9,003 of 9,007 worker switch-ins at FIFO 1 over the full trace,
and no unexpected priorities in the interior. Preemptions fell from 6,895
to 117. Excluded 16 and 1 nonadjacent wait records respectively. CPU service
remained near 12.3% of one core for warp and 21% for the compositor leader.
The two scene rates were 35.77 and 35.82 fps. The ordinary run lost pair
686 when warp spent 6.00 ms runnable before dequeue and the producer's
ticket expired. The FIFO run had no skipped pair within either verified span.

One row in **each** 217 window reported the desired time again as the ready
time. Native frames 2271 and 352 had the exact same presentation timestamps
and consecutive neighbors, but different acquire times by 0.770 and 0.175 ms.
Exclude them from strict joins. There were 5,000 / 5,001 and 4,993 / 4,994
matches. Leave the two whole-window displayed pair rates blank.
The display gaps use all consecutive layer timestamps.

The remaining FIFO gap was post 4728. The warp worker had posted 29.89 ms
before commit and the image was ready 14.75 ms before commit. The VSYNC-sf
callback arrived 15.24 ms after the prior presentation against a median
1.24 ms. The leader ran 12 µs after wakeup. All 13 late poses
were contiguous and the existing recovery cleared the extra queue depth.
After the preceding present call began, the leader spent 4.07 ms blocked followed
by 6.10 ms running. Capture timer arm, scheduled expiry, callback wakeup,
binder replies and the driver's retire signal together to distinguish a
late rearm from timer-thread preemption. Raising warp priority cannot
recover a callback that already missed its scan.

## Controller path

[Launcher changes](../openxr/prism14/home/README.md) avoid preparing the
whole panel on every move. In a 24-event horizontal shell test, panel CPU
time fell from 52.88 to 8.84 ms and median key-to-present from 91.99 to
49.55 ms. Those first two tests inferred unique BLAST matches. Repeating
the crop with producer frame IDs gave 48.21 ms. Entering and leaving the
tracking setting also changes help text. The same Linux virtual pad
navigated this route 24 times per build. Full panel, cropped strips and
skipping off-crop commands took 97.06, 69.69 and 60.47 ms median, and
142.73, 101.01 and 85.14 ms p95 respectively. No additional bitmap cache.

The [scene probe](../openxr/prism14/input-lab/SCENE-INPUT.md) marks a
ceramic material in both eyes. Each row alternates four-key blocks, 48
inputs per side. All 384 Linux writes matched the first presentation
of the marked stereo pair. Values are Linux write to layer presentation,
median / p95 in ms.

| Comparison | Baseline | Change |
| --- | ---: | ---: |
| 214 ordinary, add pre-draw poll | 115.97 / 131.53 | 88.45 / 101.67 |
| 214 FIFO, add pre-draw poll | 116.59 / 129.98 | 87.59 / 107.13 |
| 216 ordinary, accept owned directions directly | 89.54 / 108.36 | 60.98 / 73.86 |
| 216 later head sample, same change | 90.27 / 99.09 | 58.65 / 73.31 |

The [direct path](../openxr/prism14/input-lab/GAMEPAD.md) keeps the extra
poll on both sides. First native contact to game callback p95 fell from
29.25 to 0.004 ms in the first window. It handles only owned GAMEPAD
directions in the focused, resumed probe. Preserve framework delivery
for text input, Back and system keys. Stock Prism has no D-pad game action.

Two effects remain important for rhythm games.

1. Eleven marked inputs waited over 5 ms between locating views and
   acquiring the images. Actual eye acquisition took at most 0.078 ms.
   Pair 1428 spent 10.88 ms acquiring the queue lock, then 11.26 ms
   yielding and reacquiring it. A timed condition wait cannot bound
   mutex reacquisition. Trace the producer TID as well as the worker.
   Test skipping a second yield after a long wait only if the previous
   pair has already been sampled. Retain the guard on unseen pairs.
2. Of 135 tracked lookups in the first 10 ms after key-down in 216, 26
   reused the last gyro timestamp. Only 4 of 131 in the 30–40 ms interval
   did. Instrument the IMU socket and sensor thread wakeups before changing
   priorities. The second window's full gyro p95 was 40.90 ms, versus
   32.04 ms in the controlled interior. The 86 lookup-to-present outliers
   above 35 ms after policy restoration all occurred 309.10–312.19 seconds
   into the boot. The last key was at 292.69 seconds.

The virtual pad is internal to Android. Its D-pad can rotate with the
display. Test both real Sony controllers with rapid changes of direction,
packet sequence and button timestamps, simultaneous head rotation, and
an optical reference before setting a prediction offset.

## Lessons from other headsets

[Phoenix on Pico 4](https://github.com/overpressure/phoenix/blob/main/docs/internals/session.md)
separates frame lead, vblank timing and GPU work. Its 5 ms lead belongs to
a different display stack. Prism's output already omits storage-image usage.
[Quest Game Tuner](https://github.com/threethan/Quest-Game-Tuner) and
[Beat Saber GraphicsTweaks](https://github.com/FrozenAlex/GraphicsTweaks)
suggest profiling per title while holding quality settings fixed.
[ALVR's controller notes](https://github.com/alvr-org/ALVR/blob/master/wiki/Controller-latency.md)
explain the overshoot cost of prediction. These are experiment ideas.
We found no verified transferable XREAL kernel change or per-game latency
number. Repeat with reversed order, active head motion, sustained controller
traffic and release builds before changing the system scheduler.
