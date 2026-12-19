# Prism frame pacing report

For a 60 Hz test of different eye sizes, use the
[resolution sweep](SWEEP.md). It separates a full shading pass from a
foveated resolve, logs both extents and checks for late frames. The
profile below measures CPU counters with a fixed 1024² output.

Run the generator with Python 3.9 or newer. It uses the standard library
and writes one offline HTML file. Open that file in a recent browser with
JavaScript enabled. It needs no server or network access.

```sh
python3 report.py /path/to/runs /path/to/index.html
```

The input directory may contain any subset of `gles60`, `pixel60`,
`dawn60`, `gles72`, `pixel72`, `dawn72` and `pixel72-half`, including just
one run. Each run must include `frames.log`, `result.json`, `monitor.json`,
`profile.log`, `scene.log` and `eyes.png`. Keep one scene resolution and
lighting mode per report. The generator checks these against startup logs
and accepts earlier untagged 512×512 runs as the original scene. At 1024
the scene and output dimensions match and fixed foveation must be off.

Review all screenshots before sharing. The report embeds the actual pixels, rejects
unexpected PNG metadata and leaves out raw logs, system paths, absolute
timestamps, head poses and process identifiers.

Select a row or use the run picker to inspect an eye capture and the chart.
Use the slider, arrow keys or pointer to read individual seconds. The
generator verifies 60-return batches, elapsed time, panel observations,
profile window and summary statistics. It excludes the first ten seconds
through the next full batch boundary. P95 and P99 use nearest rank.
The half-rate trial targets two 72 Hz periods per return. Its threshold
uses this longer app period. The raw collector counts against one panel
period and is shown separately. A high VrApi stale rate can accompany
steady submit returns. The measured app rate alone cannot tell how many
fresh images were displayed.

CPU events cover user mode on one render thread. The script divides
collector-scaled counts by the measured sample duration. KGSL counter
deltas cover the whole GPU. Closely matching channels are flagged for
review. Missing events show N/A. Driver busy and clock readings are
sparse samples. A single run per setting on one Go cannot settle thermal
behavior, end-to-end latency or actual display cadence.

## Collect on a dedicated development Go

Install the three Prism apps, broker and Pacific runtime. Use root ADB on
a mounted, awake headset. Select it with ANDROID_SERIAL. This captures
the display and stops each benchmark app before and after its run. Keep
the raw logs and captures local.

```sh
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
"$llvm/aarch64-linux-android25-clang" -O2 -mcpu=kryo counters.c -o go4-count
adb push go4-count /data/local/tmp/go4-count
adb shell chmod 755 /data/local/tmp/go4-count
python3 measure.py --inner 320 --lighting
python3 report.py runs index.html
adb shell rm /data/local/tmp/go4-count
```

Pass `--only pixel60 --output trial` for one setting. Repeat `--only` to
collect a subset. The `--lighting` flag verifies the startup marker for
two directional lights, six screen-space samples and analytic volumetric
shadows. Omit it for legacy binaries. Use `--inner` for the scene width
per eye (320, 352, 384, 416, 448, 512, 640, 768 or 1024). The collector
defaults to 320. Use 512 for the original build. The output stays 1024×1024.
Use an empty output directory. The profiler programs KGSL counters
for the Go's A530 and uses perf_event_open on the Prism render thread.
It leaves clocks and governors alone. Counter readback does not expose
physical tile residency or register spills. Do not infer a miss percentage
when the corresponding total event was unavailable.
