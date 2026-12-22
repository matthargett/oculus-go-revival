# Android 14 on the Go, original media and the frame budget

This follows the [Chromium IPC report](pacific-chromium-ipc.md). The trials
used a temporary Linux 4.4.302 image and LineageOS 21 userspace with ChromePublic
162, the Android OpenXR loader and Monado in a separate process. We tested
the display path with no headset wearer. A submitted frame, a new stereo
source at display time and a new decoded movie picture count different events.

Continue with the [GPU and WebXR measurements](pacific-gpu-pipeline.md) for the native-size benchmark, the browser gates and the Prism comparison.

## Correctness before enabling a driver feature

The first adapter successfully advertised VK_EXT_provoking_vertex, reported
the right features through both aliases and created a device. It got all
the last-vertex colors wrong. Android asked the driver's device function
lookup for that lookup itself. Returning Qualcomm's original function
lost the wrapper on subsequent pipeline creation. Returning the adapter
there fixed linked, instance and device calls. The pinned wrapper verifies
the state layout, then updates the hardware control and its mirror when
creating a LAST pipeline. There is no per-draw processing.

| RAM trial | HAL and mapper | Pixel comparison | Android 14 r10 provoking group |
| --- | --- | --- | --- |
| 260 | Incorrect volume basename | Android did not start | No test |
| 261 | Before dispatch fix | 2,304 of 24,576 incorrect on every pass | Wrong NativeActivity entry point, no test |
| 262 | Corrected dispatch | 147,456 of 147,456 matched | 20 passed, 43 unsupported |
| 263 | Corrected dispatch with cube mapper | 147,456 of 147,456 matched | 20 passed, 43 unsupported |
| 264 | Plus experimental Bresenham | Independent line readback matched all 147,456 pixels | 20 passed, 43 unsupported |

The [focused runner](../platform/pacific/graphics/provoking-cts/README.md)
now uses createTestActivity. It checks all 63 distinct case names and
statuses before accepting a run. All five supported primitive types passed
default, first, last and per-pipeline tests. The 28 cases that stopped at
geometryShader include twelve that would also need transform feedback.
Another 15 explicitly reported missing transform feedback. There were
no failed, waived or warning cases. The new default applies to the
[verified format-list guest](../platform/pacific/graphics/format-lists/PROVOKING.md),
including its cube profile. The stock profile and original binaries stay
unchanged. This is one test group on a single pinned HAL.

### Chromium requires a separate multiview check

The optional [line mode](../platform/pacific/graphics/format-lists/BRESENHAM.md)
passed a single-sample control in 264. In 265 it failed four of the ten
applicable CTS cases, at 2× and 4× MSAA. Matching the rasterizer, texture
and render backend sample controls fixed coverage without changing the
attachment sample count. In 266 all ten passed and 26 were unsupported.
The independent line app matched 442,368 resolved pixels from 432 draws
in 18 variants. Provoking vertex still matched all 147,456 pixels and
the 20 supported CTS cases. We left this additional extension opt-in.

With temporary Chromium features the [ANGLE probe](../browser/pacific/angle/README.md)
reported Vulkan 1.1.87 on Adreno 530 and four OVR_multiview2 views. A
single draw returned exact red and green in separate array layers.
That did not enable WebGPU view instancing. The original projection
sample recognized OVR_multiview2 but checked only OCULUS_multiview at
entry. In 267 the single-line correction enabled the button. Forcing
ANGLE on the command line then rejected all four immersive requests.
Each had a matching GL factory error. The Android OpenXR binding
disables ANGLE before creating its own context. Restarting Chrome
without the overrides on the same boot restored both the benchmark
and the media session.

In 268 we removed both forced implementation switches. Requesting
DefaultANGLEVulkan and the diagnostic SkipVulkanBlocklist feature with
passthrough let the WebGL GPU process use ANGLE Vulkan and left the XR
binding on native EGL. The [readback control](../browser/pacific/samples/AUTOMATION.md#read-both-eyes-after-the-projection-gate-correction)
returned 31 stereo callbacks and 62 native multiview draws. The sampled
1280-wide lines differed in 913, 769 and 914 pixel positions between
eyes at frames 7, 14 and 20. The XR array had two 1280 × 1440 layers
and zero GL read errors. This checks three rows of a gate-corrected
WebGL sample. This leaves full-image validation and WebGPU multiview open.
The launch option is restricted to an isolated test guest.

## Where the 40 fps went

The matched workload is the [reduced mesh diagnostic](../browser/pacific/samples/LOD.md)
with ripple and 4× MSAA. The original WebGPU page uses more geometry
and requires 68.4 fps. None of these rates pass that criterion. At 640 × 720 per eye the diagnostic uses render bundles. At 960 × 1080 it uses
direct encoding. Compare like rows across runs. The original 40.75 fps
measurement also included a Chrome trace. Its in-process compositor
presented at only 65.21 Hz.

The [trace join](../browser/pacific/fences/README.md) found 205 complete
cycles in run 248 and 155 in run 259. In ms per complete cycle, including
scheduler and blocking time, the differences were as follows.

| Chrome boundary | 248 | 259 |
| --- | ---: | ---: |
| Wait start to sending frame data | 1.773 | 4.624 |
| Send to token registration | 9.489 | 11.319 |
| Token lifetime | 10.020 | 11.463 |
| Token end to xrEndFrame entry | 1.421 | 1.528 |
| xrEndFrame | 0.764 | 2.439 |
| Return to next wait | 1.059 | 1.662 |
| Full cycle | 24.525 | 33.036 |

Of the extra 8.51 ms, 5.14 ms fell outside send through token expiry.
The Chrome graphics fence wait averaged 0.282 and 0.261 ms. The GPU
thread used 8.154 and 8.047 ms of CPU per WebGPU cycle. Counting every
GPU submit-to-retire interval as exclusive browser time overstates the
cost. In 259, 132 of 463 browser intervals enclosed a higher-priority
Monado warp, versus none of 613 in 248. This accounted for 3.619 ms
per token. After removing nested time the interval estimate was 9.982
versus 6.963 ms. These measurements overlap the wall-time table and must
not be added to it. Changing the compositor also changed warp frequency
and submission priority. This comparison alone cannot isolate IPC.

## Changes measured on the device

Use the [client call report](../platform/pacific/monado/service/CLIENT.md),
Linux schedstat and the display fence join. The IPC client and service
must be built together. Reusing a projection transform retains the
individual eye pose and FOV. None of these experiments remove fences.
Reported rates use approximately ten seconds of the first benchmark load,
with two or more adjacent presentation timestamps required for a display
interval. These are short diagnostic runs.

| Trial | Per-eye width | Change | Page fps | Fresh pairs/s | Display Hz | Matched s | Missing scans |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 261 | 640 | Measured control | 33.12 | 33.36 | 71.38 | 9.232 | 5 |
| 261 | 960 | Measured control | 29.47 | 29.51 | 71.52 | 9.997 | 4 |
| 262 | 640 | Batch ready image and overdue wake, nice −8 | 36.96 | 36.91 | 70.72 | 9.969 | 12 |
| 262 | 640 | Same batching, nice 0 | 34.71 | 34.61 | 71.32 | 9.997 | 6 |
| 263 | 960 | Batching, nice −8 and one common transform | 33.52 | 33.41 | 71.02 | 9.997 | 9 |
| 263 | 640 | Same options | 37.16 | 37.12 | 71.42 | 9.941 | 5 |
| 264 | 640 | Also batch empty event polls | 37.46 | 37.21 | 70.92 | 9.997 | 10 |
| 264 | 960 | Same event batching, nice −10 | 33.46 | 33.37 | 70.81 | 9.858 | 11 |

At 960 in 261, client API calls occupied 7.55 ms including only 1.71 ms
of CPU. The XR thread waited runnable for about 10.74 ms per frame across
the entire cycle. The service thread already ran at nice −10. Raising it to
−4 would have demoted it. Instead, matching Chrome's nice −8 GPU and renderer
threads for OpenXrRenderLoop reduced runnable time from 313 to 187 ms/s in
262 at nearly identical CPU time per frame. The normal image wait fell
from 0.243 to 0.007 ms for ready images. Positive and busy waits remain.
The client logged restoration to nice 0 when each benchmark ended.

In 263 three missing compositor log rows leave two pickups indeterminate
at 640. The table omits intervals spanning that gap. In 264 all 373 and
334 completed pairs in the respective analysis windows appeared in warps.
Batching event queries reduced mean poll duration from 0.961 to 0.584 ms
at 640 and from 1.096 to 0.642 ms at 960. The gains at 640 did not carry
over at 960. The two clock priorities, order and loads are confounded.
Keeping the stronger boost enabled is unjustified on this evidence.

### What still needs to get faster

The second 640-wide control in 267, after restarting Chrome, delivered
35.76 fps. All 355 scheduled frames reached a warp. We matched 701
adjacent native-window pairs over 9.774 s, or 71.72 warps and 35.71
new sources per second. SurfaceFlinger data was unavailable after that
restart. Keep this result separate from the presentation table.

These are complete cycles from one xrBeginFrame to the next. The gap is
from the last event poll returning to the swapchain image release call.
Only cycles with one frame end and one release are included. CPU figures
are for the thread calling OpenXR. All times are in ms.

| Trial and width | Cycles | Mean | p50 | p95 | CPU | All XR calls | Gap | Gap CPU |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 264, 640 | 371 | 26.790 | 25.416 | 40.203 | 3.995 | 6.897 | 14.834 | 1.143 |
| 264, 960 | 332 | 29.909 | 28.360 | 45.006 | 4.228 | 6.509 | 17.870 | 1.205 |
| 267, 640 | 354 | 27.983 | 25.979 | 44.105 | 4.176 | 6.690 | 16.161 | 1.182 |

At 960, 125 cycles took at least 30 ms. Their mean was 37.433 ms against
25.365 for the rest. Of the 12.068 ms difference, 9.277 fell in this gap
with just 0.045 extra CPU there. Run 267 repeated the pattern with 9.981
of 13.666 extra ms and 0.024 extra CPU. In 264 at 960, the GPU main
thread used 14.1 ms CPU and waited runnable for 6.23 ms per cycle. For
the renderer those figures were 5.66 and 4.78, and for the XR thread
4.24 and 3.87. These threads overlap. The measurements localize the
wait but cannot charge it all to a particular GPU fence.

To reach 37 or 40 fps at 960 requires saving 2.88 or 4.91 ms per cycle.
As a sensitivity check, clipping only gaps above 16 ms to 16 would save
3.36 ms on average in these traces. Clipping API time above 5 ms to 5
would save another 1.90 ms. The combined 40.56 fps is a budget estimate,
not a result. The next experiment should timestamp the renderer submit,
GPU-process command decode, last shared-image token and XR wake for the
same frame. Dispatch the first ready commands earlier, without waiting
for the end of the renderer task, then measure whether less work straddles
the next high-priority warp. Keep the release dependency, a limit of two
submissions and the same pose for both eyes. Compare the tail and fresh
presentation rate as well as the page counter. The 4.51 ms median warp
at 640 already uses about a third of the 72 Hz interval.

### Repeat with Vulkan WebGL enabled alongside WebGPU

Run 268 used the same 72 Hz display and the experimental ANGLE feature
selection. The benchmark used WebGPU with packed instancing. The
projection readback above was a separate WebGL session. The original
geometry uses 793 initial workgroups against 97 for the reduced mesh.
The native-size controls both used render bundles with two outstanding
submissions at most. All runs retained ripple and 4× MSAA.

| Trial, mesh | Eye width | Page fps | Fresh pairs/s | Display Hz | Matched s | Missing scans |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 268, reduced | 640 | 35.61 | 35.51 | 71.02 | 9.997 | 9 |
| 268, reduced | 960 | 32.07 | 32.10 | 70.72 | 9.969 | 12 |
| 257, original | 1280 | 20.58 | 19.96 | 70.12 | 9.969 | 18 |
| 268, original | 1280 | 26.24 | 26.31 | 70.52 | 9.997 | 14 |

The 37 fps result at 640 did not repeat. Even on the native-size
improvement, 253 of 262 fence records were scheduled after the
prediction. Median lateness was 11.99 ms and p95 was 34.88 ms. All
262 eventually reached a warp. This is different from the 14 missing
display scans. All 706 positive native timestamps matched both Vulkan
and SurfaceFlinger. The median and p95 pose-to-present times were
21.48 and 21.59 ms. These measure compositor timing, not photons.

Use [turnaround.py](../platform/pacific/monado/service/turnaround.py)
with each refocus.log to split consecutive server-side app events.
Across 197 and 260 intervals, mean cycle time fell from 49.103 to
38.109 ms. Begin to delivery fell from 35.447 to 33.939 ms. Delivery
to the next begin fell from 13.657 to 4.169 ms. Median client fence
wait actually rose from 18.80 to 19.94 ms but its p95 fell from
61.95 to 37.80. The p95 wait after the fence fell from 9.438 to
0.339 ms. The JS callback median was 2.3 ms and all 359 promises
resolved with a peak of two outstanding. Completion callbacks took
47.6 ms median and 68.9 ms p95 including JS scheduling. These times
overlap. Trial 268 changes several variables relative to 257, so the
gain cannot be credited to the browser flags alone.

At native size, the app needs to save another 11.08 ms to hit 37 fps.
The GPU ran at 652.8 MHz in all 19 polls. Warp GPU time was 3.572 ms
median and its total occupied 25.75% of the window. The client XR thread
used 4.644 ms CPU per 38.107 ms cycle. The dominant gap moved earlier.
From xrLocateSpace return to the next event poll, the mean contribution
was 14.270 ms with 0.879 ms CPU. Poll to release contributed 8.931 ms
with 0.728 ms CPU. A further 4.164 ms came from paths going straight
from location to release. During the 8.47 seconds of scheduler coverage
the GPU main thread used 479 ms/s and waited runnable for 236 ms/s.
It is not credible to spend the entire deficit on the final fence or
on warp alone. Even eliminating all 4.169 ms between frames would
only get to 29.5 fps.

Test two changes independently. First, reduce the Chrome GPU thread's
runnable delay during dispatch and measure earlier XR image availability.
Second, instrument the 793-workgroup ripple pass and the full-resolution
MSAA resolve with GPU timestamps. If the former is limiting, share the
object-space deformation across eyes and retain both eye transforms.
If the latter dominates, test a transient multisample attachment with a
single store of the resolved eye array. Validate the resolved pixels in
both layers. The two reduced benchmarks change geometry, resolution
and in one case encoding. They cannot isolate those two costs.

## AVC and AAC at four boundaries

There are two independent failures. The pinned ChromePublic rejected
AVC/AAC during stream selection, even for a 640-wide control. A system
decoder alone cannot make that Chrome binary select those streams. The
4300 × 4300 movie also exceeds the actual Venus driver limit. Hardware
support for the codec does not imply support for that picture size.

1. **Venus.** RAM trial 259 fed the original access units to the kernel.
   The 1920 × 1080 control, Sloths at 3840 × 1920 and a 1920 × 2160
   Bunny picture matched all visible NV12 bytes by hash. First-picture
   times including setup and verification were 205.9, 185.5 and
   104.1 ms. The firmware reported 4096 per dimension. A 946,523-byte
   Everest access unit failed at VIDIOC_S_FMT with −524 on the H.264
   input queue, before buffer allocation.
2. **Android codecs.** Trial 261 decoded the unmodified beginning of
   the Sloths AVC/AAC file with distinct RGB halves and stereo PCM.
   Three video outputs took 1224 ms including setup. Android's software
   AVC decoder rejected the 4300-square configuration, but its AAC
   decoder accepted the stereo track. The sample archive's Bunny WebM
   uses VP8 and six-channel Vorbis. Both decoded. An auxiliary Bunny
   MP4 cut produced video but no audio output. The separate 1080p mono
   fixture is a control. The original two AVC sample assets are stereo.
3. **Native software.** The original Everest MP4 produced 69 decoded
   pictures and 20 preview swaps in 8.19 seconds. The decoder alone took
   about 8.5 seconds including startup versus 317 ms rendering. The
   native AudioTrack advanced 380,160 stereo frames with zero reported
   underruns. Video lag exceeded three seconds. This preview bypasses XR.
4. **WebXR.** A laboratory bridge decodes the original packets in the
   sample server and sends raw I420 and PCM over its private loopback
   route. It does not replace the compressed movie, add AVC to Chrome's
   demuxer or enable Venus in the browser. Everest is filtered to 1440
   × 1440 top/bottom. Sloths is filtered to 1536 × 768 side by side.
   The mono control selects its left eye. Sloths uses a byte-identical
   32 MiB prefix, bounded to 13 seconds. No film is committed.

In run 262 the original Everest stream advanced 2.410 seconds in 18.366
wall seconds. The first bridge used a separate Web Audio context. It
suspended. In 263 reference-picture selection, four workers, a NEON box
filter and an audio-bearing MediaStream produced 8.213 seconds in 32.321
wall seconds. Per sent frame, scaling fell from 67.90 to 30.65 ms and
socket writes took 76.31 ms. Other work took about 154 ms. These are
concurrent system measurements, not a synthetic decoder throughput test.
The first scaled planes matched a scalar reference.

The immersive Everest session in 263 returned nine observed in-layer video
callbacks over 8.584 seconds. Both browser decoded and dropped counters rose
by 35 in that interval, despite advancing callback timestamps. Treat those
as independent observations. This does not demonstrate smooth playback or
through-lens correctness. The seven-second compositor sample contained a
3.17-second gap in xrWaitFrame while individual polls took under 2 ms.
All 229 measured warps exceeded the 13.9 ms display period. At 133 MHz
the one-layer median was 14.48 ms and at 214 MHz the two-layer median was
15.57 ms. Waiting for the next complete slot then left roughly 10 ms
idle. Over 6.298 seconds the matched display rate was 36.04 Hz.

In 264 the original Sloths left-eye trial passed 214 pictures to the
browser and opened an immersive session, but had no confirmed new video
callbacks inside that layer after the tab went hidden. The 525 XR
callbacks alone would have been misleading. Native audio advanced 9.080
seconds against 8.942 seconds at the socket, with 44 deliberate pauses
totaling 5.840 seconds. Zero AudioTrack underruns did not mean continuous
playback. We then separated video callbacks from the XR and audio clocks.

### Getting new video frames to the active layer

In 265 waiting for preroll reduced the worst measured audio lead from
880 to 33 ms. Across 20.29 seconds the native playback head advanced
9.620 seconds against 9.476 at video delivery. There were 64 holds
totaling 11.573 seconds. The output had no AudioTrack underruns because
it was explicitly paused. The immersive layer still had zero confirmed
new video callbacks while hidden.

Chromium's [Android MediaStream player][hidden] can suspend frame
delivery when the page goes into the background. With temporary CDP
focus emulation in 266, the [bridge](../browser/pacific/samples/ORIGINAL-PLAYER.md)
passed decoded frames with increasing timestamps into an active
XRMediaBinding equirect layer. This is a diagnostic on the same input
bytes. It requires the private server and changes the playback path.
The optional [Chromium source experiment](../browser/pacific/media-delivery/README.md)
limits the exception to an active layer. Its lifecycle host tests passed
but it has not been built into Chrome or run on the headset.

| 266 source and layout | Frame delivered to browser | New in-layer video callbacks | Seconds | Reported decoded / dropped increments |
| --- | --- | ---: | ---: | ---: |
| Sloths side by side | 1280 × 640 | 25 | 3.121 | 55 / 55 |
| Sloths first eye, mono | 640 × 640 | 41 | 3.160 | 62 / 62 |
| Everest top/bottom | 1080 × 1080 | 12 | 3.253 | 13 / 13 |

The drop counters require care. The [player compositor][put] marks a
frame as rendered on PutCurrentFrame. The [XR drawing context][draw]
reads GetCurrentFrame without that paired notification. Replacing a
frame can therefore increment the [dropped count][drop] even when XR
accessed it. A video callback records progress, not presentation of a
specific picture. Short compositor windows ran at 46.37, 42.35 and
37.81 Hz respectively. Neither metric proves real-time movie playback,
audible stereo or correct through-lens video.

The early packet filter skipped 447 disposable Everest packets and
preserved all 453 retained full-picture hashes and timestamps in a
30-second host decode. On the Go, the same first 25 sends covering
1.621 seconds of media took 9.611 seconds in 263 and 7.379 in 266.
The packet and scale changes were tested together. Per picture, the
socket cost fell from 186.43 to 21.90 ms, but the scale interval rose
from 34.52 to 81.18 ms. At least 59.6% of that interval was off CPU.
With three workers in 267 the active phase still used 1124 CPU ms/s
across the workers plus 1658 ms/s of runnable waiting. The XR thread
waited runnable for 358 ms/s against 184 in the benchmark. It produced
12 video callbacks in 3.340 s before the RAM deadline. This is no
evidence of a speedup. The most promising next media path is to import
the hardware-decoded Sloths surface directly and avoid the I420 socket.
Everest still needs a software path or a lower-resolution source.

The experimental compositor recovery in 265 shortened median idle
time on 62 recovered overruns at 214 MHz from 9.807 to 0.610 ms.
The corresponding cycle went from 27.760 to 18.953 ms. The measured
40.37 Hz still missed the panel rate and pose age worsened. Recovery
remains opt-in.

[hidden]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms.cc#L1228-L1259
[put]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms_compositor.cc#L733-L753
[drop]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms_compositor.cc#L1178-L1182
[draw]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_media_drawing_context.cc#L91-L99

## Test boundary

Runs 259–268 used temporary RAM images. Both boot partition hashes
matched their initial values before and after every trial. The Go
returned to Android 7.1.1 on slot B. The highest sampled TSENS value
was 83.6 °C in 263. All observed battery current limit masks were zero
and the samples showed all four CPU cores online. Existing protections
remained enabled. These short runs do not establish thermal steady
state. No one was wearing the headset. The Vulkan case counts are
focused tests, with no new OpenXR conformance certification.
