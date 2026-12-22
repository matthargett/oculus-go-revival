# Compare the WebGPU minute to displayed frames

Use a single [native-size minute](../../../../browser/pacific/samples/GPU-PASSES.md)
and the corresponding out-of-process Monado run. Identify the session
using the window numbers and monotonic timestamps from timing.py.
Pass the raw dumpsys latency polling log, with its SURFACE headers.
Do not combine logs across RAM boots.

```sh
python3 -B -m unittest test_webgpu_minute
python3 -B webgpu_minute.py minute.log refocus.log log-7 --window 2
```

The six browser intervals start after warmup. Both XR time and the
page's arrival clock must reach 37 fps in every interval for all37.
A cancelled run can report partial intervals. It never qualifies for
a full minute and cannot anchor a display comparison.

The display analysis uses the last 60 seconds of compositor source
changes, ending at the first warp using the final source. It excludes
time spent reprojecting that last frame after the app stopped. These
are adjacent measurements on separate clocks, not an exact per-frame
join with JavaScript. Check start_ns and end_ns against the session.
Use display.span_s to report how much actually matched. A short match
does not establish sustained panel delivery. Only successive samples
within the same SurfaceFlinger history count. See audit.py for the
distinction between missing scans and warps that never presented.

An explicitly single-sampled `PACIFIC_AA=1` control requires
`--samples 1` on this analyzer. The variant label must include
`-aa1-` and the live MSAA checkbox must be off. The default
still requires four samples. Keep these results in separate rows.
