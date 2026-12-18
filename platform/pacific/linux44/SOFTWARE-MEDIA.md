# Android 14 software video and audio checks

The [audio guest](SOUND32.md) lacked the 32-bit Sailfish `mediaserver`.
Codec2 clients also waited indefinitely for the software component store.
This option adds the player and its system libraries to the sealed ODM
volume, then starts the existing ARM64 software codec APEX. The player,
audio HAL and Codec2 each use a separate linker configuration. No phone
media HAL, physical audio device or additional device nodes are exposed.

## Build and run

Use the verified partition images and host tools from the audio guest.
Set `OUT` and `PROBES` to new directories. Keep all donor content private.

```sh
python3 -B -m unittest test_sound32_stage test_media_stage
python3 -B stage_sound32.py "$SYSTEM_IMG" "$VENDOR_IMG" "$FRAMEWORK_JSON" "$OUT" --software-media
python3 -B audit_media.py "$SYSTEM_IMG" "$VENDOR_IMG" "$FRAMEWORK_JSON" "$OUT"
bash app/media/build-probe.sh "$PROBES"
```

The probe needs `JAVA_HOME`, `ANDROID_JAR`, `D8_JAR`, Android build tools
on PATH, zip and FFmpeg with libx265 and AAC. Set `FFMPEG` to override
the executable. The APK uses a disposable local test key.

Add `--software-media` alongside `--software-audio` on the existing
`lineage_lab.py` RAM build. Supply the combined `$OUT/sound32.sqfs` as
`/data/local/tmp/sound32.sqfs` instead of the audio-only volume. It is
11,878,400 bytes with SHA-256
`28c11abc486ce032c6725af93e30be7c06ba8c5120ca68c5af95552e06528a6c`.
Never flash this image. Omitting both media flags preserves the audio
volume hash. The host audit checks 169 player and 112 software codec ELF
objects and reports versioned imports with unversioned providers separately.

In the isolated guest, place the read-only probe files in `/data/local/tmp`.
Use the existing UID 2000 app test runner. Run the decoder and playback
checks separately while the framework is alive.

```sh
/system/bin/sh /data/local/tmp/media-run
cmd package install /data/local/tmp/player.apk
cmd activity start -W -n org.gorevival.media14/.Player
```

The decoder prints separate AAC and HEVC results. The Activity opens the
AAC asset by file descriptor, checks playback progress and logs
`PacificPlayer`. A shell-only `media-run player` can fail during package
attribution if the package service is unavailable.

## Measured on Go

A 4.4.302 RAM boot registered Codec2 1.2 `IComponentStore/software` and
Binder services `media.player`, `media.resource_manager` and
`media.resource_observer`. Both software decoders reached end of stream.

* HEVC returned all 12 synthetic 128 × 96 frames with correct left/right
  luma inversion and presentation timestamps from 0 to 916,666 µs.
* AAC returned 48,128 stereo frames at 48 kHz. The decoded left channel
  measured 1,000.33 Hz and 2,043.86 RMS in signed 16-bit units.

The initial shell playback attempt failed to resolve attribution after
`system_server` exited. Decoder success alone establishes neither real-time
movie playback nor physical sound output.
