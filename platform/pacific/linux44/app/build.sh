#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
[ "$#" -eq 2 ] || { echo "usage: build.sh PRISM_DIRECTORY NEW_STAGE_DIRECTORY" >&2; exit 2; }
: "${JAVA_HOME:?JDK17}" "${ANDROID_JAR:?SDK 25 or newer}" "${D8_JAR:?build-tools lib/d8.jar}"
src=$1
dst=$2
here=$(dirname "$0")
mkdir "$dst"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$tmp" "$here/PacificApp.java" "$here/PrismNative.java"
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" --output "$tmp" "$tmp/PacificApp.class" "$tmp/PrismNative.class"
cp "$tmp/classes.dex" "$dst/check.dex"
cp "$here/run" "$dst/run"
for n in pixel gles dawn; do cp "$src/prism-$n.apk" "$dst/"; done
chmod 0444 "$dst"/prism-*.apk "$dst/check.dex" "$dst/run"

"${CC25:?arm64 NDK Clang}" -std=gnu11 -Wall -Wextra -Werror -Wl,-z,now -O2 -fPIE -pie "$here/check-native.c" -ldl -o "$dst/check-native"
chmod 0555 "$dst/check-native"
python3 -B - "$dst" <<'HASHES'
import hashlib
from pathlib import Path
import sys
root=Path(sys.argv[1])
files=[root / ("prism-"+name+".apk") for name in ("pixel","gles","dawn")]
(root / "packages.sha256").write_text("".join(hashlib.sha256(p.read_bytes()).hexdigest()+"  "+p.name+"\n" for p in files))
HASHES
chmod 0444 "$dst/packages.sha256"
