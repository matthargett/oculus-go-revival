# What delays a Prism frame on Oculus Go?

On this Go, the driver can leave the first eye frozen when an app
reuses native multiview commands. Prism can now test both eyes before
display, keep a working single draw or switch to fresh commands.
Fresh native multiview remains the default. **For a low-memory replay
experiment, use paired subpasses with the stereo check.** The single
draw saves CPU recording work relative to fresh commands, but
has not demonstrated a repeatable presentation advantage over paired
replay. No driver or shader compiler patch was needed.

* [Follow pending fences and SurfaceFlinger scheduling](pacific-scheduler.md).
* [Compare replay modes, GLES and Dawn](#live-latch-check) or look at
  [the longer runs](#sustained-comparisons).
* [Check private memory and MSAA](#private-memory-and-msaa) and the
  [GPU counter limits](#which-counters-are-usable).
* [Follow the Dawn Vulkan tests](#why-dawn-vulkan-still-missed-scans) and
  [the SurfaceFlinger timing analysis](#what-still-made-native-frames-late).
* [Reproduce the comparison](#reproduce-the-comparison).

The tests ran in a disposable Android 14 RAM guest on Linux 4.4.302
with the Pixel Adreno 530 Vulkan 1.1.87 driver. The producer runs every
two measured panel periods. One period is 13.9038 ms, so nominal 36/72
means about 35.96 new pairs and 71.92 opportunities to show a new warp
per second. All timing builds used 640×720 intermediate shading per eye,
1280×1440 final eyes, two eye buffers and a full-size detail resolve.

A **missing period** is a skipped refresh in the layer's actual presentation
timestamps. The denominator includes those skipped periods. A new timewarp
of a previous stereo pair is a valid update. **Pose age** runs from the
warp's late pose sample to the recorded presentation. It excludes panel
illumination, sensor acquisition delay and optics.

## Why replay needs a guard

[Target-state captures](pacific-gpu.md) show that the Pixel driver writes
the second layer's address into the draw state while executing mask 3.
That state survives the submission fence. A command buffer replay can
start on the last eye. In a hidden test the first submission put sky and
floor in opposite eyes. Replaying with exchanged views left sky in both.
A fresh recording at those same poses produced the correct reversed
result. A first-frame screenshot would have passed.

The single-draw alternative clips the spare first view of mask 7, maps
views 1 and 2 to the two eyes and only samples those layers. It issues
**one native draw per stereo intermediate**. Scene and bounce are
separate passes. The two full-size resolves and the warp remain separate.
The extra allocation was 3,710,976 bytes. In a qualifying eight-second
window, passed samples were 0.063% below the two-eye model. There is no
sign of an extra full layer reaching the render backend in that test.

[The startup test](../openxr/prism14/cache/STEREO.md) runs automatically
on spare-layer builds. Enable it explicitly for paired replay. It took
126 ms, read 48 bytes before display and retained two recordings across
1,792 submissions in the positive control. The negative control switched
to fresh commands, used 1,792 recordings and passed the subsequent
post-warp motion and disparity checks. A mismatch on the second
submission retries those views with a fresh recording. A first or third
mismatch aborts before session start. It samples one pixel per layer and
pass at startup. Retain the independent post-warp checks on every driver
and build.

## Sustained comparisons

The first two campaigns predate the stereo preflight.
The first used 9 ms lead. The second reversed the native launch
order, raised display service priority, used 12 ms lead and tried one
startup queue adjustment. Windows were about 75 and 113 seconds per app.
Each cell gives missed periods and total periods, then median pose age.
Dawn used its original GLES backend in both campaigns.

| Renderer | 9 ms lead | 12 ms lead |
| --- | ---: | ---: |
| Vulkan separate eyes | 40/5,439 · 35.94 ms | 25/8,166 · 38.48 ms |
| Vulkan two subpasses | 40/5,422 · 35.97 ms | 17/8,154 · 38.57 ms |
| Vulkan single draw | 45/5,445 · 35.96 ms | 26/8,159 · 38.53 ms |
| GLES | 45/5,446 · 36.17 ms | 31/8,176 · 38.86 ms |
| Dawn GLES | 84/5,449 · 36.17 ms | 63/8,161 · 38.91 ms |

A third comparison used a 3.5 ms lead, the queue handoff and delayed
history recovery. The last column describes GPU batches on the shared
context after excluding identified warp work. It includes the resolves.

| Vulkan path | Seconds | Missing | Presented/s | Pose p50 / p95 ms | GPU p50 / p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Single draw | 100.59 | 20/7,235 | 71.72 | 30.43 / 30.78 | 18.756 / 19.985 |
| Two subpasses | 101.00 | 12/7,264 | 71.80 | 30.43 / 30.74 | 18.540 / 19.919 |
| Single draw with affine resolve | 99.50 | 12/7,156 | 71.80 | 30.44 / 30.75 | 18.553 / 19.686 |

The optimized resolve interpolates the unnormalized floor ray from
three vertices and reconstructs UVs from pixel coordinates. Filtering,
lighting and reflections remain in the fragment stage. In the
[image comparison](../openxr/prism14/cache/SCENE.md) at two asymmetric
poses, 99.773% of 7,372,800 pixels matched exactly. No channel changed
by more than one code out of 255. Alpha was identical. The GPU median
fell 0.203 ms and p95 fell 0.299 ms in this comparison. Eight fewer
misses in one run cannot establish that the shader change caused them.

## Where the time went

* Reversing launch order across two boots reproduced a small GPU cost.
  The same-context scene batches took 18.722 vs 18.428 ms median for
  single vs paired, then 18.725 vs 18.481 ms. The p95 differences were
  0.097 and 0.022 ms. A single draw still shades two eyes and executes
  both full-size resolves. The measurements cannot attribute that
  fraction of a millisecond to a specific driver instruction.
* In the first split-eye trace, 25 of 38 covered gaps crossed the
  estimated scan cutoff after latching and before the present call.
  In one short control an image was ready 22.19 ms before commit, but
  the present call began 13.83 ms after commit. The estimated
  refresh deadline was 11.74 ms after that commit. SurfaceFlinger had failed its priority requests.
* The opt-in [normal scheduling priority](../platform/pacific/linux44/DISPLAY-NICE.md)
  left SurfaceFlinger at nice −8 and the hardware composer at −10 on
  this build. The effective capability masks remained zero. This is
  one of several simultaneous changes. The comparison cannot isolate
  its effect.
* In the next single-draw trace 171 of 209 warps taking over 13 ms
  between pose and ready were queued less than 4 ms behind the producer.
  None of 7,842 faster warps with complete queue evidence did so.
  The [bounded queue handoff](../openxr/prism14/HANDOFF.md) lets a due
  warp submit first. The 2 ms bound is on requested sleep. Reacquiring
  the mutex or getting scheduled can take longer.
* A startup-only attempt to drain the queue lasted 58 posts on the
  single-draw run. The extra scan returned after a late acquire.
  Advancing the wake to a 12 ms lead raised median pose age. The
  subsequent trial used a 3.5 ms lead, reserved two scans of queue time and
  targeted only a persistent third scan. See the
  [recovery checks](../openxr/prism14/RECOVERY.md).

The single draw with the optimized resolve still missed 12 periods.
Of the 11 covered by the trace, six had acquire pending at commit, three
fell behind after latch and two had long commit intervals. Only five of
the 35 warps over 13 ms from sample to ready had the close producer
predecessor seen in the earlier trace. The remaining events span
different stages. A single CPU or shader counter cannot explain all of
them.

The first queue controller acted on a six-post delay. Among 35 directly
observed outcomes in these three runs, 33 dropped one queued scan with
no gap. In the other two the queue had already contracted. The buffer
two posts back had latched 10.93 or 9.98 ms before the decision. Skipping
the repeat then made a gap of about 27.8 ms. The updated controller
checks the newer buffer immediately, after a 144-post warmup. It vetoes
recovery on a late check, an already consumed buffer or inconclusive
timestamps. A 64-post cooldown bounds how often it can intervene.

## Dawn on Vulkan

Prism explicitly selected GLES so it could import EGLImages. No adapter
blocklist change was needed on this device. The new
[Dawn Vulkan path](../openxr/prism14/dawn-vk/README.md) uses the pinned
backend, shares the OpenXR Vulkan instance, device and queue, and redirects
two validated resolve framebuffers into the acquired eyes. It rejects
unexpected layouts or sequences. This is a narrow bridge for Prism.
It still issues separate eye draws, four for the two shading passes and
two for the resolves. No WebGPU multiview feature or general browser
compatibility is implied.

The runtime had rejected transfer-source usage even though its Vulkan
images supported it. After correcting that check, the verification build
read the actual acquired eyes on frames 8 and 28. The eyes differed at
684,430 and 741,601 pixels respectively and each eye changed over time.
The run ended cleanly after 412 frames with zero Dawn validation errors.
The timed APK omits those copies. A uniform eye-index experiment removed
two varying loads but added five scene and twelve bounce instruction
slots. There was no clear gain, so the switch stays off.

## Private memory and MSAA

The pressure control had 24 private store sites and 94 or 96 reload sites
in its resolve vertex programs. These are static counts. In the matched
draw the fragment program had zero private access sites yet reported the
same 512 bytes per item and 524,288 bytes per shader processor. Both
pointed at the **same 2 MiB mapping**. Reducing vertex live ranges
cleared both stages’ private-size fields for that draw without changing
the fragment program bytes. Summing stage sizes would double count this
mapping. Neither occupancy nor dynamic spill traffic follows from this
field alone. No compiler patch is justified by this result.

For the MSAA comparison we used two fixed subpasses, explicit scratch
write ordering, 36 Hz production, 72 Hz warp and eight stable one-second
GPU intervals per setting. Each layer window covers about 39 seconds.

| Intermediate coverage | RB_STALL_CCU, million events/s | Relative | Extra bytes | GPU p50 / p95 ms | Missing |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1× | 37.58 | 1.00× | 0 | 18.54 / 19.95 | 5/2,801 |
| 2× | 114.96 | 3.06× | 7,421,952 | 19.37 / 20.81 | 3/2,805 |
| 4× | 1,453.48 | 38.68× | 14,819,328 | 19.70 / 21.00 | 4/2,819 |

These device-wide events are neither elapsed cycles nor a measurement
of tile overflow bytes. The large ratio did not translate to a similar
increase in frame time. This was coverage sampling of a procedural
fullscreen triangle. With sample shading off, internal object edges
may receive little benefit. Keep 1× until a quality comparison justifies
the extra storage.

## Which counters are usable?

The old 50-second KGSL reservation expired between long app tests.
In one sample the stall and busy counters differed by exactly 1,608
over four consecutive reads while both rose by about two billion per
second. All reads succeeded in the same GPU startup epoch. The apparent
rates are invalid. The [lease check](../platform/pacific/linux44/TILE-COUNTERS.md)
discards ten post-expiry app samples from three boots, including the
optimized single-draw stall rate above the credible range. The MSAA
sweeps retained all 32 reservations. KGSL command timings, CPU task
events and SurfaceFlinger timestamps are collected independently.

## Live latch check

The next RAM boot kept the same 3.5 ms lead and added the live check.
Dawn now uses Vulkan. Layer windows are contiguous and their duration
is shown below. The submission rates use the longer client windows
(70.74–75.41 s). Displayed pairs/s counts changes of stereo source ID
over the layer window. Layer Hz also includes new warps of old pairs.

| Renderer | Seconds | Submitted pairs/s | Displayed pairs/s | Layer Hz | Missing | Pose p50 / p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan single draw, affine | 64.33 | 35.961 | 35.954 | 71.78 | 9/4,627 | 30.51 / 30.76 |
| Vulkan two subpasses | 61.61 | 35.961 | 35.953 | 71.74 | 11/4,431 | 30.54 / 30.78 |
| GLES | 59.15 | 35.963 | 35.962 | 71.62 | 18/4,254 | 30.77 / 44.48 |
| Dawn Vulkan | 64.21 | 35.937 | 35.728 | 69.65 | 146/4,618 | 44.19 / 44.62 |

Thirteen source IDs were absent from Dawn's presented sequence. The three
other sequences had none missing. All four apps passed the chronological
motion, lens mask and disparity checks. Two post-warp captures had
128,850 and 129,122 changing central pixels in the single-draw left and
right eyes respectively. The native Vulkan GPU medians were 18.427 and
18.474 ms for single and paired. The earlier near tie and this result do
not justify a universal ranking.

The separate-eye checkpoint retained 1,936 exact layer matches in
26.99 seconds, 6/1,941 periods missing and 30.59/30.82 ms pose p50/p95.
The safety monitor returned to stock when CPUs 2 and 3 went offline,
before the full trace or stereo captures. The short checkpoint is
excluded from the complete-run table. This also interrupted two earlier
boots. Thermal and power controls remained active. The samples do not
distinguish their possible causes.

While posting GLES pair 598 the worker saw that the buffer two posts
back (pair 597) had latched, refreshed and become available for dequeue.
It kept the repeat. The next presentation followed 13.94 ms later.
Across the four full app logs, 71 checks allowed 69 deferrals.
Of those, 63 could be verified against adjacent layer presentations. All 15
matched native Vulkan transitions and all 12 on GLES reduced age without
a gap. Of 36 on Dawn, 33 recovered, two missed a period and one stayed
late. In one failure the pending buffer never appeared on the layer.
Pending status alone cannot prove a queued image will be presented.

## Why Dawn Vulkan still missed scans

Dawn and native Vulkan shared the GPU queue with timewarp. The following
measurements use the full-window runs above and the associated KGSL
traces. GPU active time excludes waiting to start.

| GPU timing, p50 / p95 in ms | Native single draw | Dawn Vulkan |
| --- | ---: | ---: |
| Shared-context batch excluding warp | 18.43 / 19.65 | 21.74 / 22.19 |
| Warp execution | 2.10 / 2.17 | 2.04 / 2.11 |
| Warp waiting to start | 4.11 / 8.17 | 10.40 / 19.33 |
| Pose sample to acquire ready | 6.91 / 10.54 | 12.87 / 21.71 |

Adding one Dawn producer median and two warp medians uses about 25.82
of 27.81 ms before other work. This is a budget estimate.
The main difference is queue waiting.
1,706 Dawn warps queued behind another warp. Of 137 covered gaps, 123
had an intervening display commit. In all 123 the eventual frame had
been requested but was still waiting for its fence at that commit.
An earlier post was already ready in 48 of those cases. These timestamps
cannot distinguish every internal buffer selection decision.

During the held eight-second counter sample, Dawn Vulkan recorded
16.53 million local loads and 0.205 million local-bank conflicts per
second. The two native multiview modes recorded zero for both. The
Dawn Vulkan scene had 494 encoded floating-point comparisons. 321 were
condition-5 [self-comparisons](../platform/pacific/linux44/SHADER-ISA.md).
Dawn GLES had 170 comparisons and just one such self-comparison. This
suggests a difference in exceptional-value handling. Static counts
cannot measure the time spent on those instructions.

## Testing the Dawn bottleneck

The next boot used the same runtime, handoff and 3.5 ms lead. It ran
the separate-eye Vulkan control, then two Dawn experiments. Compare
with the original Dawn Vulkan row from the preceding boot. The shader
diagnostic kept synchronization, WGSL inputs, resolution and lighting
intact. The early encoding build used the original shader.

* The private Prism shader diagnostic changed 119 SPIR-V instructions
  across the three fragment modules. For this experiment only, it used
  ordinary floating-point minimum, maximum and clamp in place of the
  NaN-aware forms. It touched no system or compiler files. Both 1280×1440
  images at each of two deterministic poses produced the same hashes
  as the original shader. Zero divisors can arise on parallel rays.
  Keep this an experiment because [exceptional-value behavior can change](https://registry.khronos.org/SPIR-V/specs/unified1/GLSL.std.450.html).
* [Early command encoding](../openxr/prism14/dawn-vk/README.md)
  prepares the six draws before reserving the two eyes. Uniform uploads,
  actual target selection, queue submission, event processing and
  verification retain the original ownership checks. On live verification
  frames 8 and 28 the two acquired eyes differed at 674,448 and 738,974
  pixels. Both eye hashes changed. All three readback builds reported
  zero WGSL validation errors.

| 3.5 ms lead | Layer seconds | Missed periods | Layer Hz | Pose p50 / p95 ms | GPU p50 / p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan separate eyes | 60.18 | 9/4,328 | 71.77 | 30.52 / 30.76 | 18.86 / 20.18 |
| Dawn Vulkan extrema | 60.51 | 32/4,352 | 71.39 | 30.53 / 44.44 | 18.71 / 19.68 |

Both passed the post-warp stereo checks. The separate-eye run displayed
35.962 distinct pairs/s. Nine gaps in both single and separate-eye runs
at different durations do not demonstrate an advantage. One deferral in
each of these new runs was followed by a gap.

Dawn's median GPU batch fell from 21.742 to 18.711 ms (13.9%). Its
median warp wait fell from 10.40 to 6.83 ms and 212 warps queued
behind other warps, down from 1,706. The raw counts cover unequal
trace lengths. The local-bank conflict rate **did not fall**. It was
0.210 vs 0.205 million/s. This makes the compiler's handling of extrema
a better lead for the timing difference than local memory conflicts.
It does not establish what each comparison costs.

The safety monitor stopped the early encoding test when two cores went
offline. The 27.20 s checkpoint had 96/1,956 periods missing and
44.37/44.69 ms pose age. In roughly the first 27.2 s of the other
windows the original shader missed 79 periods and the extrema experiment
missed 17. These are separate launches. There is no evidence here that
moving CPU encoding earlier fixed the bottleneck.

## Earlier wakeup on the merged Dawn client

We reran both Dawn builds in the same boot with an 11 ms lead, queue
handoff on and recovery off. We changed two runtime settings together
to test whether the extra margin was useful. The native client library
was rebuilt from the combined branches for these two runs. Its hashes
differed from the earlier separately built timing libraries. The merged
readback and early encoding builds matched the original binaries.
Treat comparisons across boots as descriptive.

| Dawn Vulkan | Layer seconds | Missed periods | Layer Hz | Pose p50 / p95 ms | GPU p50 / p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original shader | 69.31 | 151/4,985 | 69.74 | 37.59 / 44.56 | 21.74 / 22.20 |
| Extrema diagnostic | 69.39 | 45/4,991 | 71.27 | 37.67 / 38.13 | 18.71 / 19.66 |

Both passed chronological post-warp stereo checks. The median warp
wait fell from 10.74 to 6.17 ms. The number of warps behind other
warps fell from 1,606 to 148. The local-bank conflict rates remained
close at 0.206 and 0.211 million/s. Earlier wakeup with recovery off
did little for the original shader's miss rate (3.03% vs 3.16%).
For the extrema build, p95 pose age improved by 6.31 ms but the
median was 7.14 ms older and the miss rate increased from 0.74% to
0.90%. Keep the 3.5 ms lead for further low-latency experiments.
The NaN-sensitive optimization remains off by default.

## What still made native frames late?

The compositor can lose a scan with a finished image already in its
queue. In the single-draw trace one image was ready 16.04 ms before
commit. SurfaceFlinger took 10.94 ms to latch and 13.09 ms to enter
the present call. It spent 10.99 ms runnable but off CPU. The estimated
next refresh was 12.25 ms after commit.

We compared the time SurfaceFlinger's main thread was runnable but off
CPU, from commit entry to the present call. The table uses only adjacent
commits with complete task state transitions. An intervening commit
without a matching layer latch is counted separately. A gap can span
multiple missing refreshes. The 5 ms threshold was chosen after inspecting
the gaps and is descriptive.

| Renderer at 3.5 ms | ≥5 ms wait among gaps | ≥5 ms wait among ordinary intervals | Gaps with intervening commits |
| --- | ---: | ---: | ---: |
| Single draw, affine | 6/7 | 7/4,292 | 1 |
| Two subpasses | 4/8 | 2/4,288 | 3 |
| Separate eyes | 1/5 | 8/3,932 | 4 |
| GLES | 3/6 | 6/4,156 | 10 |
| Dawn Vulkan | 4/14 | 54/4,027 | 123 |
| Dawn Vulkan extrema | 4/10 | 11/3,887 | 19 |

All six long-wait single-draw gaps had a ready and posted image at
commit. Most runnable time in each followed a switch out while still
runnable. The trace does not name the task that ran instead. One other
single-draw gap fell outside the trace. Shortening a producer shader
cannot by itself guarantee timely presentation of an already ready
image.

## Can higher display priority recover those scans?

We relaunched the identical guarded single-draw APK with the same
runtime in one RAM boot. A temporary trace monitor logged the main
thread's normal scheduling priority. In the second 61 s capture only,
it requested nice −16 for the same SurfaceFlinger main thread. The
monitor confirmed the setting before and after capture, then restored
−8. It left HWC, real-time scheduling and thermal controls alone.
The table uses intervals with matching latch markers inside each trace.

| Main thread | Runnable p50 / p95 / max ms | Missed periods | Gaps | Intervening commits with acquire pending | GPU p50 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Nice −8 | 0.166 / 1.349 / 14.293 | 12/4,386 | 12 | 5 | 18.428 |
| Nice −16 | 0.063 / 0.511 / 17.408 | 12/4,387 | 11 | 8 | 18.456 |

With adjacent commits and complete transitions, waits of 5 ms or
more fell from 9/4,356 to 1/4,360 ordinary intervals and from 4/6 to
2/3 gaps. In the second capture a 17.41 ms runnable wait coincided
with a double miss even though the image was ready 17.67 ms before
commit. Median warp execution was 2.097 ms in both runs. Shorter
typical CPU waits did not reduce total missing periods. This was one
ordered comparison. It cannot separate priority from launch order or
prove what caused the change in fence readiness.

The longer layer windows include time outside the intervention. They
showed 13/4,986 and 13/4,976 periods missing, 35.962 distinct source
pairs/s each, no missing source IDs and 30.47/30.76 and 30.49/30.74 ms
pose p50/p95. Both launches passed the hidden three-step check and both
post-warp checks. **Do not make −16 the default** on this evidence.
The monitor stayed in the disposable guest. Neither boot partition
changed across the test series.

## Reproduce the comparison

Use the [Pacific guest](../openxr/prism14/README.md) with the board's
calibrated meshes and IMU. Use the opt-in display priority setting and
leave all thermal and battery safeguards active. Use the same application
signing key and geometry across clients. With the prerequisites in the
[scene guide](../openxr/prism14/cache/SCENE.md), the final runtime and
optimized Vulkan app use these additional settings.

```sh
export USE_VK=1 USE_IMU=1 PACIFIC_WARP=1 PACIFIC_VK_REPLAY=1
export PACIFIC_FAST_WARP=1 PACIFIC_WARP_UNIFORMS=1
export PACIFIC_GRID=1 PACIFIC_GRID_ANCHOR=1 PACIFIC_APP_HZ=36
export PACIFIC_GRID_LEAD_US=3500 PACIFIC_FRAME_HISTORY=1
export PACIFIC_WARP_HANDOFF=1 PACIFIC_WARP_DRAIN=1
export PACIFIC_EYE_BUFFERS=2 PACIFIC_PANEL_NATIVE=1
export XR_RENDER_WIDTH=640 XR_SHADOW_CULL=1 XR_DETAIL=1 XR_BEAM_LOD=1
export PACIFIC_VK_SPARE_REPLAY=1 PACIFIC_VK_STEREO_TEST=1
export PACIFIC_VK_RESOLVE=both
```

Use a clean environment for each build. Keep the runtime replay
enabled. Unset `PACIFIC_VK_RESOLVE` for the original resolve, paired
comparison, split eyes, GLES and Dawn. Set `PACIFIC_VK_SUBPASS_REPLAY=1`
for paired after unsetting the spare-layer switch. For separate eyes
clear both multiview switches and the preflight, then set
`PACIFIC_VK_SPLIT_REPLAY=1`. The [MSAA controls](../openxr/prism14/cache/SCENE.md)
also require the preflight and optional resolve to be off.

For GLES and [Dawn](../openxr/prism14/dawn-vk/README.md) clear all three
client replay switches and the preflight. Build the runtime and companion
apps first. Then set `PACIFIC_DAWN_VULKAN=1` and run `./clients.sh dawn`
alone, followed by `./verify.sh` with the same exports. Test
`PACIFIC_DAWN_ENCODE=1` or `PACIFIC_DAWN_EXTREMA=1` separately.
Use `PACIFIC_DAWN_VULKAN=verify` for readback and add
`PACIFIC_DAWN_COMPARE=1` only for a separate fixed-pose comparison.
Remove verification copies, comparison overrides, artificial pressure
and negative controls from timing builds. For the earlier wake tests
rebuild the runtime with `PACIFIC_GRID_LEAD_US=11000`,
`PACIFIC_WARP_DRAIN=0` and `PACIFIC_WARP_HANDOFF=1`.

Capture worker history, layer timestamps, KGSL and scheduler traces from
the same launch in separate files. Use the [deadline
analysis](../openxr/prism14/DEADLINES.md) for attribution and the
[deferral checker](../openxr/prism14/RECOVERY.md) to examine each
intervention. Count all observed presentation intervals, including those
with incomplete history. Omit unmatched rows only from age and stage
estimates. One such row occurred in the first paired trial, one each in
the second single and split trials and one in the short startup control.
The 3.5 ms extrema trial and partial encoding checkpoint each had one
such row, as did each of the 11 ms trials. A trace can also start later
or finish earlier than the layer capture. Check chronological post-warp
captures for independent motion, correct disparity and lens-mask
coverage. This is a single-device development comparison without a
through-lens observer.
