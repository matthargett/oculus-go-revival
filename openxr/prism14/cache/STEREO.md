# Test stereo motion before displaying the first frame

The A530 can render both views once and then stop updating the left eye
on replay. A static image, valid fences and a successful OpenXR submission
can all miss that failure.

The spare-layer single-draw build enables this test by default.
Enable it explicitly for paired subpasses. An explicit
`PACIFIC_VK_STEREO_TEST=0` bypasses the check for bench controls.
Fresh commands and separate eyes retain their existing defaults.
Use one of these configurations with the ordinary [scene setup](SCENE.md).
Keep the MRT probe and timing instrumentation disabled.

| Replay | PACIFIC_VK_SUBPASS_REPLAY | PACIFIC_VK_SPARE_REPLAY | PACIFIC_VK_STEREO_TEST |
| --- | --- | --- | --- |
| Paired subpasses | 1 | 0 | 1 |
| One draw per pass, spare layer | 0 | 1 | 1 |
| Original mask 3, diagnostic control | 1 | 0 | negative |

The control deliberately exercises the original flat view ID and
single-subpass mask 3 in place of the paired subpasses. Use it on the
bench with the headset off. It is for reproducing the defect only.

Before session start, one hidden recording renders the actual scene and
bounce passes with synthetic poses. One eye looks straight up and the
other straight down. The second submission exchanges them **without
recording again**. The third restores the original orientations. No
OpenXR image is acquired, bound or released for any hidden submission.

The center pixel stores range divided by ten in scene alpha. The sky is
255 and the floor 1.32 m away rounds to 34. Bounce alpha encodes floor
coverage and reads 0 and 255 respectively. The check reads one RGBA8
pixel per visible layer from each pass, 16 bytes per submission and 48
bytes in total. It waits on a fence before using coherent memory and
destroys the scratch allocation after the last fence and command reset.
Visible shaders and the normal replay cache hit path stay unchanged.
Intermediate images additionally request transfer-source usage.

Read the three `XR_STEREO_TEST` rows and the final mode in the app log.
A mismatch on the first or third submission aborts before session start.
If the second submission fails, the third retries those same poses on a
new recording. A successful retry disables caching for the rest of the
session, reported as `mode=fresh`. Only three passing submissions of the
same recording produce `mode=replay`. Check the visible `XR_REPLAY`
counts separately.

This tests view updates at one pixel in each intermediate at startup.
It cannot catch a later intermittent failure or an issue in final resolve,
timewarp, scanout or tracking. Retain the post-timing two-capture check
from [SCENE.md](SCENE.md). If the scene geometry or alpha encoding
changes, update the expected values and the host tests together.

Run `python3 -B -m unittest test_scene test_stereo` inside `cache/`.
The alpha predicate tests compile with a host C++17 compiler.

## Observed on the Go

One Android 14 RAM boot with the Pixel Vulkan 1.1.87 driver on the
Adreno 530 exercised both variants. The source was 640 × 720 per eye
and the two eye outputs were 1280 × 1440 each. The producer targeted
36 Hz with 72 Hz timewarp. Each number pair below is left/right alpha.

| Variant | Hidden submission | Sky eye | Scene | Bounce | Result |
| --- | --- | --- | --- | --- | --- |
| Mask 7 | Initial | Left | 255/34 | 0/255 | Pass |
| Mask 7 | Replay | Right | 34/255 | 255/0 | Pass |
| Mask 7 | Replay | Left | 255/34 | 0/255 | Pass |
| Mask 3 | Initial | Left | 255/34 | 0/255 | Pass |
| Mask 3 | Replay | Right | 255/255 | 0/0 | Stale left |
| Mask 3 | Fresh recording | Right | 34/255 | 255/0 | Pass |

Preflight took 125.809 ms for mask 7 and 126.584 ms for mask 3 in
these two launches. After preflight the mask 7 client recorded two
command buffers across 1,792 submissions. The mask 3 client recorded
1,792 times for the same number of submissions. Neither client
displayed a failed test image.

Two later post-warp captures per client showed motion in both eyes.
The central green-channel check found 135,154/131,249 changed pixels
for mask 7 and 123,116/124,617 with the fresh-recording fallback.
The checked region contained 460,800 pixels per eye. Median stereo
disparity was 15 pixels in both checks. These measurements concern
the captured panel image and do not test through-lens calibration.
