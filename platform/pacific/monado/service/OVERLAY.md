# Cold WebGPU startup and overlay timing

Use one intact, merged Android log per RAM boot with
`PACIFIC_CLIENT_TIMING=1`. Run in this directory.

```sh
python3 -B -m unittest test_overlay
python3 -B overlay.py /path/to/272/log /path/to/275/log /path/to/276/log /path/to/277/log
```

The tool looks for a single M162 session at a time with a 3840×2160
base swapchain and a 2560×1440 projection created on the same thread.
It ignores unrelated standalone 2560×1440 tests. The exact chain
descriptors and failure text are pinned in the parser. Split captures
from concurrent browsers before use. Layer changes outside this one
pair, dropped lines and damaged batches invalidate the comparison.

Count complete xrBeginFrame through xrEndFrame call batches reported
before and after the projection creation record on that thread. A batch
can straddle creation, as the client flushes at frame end. The first
Chromium missing-image CHECK ends the observation even if the browser
overlay keeps rendering. For retries, the next base creation or log end
closes the window. Record the first batch that restores equal cumulative
acquires and releases after a double acquisition and double wait with
only one release. These are API calls, without success codes, layer IDs
or mailbox identities. Log ordering can differ from GPU completion.

| Trial | Base batches | Later batches | Double wait, one release | First balance | CHECK |
| --- | ---: | ---: | ---: | ---: | --- |
| 272 cold | 14 | 285 | 2 | none | yes |
| 272 retry 1 | 0 | 411 | none | — | no |
| 272 retry 2 | 0 | 447 | none | — | no |
| 275 cold | 35 | 71 | 2 | none | yes |
| 276 cold | 25 | 69 | 2 | none | yes |
| 276 retry 1 | 0 | 423 | none | — | no |
| 276 retry 2 | 0 | 352 | none | — | no |
| 277 cold, prime2 | 27 | 1776 | 2 | 68 | no |

The three aborts and the primed cold start all began their later
batches with `BAIVSLLPRE`, `BAAIIVSLLRE`, `BAIVSLLRE`. M162
`OpenXrGraphicsBinding::ShouldRenderBaseLayer` retains the base when a
browser overlay is visible and the custom projection is hidden.
`AcquireSwapchainImages` can acquire both, then
`ReleaseActiveSwapchainImages` retains an unrendered custom image. This
explains why the failed sessions show many more Monado frames than
one might expect at startup. The application may have rendered very
few. A retained slot alone does not diagnose a leak or a bad mailbox.

In 277 the first rebalance was `BVSLLPRE`, a release without another
acquire. The opt-in `PACIFIC_XR_PRIME=2` control completed both real
no-draw callbacks. The benchmark then completed 1710 of 1710 observed
callbacks with stereo poses. The first ten-second window achieved
26.16 fps. Session entry and benchmark performance are separate results.
A single successful primed run cannot distinguish a timing change from
other differences across boots. Use matched cold starts with identical
source hashes, renderer and browser settings, then compare the producer
and consumer layer IDs with the browser missing-image diagnostics. Never
count missing CHECK text as proof that a page or benchmark finished.
