# Read-only arm64 framework volumes

Build a private SquashFS mount test and a larger framework tree on a host.
Use these data volumes only in a [supervised RAM lab](FRAMEWORK.md).
Never flash them. The script checks the raw partition hashes
from the March 17, 2024 Sailfish LineageOS 21 [archive](https://archive.org/details/lineage-archive-20240413).
Verify the original OTA using the [LineageOS verifier](https://github.com/LineageOS/update_verifier/tree/9ffcf56a0fe152467da2971f0e6b2b79a42f7890)
before extracting its system and vendor images locally. Keep both derived
volumes and manifests private.

## Host tools

Use Python 3, `dissect.extfs`, `sqfstar` and `unsquashfs`. The tools need
gzip and xattr format support. On Intel macOS 15.8.3, the following build
of [squashfs-tools 4.7.5](https://github.com/plougher/squashfs-tools/releases/tag/4.7.5)
uses the Darwin field name for `stat` access times. It reads xattrs from
PAX records and needs no OS xattr calls or elevated privileges.

```sh
curl -fL https://codeload.github.com/plougher/squashfs-tools/tar.gz/refs/tags/4.7.5 -o sqfs.tgz
echo '547b7b7f4d2e44bf91b6fc554664850c69563701deab9fd9cd7e21f694c88ea6  sqfs.tgz' | shasum -a 256 -c -
tar xzf sqfs.tgz
TOOLS="$PWD/squashfs-tools-4.7.5/squashfs-tools"
make -C "$TOOLS" -j4 'CC=cc -Dst_atim=st_atimespec' XZ_SUPPORT=0 LZ4_SUPPORT=0 \
    LZO_SUPPORT=0 ZSTD_SUPPORT=0 XATTR_OS_SUPPORT=0 mksquashfs unsquashfs
export PATH="$TOOLS:$PATH"
```

Run in this directory. Choose a new output directory for every build.
The regular data passes directly through a pipe. No full tar or extracted
tree is written. For the small image alone, add `--probe-only` and omit
the last check.

```sh
python3 -B test_framework_stage.py
python3 -B stage_framework.py "$SYSTEM_IMG" "$VENDOR_IMG" "$PRIVATE/stage"
python3 -B check_framework.py "$PRIVATE/stage/probe.sqfs"
python3 -B check_framework.py "$PRIVATE/stage/framework.sqfs"
```

The verifier compares every file with its manifest, including hashes,
ownership, modes, links and SELinux labels. SquashFS reports symlinks as
0777. The verifier also checks the APEX payload offsets and ext4 magic.
It expects trusted local manifests and images. Treat any decode warning
or mismatch as a failed build. A development build with fragment packing
and duplicate detection enabled failed full readback on SystemUI.odex.
The tested configuration uses 128 KiB gzip blocks, level 3, without
fragments, duplicate detection or sparse-block detection.

## Optional services image

The default image lacks the tools that the RAM guest uses to monitor storage
and initialize networking. Use `--services` to stage those files for a separate
experiment. This option leaves the probe unchanged and writes an expanded
`framework.sqfs` in the new directory. It cannot be combined with `--probe-only`.

```sh
python3 -B stage_framework.py --services "$SYSTEM_IMG" "$VENDOR_IMG" "$PRIVATE/services"
python3 -B check_framework.py "$PRIVATE/services/probe.sqfs"
python3 -B check_framework.py --services "$PRIVATE/services/framework.sqfs"
```

The image adds eight arm64 programs (`bpfloader`, `dnsmasq`, `ip`, `iptables`,
`ndc`, `sensorservice`, `storaged`, `tc`), five aliases for `iptables` and
`system/etc/bpf` with five named relocatable eBPF objects. The host checks
their ELF headers and the alias targets. It never executes those programs
or loads BPF. Staging does not enable any service. The phone volume daemon
`vold`, boot control libraries and phone init scripts remain excluded.

The tested services image has SHA-256
`e12b5fb4ad8f462a4ba7bc341c61f9af660de9170391d8eaa28ff9b823670e7f`.
A RAM loader pinned to the default image will reject it.

## Tested layout and limits

| Volume | Bytes | Verified readback |
| --- | ---: | --- |
| probe.sqfs | 5,324,800 | Bootstrap linker and runtime APEX, 14 filesystem entries |
| framework.sqfs | 501,686,272 | 2,453 entries, 2,204 files and 1,115,192,136 regular file bytes |
| framework.sqfs with `--services` | 502,464,512 | 2,472 entries, 2,217 files and 1,116,930,352 regular file bytes |

The larger volume keeps the original APEX containers, arm64 framework
and precompiled files, Zygote, service binaries and selected apps including
SettingsProvider, Settings, SystemUI and Trebuchet. It selects the arm64
ABI and primary Zygote. It omits phone init scripts, fstab, slot management,
provisioning, vendor executables and firmware. The standalone phone
mediaserver is 32-bit and excluded. Review the service declarations inside
the signed APEXes before activation.

## RAM test

The Go mounted the probe read-only, including a nested ext4 mount of the
runtime APEX without journal replay. Its 10,473,472-byte payload starts at
byte 4096. Both the bootstrap and runtime linkers had the expected owner,
mode and SELinux label. The [full mount test](FRAMEWORK.md) used 32 nested
loops. Keep one copy of the compressed volume in tmpfs. Writable data,
page cache, dex compilation and graphics allocations share physical RAM.

## Module index for Activity Manager

The service image alone leaves ModuleInfoProvider without a package.
Android 14 then throws `Call to getInstalledModules before metadata loaded`
from AppRestrictionController. Add `--metadata` alongside `--services` to
both the staging and verification commands. This adds only the signed
8,615-byte module index APK and its two parent directories.

The resulting framework volume is 502,468,608 bytes, SHA-256
`7303bcbfc2a52eb4b1aeec48806233b5190698c481784afa37820318540c3912`.
Full readback covered 2,475 entries including the root, 2,218 regular files
and 1,116,938,967 file bytes. Keep the derived image private.

## Smaller RAM image for the activity profile

The activity test keeps the compressed framework in a sealed memory file
until reboot. For a smaller copy, use an existing verified
`--services --metadata` directory and a fresh destination. The original
image remains available for the default loader and KeyMint build.

```sh
python3 -B test_compact_activities.py
bash repack-activities.sh "$PRIVATE/metadata" "$PRIVATE/compact"
```

Add `--compact-activities` alongside `--activities` to the RAM image build
and supply `$PRIVATE/compact/framework.sqfs` to that guest. Each loader
accepts only its pinned size and digest. The default still expects the
original archive. The repacker uses the same 128 KiB gzip blocks at level
6 and verifies all 2,475 entries against the original manifest before
and after compression. All 32 APEX payloads remain in place.

The new image occupies 482,160,640 bytes (SHA-256
`764990b003ae3f5907cdfc15daf53ec46d64db1eaeae9ffb57c9800975d9ab72`).
It saves 19.37 MiB for the lifetime of the guest and 38.73 MiB during
the brief overlap with the upload copy. Linux also uses memory for page
cache and running apps, so `MemAvailable` will vary independently.
