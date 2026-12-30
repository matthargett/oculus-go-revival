#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build a minimal arm64 Android root (bionic linker + libc/libm/libdl/libc++/libz) from Google's
# public Android 14 (API 34) emulator system image. Binaries built for Android 10 or later need
# it: they use thread-local storage the Android 9 root of fetch_root.sh lacks.
# usage: fetch_root34.sh <work dir> <root dir>     (needs about 2.5 GB in the work dir)
set -euo pipefail
W="$1"; ROOT="$2"
HERE=$(cd "$(dirname "$0")" && pwd)
URL=https://dl.google.com/android/repository/sys-img/android/arm64-v8a-34_r04.zip
SHA1=d9f2011131919abe952814e041f16f317242c3fa
D="$W/dl-sysimg34-$$"; mkdir "$D"          # downloads go to a fresh directory, no scripts live there
curl -sS -f -A curl -o "$D/img.zip" "$URL"
echo "$SHA1  $D/img.zip" | sha1sum -c -
unzip -q -o "$D/img.zip" arm64-v8a/system.img -d "$D"; rm -f "$D/img.zip"
# system.img is a GPT disk holding a "super" partition; the system partition inside it is ext4.
python3 -I "$HERE/lp.py" "$D/arm64-v8a/system.img" system "$D/sys.img" >/dev/null
rm -f "$D/arm64-v8a/system.img"
# The C library and the linker live in the runtime module, a zip around another ext4 image.
debugfs -R "dump /system/apex/com.android.runtime.apex $D/runtime.apex" "$D/sys.img" 2>/dev/null
unzip -q -o "$D/runtime.apex" apex_payload.img -d "$D"
mkdir -p "$ROOT/system/bin" "$ROOT/system/lib64"
debugfs -R "dump /bin/linker64 $ROOT/system/bin/linker64" "$D/apex_payload.img" 2>/dev/null
for l in libc.so libm.so libdl.so libdl_android.so; do
  debugfs -R "dump /lib64/bionic/$l $ROOT/system/lib64/$l" "$D/apex_payload.img" 2>/dev/null
done
for l in libc++.so libz.so; do debugfs -R "dump /system/lib64/$l $ROOT/system/lib64/$l" "$D/sys.img" 2>/dev/null; done
chmod 755 "$ROOT/system/bin/linker64"
rm -rf "$D"
( cd "$ROOT" && sha256sum system/bin/linker64 system/lib64/*.so )
