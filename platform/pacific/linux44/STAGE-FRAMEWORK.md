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

## Tested layout and limits

| Volume | Bytes | Verified readback |
| --- | ---: | --- |
| probe.sqfs | 5,324,800 | Bootstrap linker and runtime APEX, 14 filesystem entries |
| framework.sqfs | 501,686,272 | 2,453 entries, 2,204 files and 1,115,192,136 regular file bytes |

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
