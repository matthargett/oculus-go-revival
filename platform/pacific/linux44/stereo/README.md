# Test both eyes through SurfaceFlinger

An Android display mode cannot tell us whether the last stage scaled,
copied or reordered an eye. This optional test uses the three exact
[Prism renderer captures](../app/APP-PROCESS.md) from the Go. It checks
their RGB payloads, rotates them clockwise at 1:1 into a BLAST layer and
compares each Android screencap to the original eye. This measures static
composition. It does not measure lens alignment, XR submission or FPS.

Use a charged development Go off your head, the independent timed reboot
and the signed inputs from the [composer test](../COMPOSER.md). Keep all
device artifacts private. Use JDK 17 and the same API 25 android.jar and D8
as the renderer test. Build a separate graphics diagnostic in a private
directory outside the checkout.

```sh
sh stereo/build.sh "$PRIVATE/stereo"
```

Append `--stereo "$PRIVATE/stereo/check.dex"` to the composer build.
The builder requires an exact DEX checksum. This program runs under
Android's graphics UID with no new privileges, in the same role as a
display test client. It cannot run an APK, arbitrary script or supplied
command. It accepts three fixed P6 images. The supervisor copies them into
sealed memory and checks their hashes before exposing private read-only
copies. The Java client checks them again. Other renderer revisions
require reviewing and updating these test vectors.

Before uploading the two SquashFS volumes, transfer the exact captures
under the following filenames. Use a fresh private directory for results.

```sh
adb -s PACIFICRAM push -Z "$FRAMES"/vulkan.ppm "$FRAMES"/gles.ppm "$FRAMES"/dawn-gles.ppm /data/local/tmp/
# Now upload the composer and framework volumes in that order.
adb -s PACIFICRAM shell cat /data/stereo/results/graphics.log
```

After the log reports three captures, run these host checks.

```sh
set -eu
for mode in vulkan gles dawn-gles; do
  adb -s PACIFICRAM pull "/data/stereo/results/$mode.raw" "$RESULTS/$mode.raw"
  "$PRIVATE/stereo/verify-composer" "$FRAMES/$mode.ppm" "$RESULTS/$mode.raw"
done
```

Each raw capture had a 16-byte header and 1440×2560 RGBA pixels.
All six 1280×1440 eye comparisons gave zero RGB error, 11,059,200
pixel positions in total. Vulkan differed between the two eyes at
521,125 positions. GLES differed at 521,230 and Dawn GLES at 521,229.
A separate [hardware test](../PRISM-PANEL.md) exercises the two DSI links.
