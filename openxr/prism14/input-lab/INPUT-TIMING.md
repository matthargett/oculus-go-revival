# Timing a D-pad change in Prism Home

The launcher draws on changes. This optional probe ties one key down to
one selected tile, its stereo draw and the corresponding display fence.
It runs only on the Android 14 AArch64 Pacific RAM lab. A display fence
cannot measure light output, Bluetooth delay or time inside a gamepad.

### Reproduce

Use the same host build environment as [Prism Home](../home/README.md)
and set ANDROID_NDK_HOME to an NDK with API 34. From this directory run
`bash home-builder.sh` and stage the resulting home-probe.apk in place
of the lab's home.apk. To compare against full repaint, save the first APK,
rebuild with `PRISM_FULL_REDRAW=1 bash home-builder.sh` and use another
otherwise identical boot. Builds inject the probe into scratch copies.
The regular launcher build has no native library or probe.

With Prism Home focused, run [sample-home](sample-home) through the
lab's unprivileged test shell. It sends 24 D-pad changes at varied offsets
using Android's gamepad source. Save its stdout as timeline-home and the
corresponding PrismHome logs as home.log in one directory. Avoid including
a second activation or a second launcher process in the same window.
The shell source bypasses physical input and Linux event delivery.
For a physical run, omit the scripted key loop, keep the layer samples
and inspect logged InputDevice ID, vendor and product IDs. The isolated
lab does not expose a radio stack to Android by default.

Run `python3 -B analyze.py RUN_DIRECTORY --csv events.csv` and
`python3 -B test_input_timing.py`. Times are MONOTONIC. The Java key
timestamp and uptime check are whole milliseconds. Event-based intervals
can overstate hardware latency by less than one millisecond due to
rounding. Native producer IDs and present fences come from the same
ANativeWindow. The private API is gated to SDK 34 and a known ABI.
A resize can reconnect the existing window, which clears frame timing.
The probe re-enables it before drawing.

If producer history is unavailable, the parser reports BLAST-inferred
rows separately. It accepts only a unique ready and present pair after
the application draw and before the next key dispatch on the exact
launcher SurfaceView. It excludes other layers, ambiguous matches,
unstable clocks and dropped draws. Present time is a display fence,
not an estimate derived from requested time.

### Initial device comparison

The two launcher tests used a 2560×1440 stereo surface and 24 shell
gamepad events per boot. Both used the strict BLAST fallback during
the first version of the probe, before the window reconnect fix.

| Path | CPU panel raster p50 | Upload p50 | Key to present p50 / p95 / max |
| --- | ---: | ---: | ---: |
| Full repaint | 52.88 ms | 2.06 ms | 91.99 / 120.29 / 138.89 ms |
| Same-row crop | 8.84 ms | 3.98 ms | 49.55 / 60.65 / 62.46 ms |

All 48 draws had one unambiguous matching display sample. A p95 from
24 events is the second largest value. The data cover horizontal D-pad
transitions and the launcher's idle renderer. In-game timings need their
own stereo source ID and application input timestamps.
