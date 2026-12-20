# Reproducing the stale first eye on Adreno 530

The affected path records the Prism Vulkan scene and bounce passes once
per fenced swapchain slot. Each pass draws into the two layers of an
array with multiview mask 3. Static stereo verification alone missed a
stale left eye. A later frame still had plausible binocular disparity.
Test motion independently in each eye.

## Private diagnostic build

Use only in a supervised bench test. The `single` build intentionally
reproduces a faulty recording. Do not wear the headset, distribute the
diagnostic APK or use its timing for a benchmark. In addition to the
normal Vulkan client setup, export these values for building and
verification.

```sh
export PACIFIC_VK_SPLIT_REPLAY=0 PACIFIC_VK_SUBPASS_REPLAY=1
export PACIFIC_VK_MRT_PROBE=single
python3 -B cache/test_scene.py
bash clients.sh vulkan
```

Collect the Prism `XR_MRT` and `XR_REPLAY` messages at startup. Capture
two frames of the animated demo several seconds apart with a stationary
headset. Run `python3 -B cache/motion.py first.raw second.raw` on the
chronological pair. Repeat with `PACIFIC_VK_MRT_PROBE=paired` for
one fixed view per subpass. Keep dimensions, animation, compositor and
driver constant. Unset `PACIFIC_VK_MRT_PROBE` and rebuild for normal use.

The diagnostic records the process's readable KGSL mapping list around
the first recording of slot 0. It samples up to 64 new 4 KiB pages
before each of that slot's first three submissions and after each
completion fence. It never writes to a driver allocation. The extra
waits and reads only exist in a probe build. No private command data
or addresses are logged.

* `pages` reports readable pages out of those sampled.
* `blocks` counts candidate 35-word A530 draw states with matching
  MRT and flag buffer headers. Inline packet copies are excluded.
* `moved` counts states whose two base addresses both advanced by the
  original array pitch relative to the freshly recorded state.
  `bytes` gives the last such pitch.
* `matched` requires a recorded CP_MEM_WRITE to that exact state address
  and a byte-for-byte match between its payload and the current state.
* `other` counts changed blocks outside that pattern.

These are narrow, driver-specific observations. CPU-readable pages,
shared CPU/GPU virtual addresses, packet formats and CPU visibility
after a fence are implementation details. Zero matches alone cannot
rule out mutation. A positive match before the second submit is
particularly useful because it shows a change survived the first fence.

## Device evidence

On the Go with the Pixel Vulkan 1.1.87 driver (0x80180000), the Android
14 test used 640 × 720 per-eye shading with separate 1280 × 1440
resolves. A private packet trace identified active draw-state group 19.
The command stream contained CP_MEM_WRITE packets replacing the
35-word state in each multiview pass. The first submission advanced
both color and flag bases by 1,855,488 bytes, exactly 28,992 × 64.
Layer 0 remained stale when reusing the command buffer.

An independent diagnostic wrote a tiny frame/eye marker into scene and
bounce. Each was sampled after rendering. In hexadecimal, the low byte
on the first two submissions was 01/01 then 12/12. The first two
replays produced 12/23 and 12/34 at **both** intermediates. The bug
was already present before the separate resolves and timewarp.

Selected chronological comparisons count central green-channel pixels
changing by more than 8 out of 460,800 per eye. The stationary headset
saw an animated scene. Sample times differ across trials.

| Producer | Left | Right |
| --- | ---: | ---: |
| Fresh commands with identical uniform scheme | 137,858 | 130,123 |
| Cached draw inside inherited secondary | 0 | 114,160 |
| Cached without correlation mask | 0 | 140,005 |
| Cached single-subpass MRT probe | 0 | 127,933 |
| Cached 4× MSAA with transient attachment | 56 | 133,068 |
| Cached direct fragment ViewIndex | 0 | 111,508 |
| Cached masks 1 and 2 in separate subpasses | 143,613 | 133,784 |

Use the [Vulkan multiview rules](https://docs.vulkan.org/spec/latest/chapters/renderpass.html#renderpass-multiview)
for the expected view-mask behavior. The public
[A5xx register descriptions](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/registers/adreno/a5xx.xml)
describe the MRT array pitch in 64-byte units.

A follow-up on the same driver found both 35-word blocks in 21 readable
pages. Before the first submission neither block had changed. At its fence,
both matched the write payloads for their own destination. They still
matched before and after submissions two and three. The match covers
every word, including both base addresses. This isolates a persisted
driver-generated state change without modifying the command stream.
