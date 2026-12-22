# Check changing stereo frames through Android 14 composition

A one-frame capture can pass while a layer stays stuck. Run the three
Prism APK renderers in RAM with an independent shell process holding
one BLAST layer per backend. Sample scene times 0, 1 and 0 seconds.
The surface stays alive between samples. A frame advances after a
successful screencap. Compare the readbacks on the host and deliberately
try the previous image as a negative control.

This uses the real APK renderer code, system graphics drivers and
SurfaceFlinger. It bypasses Activity startup and the XR runtime. RGB
passes through CPU readback and a bitmap. The 300 ms hold and disk-format
files on tmpfs make this unsuitable for a performance or latency test.
The display receives a raw clockwise rotation without lens correction.

## Reproduce in the integration checkout

Use the [renderer prerequisites](../app/APP-PROCESS.md), the sample
exchange from `openxr/scene/full-eyes/apk`, the static comparator in
`stereo` and the ART and health profiles. Verify all APK signatures on
the host. Keep every input and output private. Start here in
`platform/pacific/linux44` with an empty private host output folder.

```sh
bash app/build-render.sh "$APKS" "$PRIVATE/apptest" --motion
sh motion/build.sh "$PRIVATE/motion"
c++ -std=c++17 -O2 stereo/verify-composer.cpp -o "$PRIVATE/compare"
```

Follow the timed health boot procedure with a charged, offline development
headset off your head. Use a 156 s guard and omit the separate static
stereo option. Check the temporary transport, 4.4.302-pacific kernel
and UID 2000 before transferring anything. Push the two directories
before the display and framework volumes.

```sh
adb -s PACIFICRAM push -Z "$PRIVATE/motion" "$PRIVATE/apptest" /data/local/tmp/
adb -s PACIFICRAM shell '
  cd /data/local/tmp && chmod 0755 apptest motion &&
  chmod 0444 apptest/* motion/* &&
  chmod 0555 apptest/check-native apptest/run-*'
```

Push the health display and full framework volumes per the lab guide.
Wait for the verified mounts, SurfaceFlinger, Zygote and Android
permission service. The measured run started at 68 seconds of uptime.
Once the guest has copied and sealed both volumes, their two upload
copies can be removed from tmpfs. Allow at least 250 MiB for the
sequence. Use a fresh boot for each run.

```sh
adb -s PACIFICRAM shell 'touch /data/local/tmp/launch-1'
# Wait for "finished exit=0 signal=0" in log-1.
adb -s PACIFICRAM pull /data/local/tmp/log-1 "$PRIVATE/render.txt"
adb -s PACIFICRAM pull /data/local/tmp/motion "$PRIVATE/captures"
python3 -B app/verify-framework-app.py "$PRIVATE/render.txt" --render
python3 -B motion/verify-motion.py "$PRIVATE/captures" "$PRIVATE/render.txt" "$PRIVATE/compare"
```

Confirm the normal OS returns and compare both boot hashes. The render
verifier checks the package identities, GPU messages and eye hashes.
The motion verifier checks publication, capture order, both eye images,
reset and stale controls. All 18 images matched on the Go. Deliberately
comparing the first capture with the second rendered frame produced
760,455 to 765,073 mismatches per eye. The framework still reported
`mProcessesReady=false` and `mSystemReady=false`.
