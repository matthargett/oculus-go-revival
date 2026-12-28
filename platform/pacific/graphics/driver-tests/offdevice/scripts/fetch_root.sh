#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build a minimal arm64 Android root (bionic linker + libc/libm/libdl/libc++/libz) from Google's
# public Android 9 (API 28) emulator system image. usage: fetch_root.sh <work dir> <root dir>
set -euo pipefail
W="$1"; ROOT="$2"
URL=https://dl.google.com/android/repository/sys-img/android/arm64-v8a-28_r02.zip
SHA1=e209114dd0dfc2f4e0d328f5fd7367fec39ee1bd
D="$W/dl-sysimg28-$$"; mkdir "$D"          # downloads go to a fresh directory, no scripts live there
curl -sS -f -A curl -o "$D/img.zip" "$URL"
echo "$SHA1  $D/img.zip" | sha1sum -c -
unzip -q -o "$D/img.zip" arm64-v8a/system.img -d "$D"; rm -f "$D/img.zip"
# system.img is a GPT disk; the ext4 partition starts at sector 2048. Read it with debugfs, no mount.
IMG="$D/arm64-v8a/system.img?offset=1048576"
mkdir -p "$ROOT/system/bin" "$ROOT/system/lib64"
debugfs -R "dump /system/bin/linker64 $ROOT/system/bin/linker64" "$IMG" 2>/dev/null
for l in libc.so libm.so libdl.so libc++.so libz.so; do debugfs -R "dump /system/lib64/$l $ROOT/system/lib64/$l" "$IMG" 2>/dev/null; done
chmod 755 "$ROOT/system/bin/linker64"
rm -rf "$D"
( cd "$ROOT" && sha256sum system/bin/linker64 system/lib64/*.so )
