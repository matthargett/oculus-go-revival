# Let timewarp submit between stereo passes

Prism normally submits the entire scene in one Vulkan queue operation.
A warp that arrives during that operation can wait behind both the
scene and the lighting and resolve work. This optional experiment
submits the multiview scene first. It lets PacificXR queue a warp of
the previous stereo pair before submitting the lighting pass and both
full-size resolves. This tests a scheduling opportunity. It does not
preempt the GPU.

Build the Vulkan app alone with the usual Android 14 client setup.
The following options reproduce the 640 × 720 source and 1280 × 1440
outputs per eye. Keep this setting local to the Vulkan client build.

```sh
export XR_RENDER_WIDTH=640 XR_DETAIL=1 XR_BEAM_LOD=1 XR_SHADOW_CULL=1
export PACIFIC_PANEL_NATIVE=1 PACIFIC_VK_SPARE_REPLAY=1 PACIFIC_VK_RESOLVE=both
unset PACIFIC_VK_STEREO_TEST
python3 -B cache/test_interleave.py
PACIFIC_VK_INTERLEAVE=yield bash clients.sh vulkan
```

Use the same interleave mode for `verify.sh`. Build the runtime with
`PACIFIC_WARP_SPLIT=1` and its required scheduler options to test the
handoff. Other runtimes can still run the two submissions in succession.

| PACIFIC_VK_INTERLEAVE | Queue submissions per frame | Warp opportunity | GPU timestamps |
| --- | ---: | --- | --- |
| `0` (default) | 1 | No | No |
| `control` | 2 | No | No |
| `yield` | 2 | Yes | No |
| `profile-base` | 1 | No | 4 |
| `profile-control` | 2 | No | 4 |
| `profile` | 2 | Yes | 4 |

## Queue and stereo checks

Both passes reuse the same frame constants. The scene's image barrier
makes its results available for sampling on the same queue. Only the
second submission writes the external eye images. Its fence covers
both submissions before the slot can be recorded or written again.
Both swapchain images remain acquired through that submission, after
which the app releases both and publishes a single projection layer.
The [startup guard](STEREO.md) also uses both submissions, with no
external images and no handoff.

The app uses a private diagnostic entry point, `xrYieldWarpPACIFIC`,
looked up on the active OpenXR instance. It accepts the running
session. There are no concurrent producer calls on this queue. The
runtime must return exclusive host access before the helper returns.
Success means it submitted a warp of the previous pair. A timeout
means it skipped the opportunity. A missing procedure or an error
disables further attempts. In every case the app still submits the
second command buffer before publishing either eye.

Require `XR_SPLIT mode=yield proc=1 result=0` or the equivalent
`profile` line. Over each 72-frame window, check the handoff, skip
and error counts and mean and maximum host wait times in microseconds.
Check `XR_STEREO_TEST`, then verify motion in both eyes in two
post-warp captures. Startup checks alone do not establish motion in the
final images.

The three timed modes use the same four bottom-of-pipe timestamps and
the [existing timer](../timing/README.md). In these modes only, read
the three `XR_DRAW` intervals as follows, in microseconds.

| Log field | Interval |
| --- | --- |
| `scene` | Stereo scene |
| `lighting` | Gap between the two portions, including any queue idle time and intervening work |
| `resolve` | Stereo lighting and both resolves |

In `profile-base`, the two middle stamps are adjacent in one command
buffer. Compare the gap against both timed controls. A gap cannot
identify which work executed or establish display latency. Confirm
presentation behavior with untimed builds and the runtime frame history.
