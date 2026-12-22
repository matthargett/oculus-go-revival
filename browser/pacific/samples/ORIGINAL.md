# Inspecting original AVC/AAC streams in the Android 14 guest

The original 4300×4300 Everest fails configuration in the guest AVC decoder.
Venus also rejects this geometry. This optional **software** route decodes
the original AVC and AAC tracks in a separate app. It uses no pre-transcode,
codec flags in Chrome or external network during playback. A browser adapter
must explicitly consume these packets and present them. This alone changes
neither HTML video support nor the official sample routes.

## Build and stage

Follow the normal [sample setup](README.md) through `stage.py --everest`.
Use a private, unpacked [FFmpeg 7.1.1](https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz)
tree (tar.xz SHA-256 `733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1`),
the NDK LLVM bin directory as TOOL and absolute directories below.
The link is static. Keep the APK and films local. Consult FFmpeg's
COPYING.LGPLv2.1 and source/relinking requirements before any distribution.

```sh
export FFSRC=/absolute/path/ffmpeg-7.1.1 FFBUILD="$PWD/build/av-arm64"
bash build-ffmpeg.sh
PACIFIC_ORIGINAL_MEDIA=1 bash build.sh
```

The ordinary app excludes FFmpeg. Stage the optional build, samples.zip,
everest.mp4 and optionally sloths.mp4 in the same read-only guest path
as in the sample README. To reproduce the short SBS check locally, use
the first 32 MiB of the pinned sample's Sloths URL, without remuxing.

```sh
curl -fsSL --proto '=https' --proto-redir '=https' -r 0-33554431 --max-filesize 33554432 \
  https://d25a56pc18k0co.cloudfront.net/sloths_binaural_3840_180_3D-injected.mp4 -o build/sloths.mp4
```

Both the 32 and 64 MiB prefixes have pinned hashes in SampleServer.java.
The clip stops at 13 or 17 s respectively, safely before the truncated
sample. A complete user-supplied Sloths file (2,617,185,648 bytes) requires
a disk-backed guest path and `--es slothsSha256 <known-lowercase-digest>`.
Do not load it into guest tmpfs. The full file has not been tested.
From the guest shell after installing the optional APK, run

```sh
cmd activity start --user 0 -n org.gorevival.websamples/.Main \
  --ez everest true --ez originalMedia true --ez serveOnly true
dumpsys activity org.gorevival.websamples/.Main
```

Use only the private root URL for that 300-second session. An established
stream has its own watchdog. Default video decoding uses three frame threads.
For a separate experiment add `--ez referenceMedia true --ei mediaThreads 4`
to skip H.264 non-reference frames. This trades cadence for decode time,
preserves timestamps and leaves reference deblocking enabled. Monitor guest
memory and thermals. There is no guarantee of real-time decode.

## Wire format

A same-origin fetch to `decoded/everest.frames` or `decoded/sloths.frames`
under the private root gets one close-delimited binary stream. Accept one
decode at a time. Reject ranges, missing tokens, cross-site requests, unknown
clips and unapproved inputs. Each packet starts with a little-endian
uint32 kind, uint32 payload length and int64 presentation time in µs.

* 1 carries 48 kHz stereo signed 16-bit little-endian interleaved PCM.
* 2 carries packed I420, Y then U then V with no row padding. Everest is
  1440×1440 top/bottom, Sloths 1536×768 side by side. Select the first eye
  for mono. A box filter preserves eye boundaries and checks every first
  video plane against scalar output. The sender selects up to 24 pictures
  per second of source time. Use packet timestamps for playback.
* 3 carries UTF-8 diagnostics. Abort on errors or truncated packets.
  On cancellation close the fetch body so the worker releases its decoder.

## Host checks

Use another FFBUILD directory for `bash build-ffmpeg.sh host`, set JAVA_HOME
and run in the samples directory on macOS with both original clips staged.
Swap darwin for linux and omit -liconv on Linux.

```sh
clang++ -std=c++17 -O3 -shared -fPIC -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/darwin" \
  -idirafter "$FFSRC" -idirafter "$FFBUILD" original-stream.cpp \
  "$FFBUILD/libavformat/libavformat.a" "$FFBUILD/libavcodec/aom_film_grain.o" \
  "$FFBUILD/libavcodec/libavcodec.a" "$FFBUILD/libavutil/libavutil.a" -liconv -o build/libstream.so
javac --release 8 -d build SampleServer.java SampleServerTest.java StreamTest.java
java -cp build org.gorevival.websamples.SampleServerTest build/samples.zip build/everest.mp4
(cd build && java -Xcheck:jni -cp . org.gorevival.websamples.StreamTest "$PWD/libstream.so")
```

The 1.2-second fixture checks independently advancing PTS, distinct nonempty
left/right luma, byte lengths and non-silent PCM in both modes. On these
pinned clips full decode sent 29 pictures and 57 PCM packets per clip.
Reference-only sent 18 Everest and 29 Sloths pictures with the same number
of audio packets. These counts measure accepted source data, not XR display.

## Opt-in independent AudioTrack clock

For a native stereo output experiment add `--ez nativeAudio true` to the
guest command above. Disable playback on the browser side while consuming
the same packets. No new Android permissions are necessary. This option
starts an additional AAC demux cursor before the first complete picture has
been written to the socket. The additional cursor fills a bounded, streaming
48 kHz PCM AudioTrack independently of the AVC decoder. The protocol and
per-stream packet ordering are unchanged. The Java sink stops and releases
the track on stream completion or cancellation.

Look for `PacificPCM` records. Head and video times refer to the playback
head and the PTS of the last **socket write**. If audio leads by more than
105 ms the track pauses until the lead falls to 65 ms. A video lead above
42 ms delays the next send, with a 250 ms timeout. This prevents unbounded
drift at the cost of audible holds on a slow decoder. Track pauses, held
time and reported underruns are separate metrics. These data cannot verify
the actual XR presentation timestamp or speaker output. Aborting the
fetch on navigation is essential. Pausing an HTML element alone does not
stop the separately owned clock.

A host AAC continuity check produced 1,408 packets (1,441,792 stereo frames)
from the original Everest file and 610 packets (624,640 stereo frames)
through the first 13 s of Sloths. Each first sample timestamp matched
the accumulated sample count within 1 ms. These counts include the last
complete AAC packet that began before the cutoff.

### First-picture gate

In RAM run 264 the first Sloths picture was served before AudioTrack
had initialized. The 250 ms per-picture wait expired repeatedly, allowing
an 880 ms video lead before audio caught up. AudioFlinger logged a blocked
429 ms write. At cancellation after 18.453 s of audio work the head was
9.080 s, last socket video PTS 8.942 s, peak 1722, 44 intentional holds
totaling 5.840 s and zero reported underruns.

Preroll now fills AudioTrack concurrently with first video decode.
Playback starts after the first complete picture is written. Hold the
second picture until the playback head moves and fail after eight
seconds if it never advances. A first_head_wait_ms record appears only
if the second picture needed to wait.

## Discarding disposable AVC samples before FFmpeg thread assignment

On Pacific run 263 the four Everest H.264 frame workers accrued 0.766,
14.560, 12.758 and 0.458 CPU seconds respectively. Decoder-side
`AVDISCARD_NONREF` checks occur after the frame worker has received
the packet. The pinned stream's pattern repeatedly gives two workers
the non-reference pictures.

Use `--ez packetMedia true --ez referenceMedia true --ei mediaThreads 4`
to skip entirely disposable AVC packets *before* assignment on the
verified Everest input. Keep the decoder-side checks. Keep every packet
with side data, mixed or unknown NALs, out-of-bounds lengths, SPS, PPS,
SEI or reference slices. Sloths keeps its ordinary path. The default is
unchanged. `filtered=` in PacificFrames counts packets skipped so far,
including frame-thread lookahead.

To check exact output, build the host objects as above, substituting
`packet-test.cpp` for `original-stream.cpp` in the host C++ command,
omitting `-shared` and writing `-o build/packet-test`. After verifying
the pinned private film, run

```sh
(cd build && ./packet-test && ./packet-test baseline > baseline.txt &&
 ./packet-test filtered > filtered.txt && cmp baseline.txt filtered.txt)
```

The host test verifies every retained PTS and a full visible Y/U/V
frame checksum. The initial run matched all 453 retained frames through
29.996633 s and screened 447 packets before submission. The differences
in host decode-and-checksum time (23.781 s filtered and 31.932 s baseline)
are a single pair of observations under concurrent load. They cannot
predict device playback speed.

## Smaller stereo packets

The optional `--ez compactMedia true` server mode requires matching
browser dimensions. It keeps source timestamps and all PCM packets.
Top/bottom Everest is 1080×1080 (1,749,600 bytes of I420 per picture).
Side-by-side Sloths is 1280×640 (1,228,800 bytes). These cost 56.25% and
69.44% of the corresponding ordinary picture payloads. The box filter
keeps both eye boundaries aligned on Y, U and V and checks the first
vectorized image against scalar output. These are decoded display sizes.
The underlying compressed input still requires full resolution decode.
