# Android 14 framework in RAM

The Sailfish system and vendor files occupy 2,098 MiB. The Pacific
recovery lab gives `/data` 768 MiB of tmpfs. A [filtered read-only
SquashFS volume](STAGE-FRAMEWORK.md) fits in 478.45 MiB and leaves room
for temporary data. It has no init entry point. Never flash it.

## Go test result

On a Pacific EVT running 4.4.302-pacific and Android 14 recovery, the lab
mounted the volume and **all 32 APEX payloads read-only**. The payloads
mounted on loop1 through loop32 in 2.53 seconds after SquashFS was ready.
The runtime linker was visible and the mount table confirmed 32 entries.
A snapshot showed 1,506,380 KiB available out of 2,698,924 KiB total.
The timed reboot returned to the 3.18 kernel with both boot hashes unchanged.

Mounting makes the files accessible. It does not establish APEX activation,
a running Android framework, a working display service or app launches.

## Offline inventory

Run against the verified March 17, 2024 LineageOS 21 Sailfish system and
vendor images with Python and `dissect.extfs`.

```sh
python3 -B framework_audit.py "$SYSTEM_IMG" "$VENDOR_IMG"
```

The 32 APEX containers total 380.5 MiB. All 55 distinct JAR paths in the
classpath declarations resolve across the system and 22 APEXes. Android's
`derive_classpath` determines which conditional entries apply and in what
order. The optional `--estimate-deflate` models a broader file set than
the staged volume. Use the actual volume size for transfer planning.

## Before a framework boot

1. Keep physical storage isolated. Use Pacific init, a timed return and
   disposable data. The phone fstab marks userdata formattable. All three
   donor zygote-start actions invoke an A/B verifier that can mark a slot
   successful. Exclude both. Recovery owns the Binder context and the
   kernel lacks PID namespaces, so a second init in a chroot is insufficient.
2. Check linker namespaces, APEX activation, SDK and classpath derivation,
   ART boot and odsign. Verify service manager, installd, keystore,
   low-memory handling and Pacific display services.
3. Start the primary Zygote with `--start-system-server`. Require stable
   `system_server`, Binder `activity` and `package` services, a successful
   package query and an Activity Manager launch with a visible frame.
   Recheck boot hashes and slot after the timed return.
