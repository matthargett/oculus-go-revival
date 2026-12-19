# Register an isolated MM5 frontend on Pacific

The [bind-only test](../bind/README.md) stopped before component probe.
This optional follow-up asks ASoC to register a single playback PCM and
immediately unregister it while the Go DSP is online. The real
`MultiMedia5` DAI and low-latency `msm-pcm-dsp.1` platform are used.
As in the stock DPCM frontend, the codec endpoint is `snd-soc-dummy`.

There is **no playback backend**. Private registerless MM_DL5 and MM_UL5
widgets terminate the FE driver's two declared routes. Only playback
is exposed. Registration can create in-memory PCM controls including
volume and ADSP command descriptors. The test never invokes them. It
requires devtmpfs off, no sound device nodes, a closed stream callback,
no routing platform, no hardware codec link, no board machine driver
and no Android processes. Keep this in the standalone RAM lab.

## Reproduce offline

Follow the [AVCS lab](../README.md) first, including its exact baseline
relink. Use a fresh output directory. Run from here.

```sh
umask 077
python3 -B test.py
python3 -B build.py "$OUT" "$TREE" "$CC25" "$DEST/fe"
python3 -B ../pack.py "$LAB" "$DEST/fe/query" "$TREE" "$CC25" "$BACKUP" "$FW" "$DEST/fe/direct.img"
python3 -B audit.py "$CC25" "$DEST/fe/query"
python3 -B ../verify.py "$LAB" "$OUT" "$DEST/fe/query" "$DEST/fe/direct.img"
```

The helper checks nine pinned source and object pairs against the
kernel archive, audits the new object's imports and verifies that
the stream callback returns `-EPERM` in the object and final kernel.
The verifier checks the isolated DTBs, exact private firmware hashes,
static init and worker and the archive allowlist. It produces a digest
of the exact candidate. The result parser passed a synthetic transcript
and rejected twelve altered transcripts.

## A single RAM test

Follow the AVCS off-head temporary boot procedure with this candidate.
Keep the jack empty, verify battery, unlock state, slot and both boot
hashes. Never flash. The earlier bind test on one EVT reached ONLINE
at 5.11 seconds, checked 20 samples at 7.12, returned OFFLINE at 7.26
and requested reboot at 7.32. The independent worker and PID 1 limits
remain 25 and 95 seconds. USB and the display are absent during the lab.

After Android returns, verify both boot hashes and check one saved
console with `python3 -B result.py "$CONSOLE"`. The success marker
requires actual card registration, a registered unopened playback
device with a channel map and volume control, zero capture streams,
inactive DAIs and completed teardown. Review any remaining kernel
diagnostics separately. A successful AVCS response alone is insufficient.

This leaves the real SLIMbus backend, CPE startup, analog routing,
headset detection, output level, physical audio and latency untested.

## Pacific EVT result

The temporary boot returned `register=0 ready=1 controls=42 unregister=0
instantiated=0`. The DSP was online by 5.031 seconds, passed 20 samples
without a recorded crash and replied with AVCS state 1. Registration and
teardown were complete by 7.039 seconds. The DSP was offline at 7.183
seconds and PID 1 requested reboot at 7.233 seconds. This elapsed time
includes startup and the observation period. No stream was opened.
