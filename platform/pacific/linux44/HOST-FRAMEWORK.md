# Page the Android 14 activity image from a private USB host

A RAM boot of the activity lab normally keeps the entire compressed
framework in sealed memory. The standard [activity volume](STAGE-FRAMEWORK.md#module-index-for-activity-manager)
occupies 479.19 MiB. Reading parts of that volume into the kernel page
cache and staging the initial upload cost additional memory.

An optional FUSE reader leaves the volume on a trusted host. The guest
can reclaim its clean cached pages under pressure. This tests system
headroom while both physical storage controllers remain disabled. It
requires a cable and a cooperating computer throughout the RAM boot.
It cannot predict standalone flash latency or guarantee any particular
amount of memory to a single app.

## Build and run

Use the [activity test](ACTIVITIES.md) with `CONFIG_FUSE_FS=y` and add
`--host-framework "$PRIVATE/metadata/framework.sqfs"` to the image build.
Keep the same verified volume for the server. For a compact image, pass
`--compact-activities` to both commands and point both to the compact file.
Optionally use `--trim-loop-cache` to release the duplicate loop0 cache
after startup. This requires a read-only loop, the exact FUSE backing
inode and a read-only mount. The advisory does not target the underlying
FUSE file. Compare the first `loop0 fadvise=` result, Buffers, MemFree
and foreground direct reclaim against the same guest without the option.

Follow the existing temporary boot procedure with the automatic return
guard. Start the USB host reader promptly, alongside the normal sound and
display uploads. Skip uploading and removing the framework on this boot.

```sh
python3 -B test_host_framework.py
test "$(adb -s PACIFICRAM shell uname -r | tr -d '\r')" = 4.4.302-pacific || exit 1
test "$(adb -s PACIFICRAM shell id -u | tr -d '\r')" = 2000 || exit 1
port=$(adb -s PACIFICRAM forward tcp:0 localabstract:pacific-backing) || exit 1
python3 -B host_framework.py --port "$port" "$PRIVATE/metadata/framework.sqfs" \
    >"$PRIVATE/host.log" 2>&1 &
```

Only use a trusted development machine and preserve the inherited ADB
authentication policy. Monitor `pacific-fw` messages for the host backing
PID and `squashfs ready`. Keep the private server log. It records elapsed
host time from connection, the requested index, cumulative requests,
unique chunk count and bytes sent. Repeated reads of a chunk can
increase transferred bytes. Host time and guest uptime have different
origins.

The local forward lasts until USB disconnect. The server does not
attempt to reconnect after sending any data. Unplugging USB, killing
the server, a timeout or a digest mismatch can break future page-ins and
terminate the running apps. Keep the automatic reboot guard armed.
Verify stock Android and the hashes of both boot partitions afterward.

## Isolation and measurement

* The builder verifies the selected image size and whole-file SHA-256,
  then compiles the SHA-256 of each 128 KiB chunk into the private helper.
  The server independently checks the same whole file. There is no path
  or length from the headset to parse. It can request only a 32-bit
  little-endian chunk index. The final chunk may be shorter.
* A Unix socket accepts one shell-UID peer through ADB. The reader uses
  a private read-only FUSE mount outside the Android root, with one
  root-readable file. It drops privileges before processing requests.
  Every received chunk must match its expected digest before any bytes
  can reach the read-only loop. The reader keeps at most 16 chunks
  (2 MiB) plus protocol buffers. A separate kernel cache can grow much
  larger. The display, audio and APEX mounts retain their usual checks.
* Boot waits up to 75 seconds for a host. A failed chunk transaction
  aborts the helper and pending FUSE reads. The recovery shell, adbd and
  return guard run outside this mount and do not depend on page-ins.
* Compare [memory snapshots](MEMORY.md) with identical APKs, clocks and
  app order. Report MemAvailable, MemFree, Shmem, Buffers and direct
  reclaim events alongside startup timing and per-app presentation
  gaps. Check host reads during each interval. A higher MemAvailable
  estimate can coexist with slow page-ins or little immediately free RAM.
