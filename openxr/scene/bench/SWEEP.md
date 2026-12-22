# Prism 60 Hz resolution sweep

Run these commands from the bench directory on a dedicated, authorized
Pacific with the latest Prism clients and matching runtime installed.
Keep the headset awake, mounted, and facing the same view. Set ANDROID_SERIAL
if more than one Android device is attached. Root ADB may be needed to read
the GPU and panel sysfs attributes. Do not force clocks, bypass thermal
limits, or run competing benchmarks during a trial.

```sh
python3 -B test_sweep.py
python3 -B sweep.py --api pixel --eye 1024 --inner 0 --seconds 180 --screen 18 --out runs/pixel-1024
python3 -B sweep.py --api gles --eye 1280 --height 1440 --inner 0 --seconds 180 --screen 18 --out runs/gles-panel
python3 -B sweep.py --api dawn --eye 1536 --inner 320 --center 16 --seconds 180 --out runs/dawn-resolve
```

For lower host overhead, add `--quiet`. It uses a single filtered
logcat stream, an automatically deleted host temporary file and one
combined shell command every eight seconds to check PID, mount state,
panel, GPU and battery temperature. The USB overhead and observation
frequency differ between collection modes. Keep one mode per comparison.
Use at least 12 measured seconds for screening in this mode. The
`collection.json` metadata records the monitor interval, requested duration, warm-up and screening time. Replay works
for both modes without ADB.

The collector stops the selected app before and after each trial, requests
60 Hz and interval 1, and restores the prior debug properties. Use a new
output directory per trial. Keep the logs and optional `--screenshot`
private. A lost USB connection can interrupt cleanup. Recheck the debug
properties after reconnecting. Their requested values are in requested.json.

Validate the captures offline and print the Markdown comparison with
`python3 -B summarize.py runs/pixel-1024 runs/gles-panel`. The helper
checks reported results against the scene, intervals and monitor log.
It accepts older recordings that only retained elapsed times.

## What to vary

* `--eye` and optional `--height` set the OpenXR texture per eye, in
  multiples of 16. The default height equals the width. The previous
  runtime recommendation was 1024×1024. Half of the physical panel is
  1280×1440, before lens distortion and masking. They are distinct
  sampling budgets.
* `--inner 0` shades every pixel of the requested eye texture. Use this to
  measure genuine full-scene supersampling. First measure 1024×1024, then
  test both sides of any apparent threshold. A setting below 1024 can
  reveal a true full-shading limit even if supersampling fails.
* A smaller nonzero `--inner` sets the expensive shading width at the same
  aspect ratio as the eye texture. The resolve and compositor still process
  the larger texture. Report these as **foveated output** trials with both
  dimensions, never as uniformly shaded supersampling. The center marker
  reports the actual unity-density fraction after capping. The sweep
  explicitly requests 16% by default. For the APK defaults, use
  `--eye 1024 --inner 384 --center 10`.
* `--screen 18` stores an early result and stops gross misses. It keeps
  near-threshold trials running uninterrupted. Use `--seconds 18` alone
  for a short sweep. A short trial cannot establish a sustained result.
  Rerun the best candidate and its next larger neighbor for 180 seconds or
  more with screening off. Repeating in reverse order helps detect thermal
  effects. Use separate runs for each renderer, foveation mode and aspect.
* For offline validation rerun the same command with `--analyze` and the
  actual requested duration (the screen duration for an early stop).
  `--legacy` permits earlier dual-light captures without the center marker.
  Example `python3 sweep.py --analyze --legacy --eye 1024 --inner 320 --api pixel --seconds 60 --out runs/pixel60`.

## What counts as a pass

Warm-up ends on the first complete 60-return batch boundary at least ten
seconds after the first logged batch. Each measured trial includes whole
batches until it reaches or exceeds the requested duration. The analyzer
checks consecutive sequence numbers, positive microsecond intervals,
their sums against monotonic nanoseconds, and a 60 Hz panel and VrApi
rate. A failed app launch, unsupported resolution or inconsistent log
is an invalid trial. It is not an FPS failure.

The conservative acceptance rule requires all of these conditions.

* Mean stereo return rate ≥59.4/s, or 99% of nominal 60 Hz.
* At least 99% of adjacent, non-overlapping 60-return batches achieve
  ≥59.4/s. The windows are near one second only when close to target.
* At least 99% of inferred refresh opportunities have a new return. Each
  interval contributes one return plus the number of additional nearest
  60 Hz periods it spans. Ties at an exact half period round down. A
  33.3 ms interval adds one miss, 50 ms adds two. A compensating short
  return earns no credit. Raw p99 and counts above 25 ms also appear.
* Mean sampled VrApi stale rate ≤0.6/s, zero sampled screen tears and no
  reported throttling.

A sustained pass requires a measured window of at least three minutes.
At 60 Hz the Go typically returns around 59.86/s, so judging every
interval against exactly 16.667 ms would reject normal cadence. The
metrics above distinguish successful stereo submissions from compositor
stale-frame telemetry. Neither provides individual display fence times
or an optical scanout measurement. The result cannot determine physical
latency or the exact number of unique frames seen by the wearer.
