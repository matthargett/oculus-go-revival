# Isolating the first WebGPU benchmark load

Use the [disposable CDP setup](AUTOMATION.md). Run these as separate
invocations. The runner uses the page's own checkboxes and benchmark
button and records both checkbox values. When repeating the same URL
it first leaves the previous document via the barebones example.
This avoids inheriting a disabled benchmark button on Android.

```sh
page=webgpu/input-selection-benchmark.html
VARIANT=no-ripple node cdp.mjs "$page"
VARIANT=neither node cdp.mjs "$page"
node cdp.mjs "$page"
VARIANT=no-msaa node cdp.mjs "$page"
```

Only the third invocation uses defaults. Compare the sample's own
result against the threshold it reports. A session with no result,
a disabled button or an incorrect checkbox state is inconclusive.
The [pinned benchmark](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/input-selection-benchmark.html#L1100-L1136)
does not report actual fps on failure at the initial two shapes.
For that load the optional observer records the first callback
timestamp, waits for the first callback at least five seconds later,
then counts subsequent completed callbacks until at least ten seconds
elapse. It stops at that boundary. Use `firstLoad.fps` only with a
complete session where callbacks returned without throwing. Check
`frameRate` against the guest display. This is a page callback rate.
Use the runtime frame history separately for actual presentation
timestamps and repeated pairs.
