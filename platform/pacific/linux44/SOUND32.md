# Android 14 software audio provider

The ARM64-only guest cannot start the donor audio HAL. Sailfish ships the
primary and submix stubs in arm64. Its m1s1 service and HIDL 5.0 factories
are 32-bit. Without those factories, AudioFlinger exited during construction.

This host step builds a private read-only ODM companion for the
[staged framework](STAGE-FRAMEWORK.md). Keep the signed OTA, partition
images and local derivatives private. Never flash this volume. The output
is a derivative with filtered configuration and no independent signature.

## Reproduce

Use the same verified Sailfish partitions and host tools as the framework
build, plus the NDK's `llvm-readelf`. Set `FRAMEWORK_JSON` to the full guest
manifest and `OUT` to a new directory. Put the tools on PATH.

```sh
python3 -B test_sound32_stage.py
python3 -B stage_sound32.py "$SYSTEM_IMG" "$VENDOR_IMG" "$FRAMEWORK_JSON" "$OUT"
python3 -B audit_sound32.py "$SYSTEM_IMG" "$VENDOR_IMG" "$FRAMEWORK_JSON" "$OUT"
```

The audit checks the partition hashes, runtime and VNDK APEX identities,
the selected 32-bit ARM objects and their versioned imports, both service
declarations, the policy XML and the complete SquashFS readback. The
tested `sound32.sqfs` contains 40 inodes, 26 files and 2,549,412 bytes of
regular file data. Its compressed size is 1,028,096 bytes. Its SHA-256 is
`4eb4e8ac2bc0ee998c290c34b2e3d8930273a119998a245fe2221d95f55450d2`.

## Scope and evidence

The 20 unchanged ELF files are the m1s1 service, two factory implementations,
the default primary and remote submix modules, and their library dependencies.
The mounted APEXes supply 16 additional VNDK libraries, four Bionic libraries
and the 32-bit dynamic linker. The ODM manifest contributes only the default
HIDL 5.0 IDevicesFactory and IEffectsFactory instances. The policy retains
one stereo PCM output, a silent mono input, remote submix and volume tables.
It has no effect plugins, hardware primary, modem, Bluetooth or USB HAL.

The RAM guest must mount the volume read-only at `/odm` before starting
hwservicemanager. The 64-bit policy reader uses `/vendor/etc`. Bind the ODM
policy directory there and retain the existing display manifest and SELinux
directories from the sealed vendor image. The guest needs AArch32 execution
and a dedicated linker search path for the ARM32 providers. Never expose
`/dev/snd`. The speaker and microphone names in the policy refer to Android's
logical default stub.

On the Go, RAM boot 130 registered both HIDL 5.0 factories. AudioFlinger
opened the default PCM16 output at 48 kHz with a 480-frame HAL buffer and
960-frame mixer buffer. Remote submix opened a 4,096-frame pipe at 48 kHz.
These are buffer sizes. Latency, signal delivery and physical playback
require independent tests.

## RAM boot and diagnostic

The staging helpers come from the separate services input change. If they
are in a second checkout, add its `platform/pacific/linux44` directory to
`PYTHONPATH`. Use the [RAM volume profile](ram-volume/RAM-VOLUME.md).
Keep the existing display, health and `--framework services` options and
add `--software-audio` alongside `--ram-vold`. The new flag is optional.
Omit it for the baseline. For the audio run, upload `sound32.sqfs` to
`/data/local/tmp/sound32.sqfs` before uploading the framework volume.
The loader seals and checks the exact size and digest before mounting.
The HAL runs as UID 1041 with no extra groups or capabilities. The guest
also starts audioserver, media metrics and media extractor.

Boot 130 logged both factory registrations and the guest service list
included `media.audio_flinger` and `media.audio_policy`. Check the service
list and use `dumpsys media.audio_flinger` to inspect output threads.
Those services alone do not provide MediaPlayer or codec decoding.

To build the experimental software loopback check, set `JAVA_HOME` to
JDK 17, `ANDROID_JAR` to an SDK 25 android.jar and `D8_JAR` to the
build-tools d8.jar. The build runs a synthetic marker test on the host.

```sh
bash app/submix/build-probe.sh "$PRIVATE/submix"
```

In the prepared guest, upload the read-only `submix.dex` to
`/data/local/tmp/submix.dex` and use the output `run` as the framework
lab's shell-UID `apptest/run` after activity and audio services are ready.
The probe requests low-latency mode and prints the negotiated mode,
timestamps, underrun count and three write-to-read delays if matching
PCM returns through REMOTE_SUBMIX. Mode 1 means the request was granted.
The delay includes application scheduling and buffering in both directions.
It cannot measure physical sound latency. The probe never selects a microphone
and does not save recorded PCM. A permission, routing or correlation failure
is an inconclusive measurement.
