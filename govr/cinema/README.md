# Go Cinema

A standalone Android 7.1 player for local movies on Oculus Go. It uses Android
MediaPlayer for decoding, audio and timing, and gives the decoder a VrApi
surface for both eyes. It shares the [curved screen, sphere and menu](../src/client/jni/screen.h)
with GoVR. It requires no network, storage permission, streaming server or account.

**Experimental.** On one stock unlocked Go, VrApi entered 72 Hz mode, the
menu accepted D-pad and Enter events, and MediaPlayer opened
`OMX.qcom.video.decoder.hevc` for the six-second test below. A headset
capture confirmed red in the left view and green in the right. This is a
small synthetic file. Injected key events also exercised the volume-button
menu, and the film list returned automatically at the end. Sustained playback, audio sync and physical controller
delivery still need tests.
The Go's unlocked firmware lists a Qualcomm HEVC decoder in
`/system/etc/media_codecs.xml`. The advertised maximum size of 4096×2160
does not guarantee a particular codec profile, bitrate, audio track or frame
rate. Start with short 8-bit AVC or HEVC Main video and AAC in MP4.

## Build and load

Run from the repo root. If you already have the Linux GoVR toolchain, use
the defaults. Otherwise set these to absolute paths before running the script.

| Variable | Tested build dependency |
|---|---|
| JAVA_HOME | JDK 17 |
| BUILD_TOOLS | Android SDK Build Tools 34.0.0 directory |
| ANDROID_JAR | SDK Platform 25 android.jar |
| ANDROID_NDK_HOME | Android NDK r30 root |
| VRAPI_HOME | VrApi directory from Oculus Mobile SDK 1.35.0 |

The [GoVR setup script](../scripts/setup-toolchain.sh) includes Meta's SDK
download link. Only VrApi is needed from that archive. Use the SDK under its
license. The build uses Bash and zip on macOS or Linux, and generates a
local debug signing key. Keep the key to update the app.

```sh
govr/cinema/build.sh
adb install -r govr/build/cinema/cinema.apk
movies=/sdcard/Android/data/org.gorevival.cinema/files/Movies
adb shell mkdir -p "$movies"
adb push film.mp4 "$movies/"
adb shell am start -n org.gorevival.cinema/.CinemaActivity
```

Use a [launcher](../../README.md#an-actual-launcher-navigable-with-a-gamepad)
to open **Go Cinema** later without ADB. Copy files directly into the folder,
with no subfolders. The app lists MP4, M4V, MKV and WebM files. Return to
the film list and reopen the app to refresh it. **Uninstalling the app also
deletes its movie folder.** Keep the originals elsewhere.

## Optional private Vulkan theater

The experimental ARM64 theater adds a dim circular room behind the menu
and flat cinema screen. Press T or gamepad Y (Triangle) to toggle it. The
regular build keeps the black background. Full-sphere and 180° video skip
the room. Playback, stereo packing and cadence use the same player in both
variants.

First follow the [private Pixel XL driver build](../../vulkan/marlin/app/README.md)
for a dedicated Go. Point `MARLIN_LIBS` at the resulting `arm64-v8a`
directory. The build uses the NDK's glslc and spirv-val tools. To select a
different shader tool directory set `SHADER_TOOLS`. From the repository root
run

```sh
govr/cinema/build.sh --with-theater --with-dts
adb install -r govr/build/cinema/cinema.apk
```

Omit `--with-dts` to skip FFmpeg. The private APK embeds proprietary inputs.
Keep the library directory and build artifacts local. This variant changes
no system driver. A failure to create the room falls back to black if the
application and libraries loaded successfully.

* Vulkan 1.1 draws two views into a 384×384 array using native multiview
  and a view mask of 3. A fixed shader density function concentrates detail
  at the center of each eye. A one-tap inverse resolve per eye writes a
  rectilinear 1024×1024 image into a shared gralloc allocation. This is
  software foveation, with no advertised fragment density map extension.
* VrApi sees two triple-buffered eye textures for the projection. A Vulkan
  fence wait completes the writes before submission. For a nearly static
  head pose the compositor can reuse a room image and its original pose
  for up to half a second. Looking around or recentering refreshes the
  view. Six imported allocations can require about 30 MiB on the tested
  driver. Check timing while moving and playing high-bitrate video.
* The room only replaces the black base layer. MediaPlayer still feeds
  its Android surface swapchain directly to the VrApi cylinder. The
  theater never imports, resolves, reads back or distorts a movie frame.
  The original compositor handles the per-eye crop, projection and lens
  correction. This does not measure internal decoder or compositor copies.

To check projection and density inversion without a device, run

```sh
c++ -std=c++17 -I"$VRAPI_HOME/Include" govr/cinema/theater/test.cpp -o /tmp/theater-test
/tmp/theater-test
```

Check GoCinema logs for `Theater first stereo frame complete`. Inspect both
views of a known stereo test clip, then toggle the room and compare eye
order and aspect. Test seeking, pause, suspend, 60/72 Hz changes and return
to the menu. The headset's sustained performance requires measurement.

## Optional DTS and DTS-HD audio for MKV

Build this variant for Matroska films with DTS as the first audio track.
The original file remains untouched. Allow extra space for an MP4 copy.
On this Go, Android supplied no system DTS audio decoder.

```sh
govr/cinema/build.sh --with-dts
adb install -r govr/build/cinema/cinema.apk
```

The first build needs curl, tar with xz support, make and shasum or sha256sum.
It fetches and checks [FFmpeg 7.1.1](https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz).
Set `FFMPEG_ARCHIVE` to an absolute path to that archive for an offline build.
The standard build skips the download and omits the helper. The optional
executable is separate from Cinema. Its source build script and FFmpeg's
LGPL 2.1 license are included in `assets/ffmpeg/` in the APK. The script
pins the archive SHA-256 and enables only the file protocol.

Choose a local MKV and press Play as usual. Cinema checks the first audio
track's Matroska CodecID. For `A_DTS` it shows **Preparing DTS audio** while
the bundled process copies the first video stream and converts the first
audio stream to two-channel AAC, targeting 256 kb/s. Back, B or Volume
Down cancels preparation. Leaving VR also cancels it. The file is ready
before playback starts. Original packing hints still apply. Keep filenames
such as `Trailer-HalfSBS.mkv` if the movie lacks stereo metadata.

* Use H.264 or HEVC video supported by Android. The helper cannot make
  unsupported video decodable. The player downmixes surround to stereo.
  Subtitles, extra audio and alternate video are omitted.
* The private cache holds up to 8 GiB in total. Preparation requires the
  input size plus 16 MiB within this limit and leaves 256 MiB of free space
  in reserve. Older copies are evicted first. Android can also clear the
  cache. Use **Clear cache** to remove copies without deleting your movies.
* Replay the same file and check `GoCinema` for `DTS cache hit`. The cache
  matches the path, size, modification time and a sample from each end.
  A replacement with all of those unchanged needs a cache clear.
* To test DTS input and cleanup on the host, use the checks below. You
  can pass an absolute FFmpeg path and one or more DTS MKVs to
  `DtsJobTest` to include conversion and replay.

## Automatic stereo

Select a movie and press Play. **Auto** is the default and returns when
you choose a different film. There is no need to cycle formats first.
For flat movies the player checks the following signals in order.

1. [MP4 st3d](https://github.com/google/spatial-media/blob/master/docs/spherical-video-v2-rfc.md#stereoscopic-3d-video-box-st3d)
   and [Matroska/WebM StereoMode](https://www.matroska.org/technical/elements.html)
   specify the split and eye order. The reader follows box boundaries,
   skips media payloads and inspects at most 512 headers.
2. Delimited, case-insensitive filename tags include `HalfSBS`, `HSBS`,
   `FullSBS`, `FSBS`, `HalfTB`, `FullTB`, `H-OU` and `F-OU`. They can
   specify half or full packing when consistent with the container.
   Both example trailers use `HalfSBS`. The Bunny files use `FullTB`.
3. Without a usable tag, the player tries up to two keyframes on a background
   thread. It looks for matching edges in the two halves, allowing a small
   horizontal shift. Playback waits at most 1.5 seconds for this check.
   If a frame cannot be read or the comparison is inconclusive, the player
   uses mono. Repeated patterns may look stereo, and dark scenes or large
   disparities may hide a stereo pair.

A bare SBS or TB tag or an image match gives only the split. A width/height
ratio above 2.7 suggests full SBS and one below 1.3 suggests full TB.
Otherwise assume half packing. Dimensions alone never split an untagged
movie. Eye order defaults to left first. Use an explicit half or full
filename tag to avoid preview decoding. Choose a manual layout to override
detection, force left first, or watch 180° or 360° video. From Auto, one
Left forces mono and one Right forces half SBS.

## Film cadence

Cinema asks VrApi for 72 Hz for 24 or 23.976 fps material, and 60 Hz for
30 or 29.97 fps. It reads the first video track's frame rate or estimates
it from up to 25 sorted presentation timestamps when metadata is absent.
For other rates it minimizes the distance to an integer number of display
ticks per source frame. Unknown rates and ties select 60 Hz. A resume
reapplies the request. Playback speed and audio stay under MediaPlayer
control, so fractional or variable rates can still have uneven repeats.

These short playback checks on an unlocked Go agreed in both VrApi's
reported refresh rate and `/sys/class/graphics/fb0/dynamic_fps`.

| Test film | Layout and video | fps | Hz |
|---|---|---:|---:|
| [Big Buck Bunny 3D](https://bbb3d.renderfarming.net/download.html), Blender Foundation | 1920×2160 full top/bottom, AVC and a 75 s HEVC excerpt | 30 | 60 |
| [Moana, trailer 2](https://thedigitaltheater.com/moana-2026/) | 1920×804 half SBS, HEVC | 24 | 72 |
| [The Mandalorian and Grogu, trailer 4](https://thedigitaltheater.com/the-mandalorian-and-grogu-2026/) | 1920×804 half SBS, HEVC | 24 | 72 |

The trailer tests used local 8-bit HEVC Main transcodes with stereo AAC.
No films are bundled. For a local 24 fps SBS trailer with a supported
audio track, preserve its original frame rate and stereo packing with

```sh
ffmpeg -i trailer.mkv -map 0:v:0 -map 0:a:0 -vf setsar=1 -c:v libx265 \
  -pix_fmt yuv420p -crf 20 -tag:v hvc1 -c:a aac -ac 2 -b:a 192k trailer-HalfSBS.mp4
```

Leave the format on Auto. Search `adb logcat -s GoVR` for
`Cinema started` and `Cinema observed refresh`. A matching panel rate
alone does not establish that every decoded frame arrived on time.

## Controls

| Action | Keyboard or gamepad | Go remote |
|---|---|---|
| Select film | Up/down | Click touchpad to advance |
| Format before playback | Left/right | Change while playing |
| Play, pause, resume | Enter, Space or A | Trigger |
| Cycle format while playing | M or X | Click touchpad |
| Seek ten seconds | Left/right | — |
| Recenter | Up/down | — |
| Return to list or exit | Esc, B or Back | Back |

**With just the headset**, tap Volume Down to advance in the film list.
Hold it for at least 450 ms and release to change format. Tap Volume Up
to play. Volume buttons retain their normal function during playback.
The app returns to the list at the end of a movie. Pausing and resuming
mid-film still need another input.

**With the [Sony gamepad bridge](../../input/GAMEPAD.md)** in full-report
mode, the aqua ring starts on Play. Tilt up for Next or down for Format
and press Cross or R2. Click the touchpad to recenter on Play and hold
still for one second. The D-pad and left stick take priority until a
deliberate tilt or pad click. The ring disappears during playback.
Cross or R2 toggles pause. See [controller diagnostics](../launcher/README.md#checks).

**With a tracked Go remote**, the menu highlights the row under the
controller's forward ray. Aim at Next, Play or Format and pull the trigger.
A missing tracking pose restores the button-only controls in the table.
The pointer is specific to this player. The angular hit test is covered
by host tests. Physical alignment and pairing still need a working remote.

The screen starts centered on your view. Playback pauses when the app
leaves VR. Press play to resume. Half side-by-side
(SBS) and half top/bottom keep the encoded aspect ratio per eye. Full
SBS halves the display width and full top/bottom halves the display height.
Additional modes are 360°, 360° top/bottom and 180° SBS.

## Verify

```sh
tests=$(mktemp -d)
javac --release 8 -d "$tests" govr/cinema/StereoLayout.java govr/cinema/StereoLayoutTest.java
java -cp "$tests" org.gorevival.cinema.StereoLayoutTest
javac --release 8 -cp "$tests" -d "$tests" govr/cinema/DtsJob*.java
java -cp "$tests" org.gorevival.cinema.DtsJobTest
c++ -std=c++17 govr/cinema/cadence_test.cpp -o /tmp/cadence-test && /tmp/cadence-test
c++ -std=c++17 govr/cinema/layout_test.cpp -o /tmp/layout-test && /tmp/layout-test
c++ -std=c++17 govr/cinema/point_test.cpp -o /tmp/point-test && /tmp/point-test
```

To create a six-second full SBS test file with ffmpeg and libx265, run

```sh
ffmpeg -hide_banner -loglevel error -f lavfi -i 'color=c=red:s=640x360:r=24:d=6' \
    -f lavfi -i 'color=c=green:s=640x360:r=24:d=6' -f lavfi -i 'sine=f=440:d=6' \
    -filter_complex '[0:v][1:v]hstack=inputs=2[v]' -map '[v]' -map 2:a -c:v libx265 \
    -pix_fmt yuv420p -x265-params log-level=error -tag:v hvc1 -c:a aac Stereo-FullSBS.mp4
```

Copy it to the movie directory, turn the volume down and play it in **Auto**.
Look for `layout=Full SBS auto=1` in the `Cinema started` log line.
Check that the left eye sees red, the right sees green, a tone plays, and
turning your head leaves the screen in place. Check pause and resume, then
return to the list and start a second film. For a half-SBS movie check that
each eye sees a single scene instead of both copies. Seek past any title
card and compare the two views. For diagnostics use
`adb logcat -s GoVR GoCinema MediaPlayer ACodec`.

On an unlocked Go, starting Grogu trailer 4 with only film selection and
Enter logged `1920x804 fps=24.000 layout=Half SBS auto=1 rightFirst=0`.
A scene beyond the rating card showed a single unsqueezed picture per eye,
and both VrApi and the panel reported 72 Hz. The local encode had no stereo
container flag. Its HalfSBS filename supplied the layout.
