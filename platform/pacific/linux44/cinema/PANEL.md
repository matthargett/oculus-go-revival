# Test movie layer orientation on Pacific

A portrait Activity removes the window rotation but a packed landscape
movie still needs a 90-degree transform. To separate those costs, build
a private diagnostic APK after [preparing the clip](README.md).

    CINEMA_PANEL=1 bash build.sh
    bash test.sh

This build packages the normal full SBS movie and an optional second
HEVC stream. The FFmpeg step transposes decoded pixels clockwise, then
checks the entire YUV sequence after inverse rotation and verifies that
the encoded AAC packet data is unchanged. The extra stream is lossless
relative to the decoded picture. Its higher bitrate and decoder cost
make it unsuitable as a pure benchmark of rotation. It is a control
for one clip, with no changes to the user's library.

Use the [direct player](DIRECT.md) and include `--ez frame_samples true`.
For the normal 768×216 clip the Activity requests a 90-degree codec
rotation. Add `--ez panel_clip true` to use the 216×768 clip and request
zero codec rotation instead. The Activity rejects that extra on a landscape
or texture surface. Both variants center a 720×2560 video layer on the
1440×2560 panel, with the left picture above the right.

Check the transform and client/device composition in a SurfaceFlinger
dump while the movie is visible. Take a separate screenshot for each
variant while the app has focus. Verify both against the *same* original
SBS source.

    python3 -B movie-check.py assets/cinema.mp4 "$RAW"

Keep those captures out of the [cadence comparison](TIMELINE.md).
A screen capture or full display-service dump can perturb playback.
The temporary software decoder path and the rotating display composer
can have different outcomes on a different kernel or device.

## Compare a padded decode width

A 216×768 portrait stream can occupy a 256×768 buffer with an active
crop. In one screencap the horizontal borders of the landscape image
expanded outward by about 2.8 pixels each. To test whether removing
the buffer crop changes this, include `--ez aligned_clip true` on a
separate portrait direct launch. This selects a third private asset.
Its width is 256 and the encoder pads the original with 20 black pixels
on each side. The build strips those margins when checking the decoded
YUV against the same SBS reference. The AAC check is unchanged.

On the full panel the centered layer is 854×2560. The visible movie
within its margins should be 600.47 pixels across the narrow dimension,
compared with 600 before rounding. Verify the active crop and composition
in the dump and run the same screenshot check against the original
landscape reference. The aligned asset is an experimental control.
It changes the encoded stream and layer size, so use the original
assets for a like-for-like repeat of earlier timings.
