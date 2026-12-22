# Compare framebuffer callbacks with rate votes

A requested refresh rate, SurfaceFlinger's nominal period, the kernel's configured FPS and the observed cadence of MDSS callbacks can disagree. Check them independently.

The Pacific video interrupt handler timestamps callbacks with `ktime_get()`. The overlay callback stores the last timestamp in `fb0/vsync_event` and notifies pollers. This small shell-UID probe observes those notifications for four seconds. It opens both sysfs files read-only. It never enables vsync or changes the display. A disabled callback, a coalesced notification or a stalled reader can create gaps. A callback does not establish when photons changed or when a particular application buffer was scanned out.

## Build and collect

From this folder, use an ARM64 Android NDK compiler. Keep the binary and raw captures local.

```sh
"$CC25" -mcpu=kryo -std=gnu11 -O2 -Wall -Wextra -Werror -fPIE -pie -Wl,-s vsync.c -o "$PRIVATE/vsync"
python3 -B test_rate_report.py
```

In the isolated Pacific activity guest, stage the executable at `/data/local/tmp/apks/vsync` under the shell UID. Insert the following before starting the graphics probe. Keep the activity running for at least four seconds.

```sh
toybox chmod 0700 /data/local/tmp/apks/vsync
mdss=$(toybox mktemp /data/local/tmp/mdss.XXXXXX)
/data/local/tmp/apks/vsync >"$mdss" 2>&1 & watcher=$!
```

During the test also sample `/sys/devices/virtual/graphics/fb0/dynamic_fps`, the display manager votes and the target SurfaceView's SurfaceFlinger latency history. Before stopping the activity, append the callback log to this run's timeline.

```sh
wait "$watcher" || :
toybox cat "$mdss"
toybox rm -f "$mdss"
```

Run `python3 -B rate_report.py "$PRIVATE/rate.timeline"` on the host. Each row is a monotonic kernel timestamp, monotonic reader timestamp and configured FPS. In `dynamicFpsRuns` the pairs represent the rate and consecutive observation count. Zero means an unavailable rate. The interval histogram counts adjacent callbacks within 5% of one 60 or 72 Hz period. Key 0 includes missing events and rate changes. The analysis never turns a multiple-period gap into inferred callbacks or counts a repeated frame as fresh content. For a quiet or disabled callback source, no rate conclusion follows.

When the timeline contains the probe’s SurfaceFlinger history, the checker reports callbacks inside and after the first-to-last actual presentation interval separately. Each dump must use the same `LAYER=SurfaceView…(BLAST)…` line followed by `SF_BEGIN`, the complete `--latency` table and `SF_END`. A long run at 60 Hz after the last presentation provides evidence for idle behavior only.
