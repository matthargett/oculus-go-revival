# Check a live Prism Activity after Android composition

Use [the launch procedure](README.md) with the [device default](DEFAULT-RUNTIME.md)
or a selected installable runtime. Limit this test to a fresh, isolated
RAM guest that contains no personal data. The screenshot includes the
entire display. Wait for frame 4 in the Activity's own log and leave the
same Activity in front. Run [screen-probe](screen-probe) in the guest as
UID 2000 with the marker runner. In the private host folder save the
runner output, the scoped application log and the raw file. For example,
for the GLES client, use the following commands after the marker finishes.

```sh
bash pull-screen gles "$OUT/gles.raw"
python3 -B verify_screen.py gles "$OUT/gles.log" "$OUT/runner.log" "$OUT/gles.raw"
python3 -B check_screen_controls.py "$OUT/gles.raw"
```

The host helper checks the transport, kernel, shell UID, byte count and
SHA-256. It removes the one guest capture only after verifying the local
copy. Three retained captures consume 42.19 MiB of unswappable tmpfs.
Discard the temporary APK staging copies after all installs succeed as
well. Leave the installed packages alone.

Repeat with vulkan and dawn. The display must be landscape and the
same Prism window must be focused before and after the screenshot.
The first-frame check compares every RGB position in the two released
OpenXR images with the corresponding presentation buffer. The separate
screencap contains a **later animated frame**. It should have distinct
eye halves with positive foreground disparity. Comparing its hashes
to the first frame would be invalid.

The disparity check is scene-specific. It samples 216 foreground blocks,
searches horizontal offsets from −56 to +56 pixels, and accepts a block
only when its best match costs less than half the best match in the other
direction. Dim, ambiguous and extreme offsets are ignored. At least eight
blocks must match in the expected direction and outnumber opposite matches
by at least three to one. Background objects at infinity can have no
disparity. The block count does not measure optical alignment or depth.

## Go EVT, Linux 4.4.302, LineageOS 21 RAM trial 150

The five APKs installed through Package Manager under user 0, then the
three normal Activity starts negotiated OpenXR and reached FOCUSED.
Each runtime check covered 3,686,400 pixels with zero RGB mismatches.
The guest reported a window of 2560×1440, two 1280×1440 sources and FFR off.

| Client | XR frame 1, different eye pixels | Later SF frame, different eye pixels | Matched blocks +/− | Median offset |
| --- | ---: | ---: | ---: | ---: |
| GLES | 532,760 | 638,276 | 75 / 0 | 18 px |
| Vulkan | 532,740 | 699,516 | 75 / 0 | 17 px |
| Dawn on GLES | 532,760 | 650,622 | 75 / 0 | 17 px |

Replicating the left eye in memory failed all three controls. Reversing
the eye order gave 78, 74 and 73 negative blocks with zero positives.
The check does not verify the lens mesh, timewarp, actual emitted light
or calibrated motion. The optional orientation reader was connected but
reported phase 1 and tracked=0 during these samples.

## Launching from a clean guest

On boot 153 the guest went to sleep after 60 seconds without input.
The gyro and accelerometer both stopped producing records and the pose
reader exited. A later wake restored app rendering. It did not restart
the reader. A successful Activity status with no focused window was
misleading. Check the actual window, the XR session and the motion
stream separately.

Run [launcher-probe](launcher-probe) through the same private UID 2000
runner. Select one operation per copy, for example

```sh
sed 's/^op=select$/op=prepare/' launcher-probe > "$OUT/run"
```

* Use `prepare` once after user unlock and before installing APKs. It
  changes only the observed 60-second timeout to five minutes in the
  temporary user. It sends the Android wake key if needed. Check
  `PacificIMU` for ongoing samples before assuming the reader survived.
  Use `restore` only after a successful prepare, in the same guest. A
  reboot also discards the temporary settings.
* After install success, select `cinema`, `gles`, `vulkan` or `dawn`. The
  helper resolves MAIN + LAUNCHER for the selected package and supplies
  the resolved component as a launcher would. It waits for that app's
  window. A package-only start can fail without CATEGORY_DEFAULT.
* Wait for movie completion or an XR frame report. For live Prism,
  run the separate `screen-probe` above. A resumed app can lack a cold
  start or Displayed record. Keep the cold-start assertion in the full
  verifier. Report a resumed capture independently if evidence is missing.

Boot 155 exercised prepare and restore on the Go. Zygote could not
fork Dawn. The launch reported success but Vulkan kept focus and the
probe rejected it. During movie playback a full window dump also held
the window manager lock for up to 870 ms. The probes now restrict
their window queries to the display section. Run `python3 -B test_launcher.py` for the
package, focus, wrong-device, sleep and restore checks. These operations
do not calibrate, restart or synthesize tracking.
