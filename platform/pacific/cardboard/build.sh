#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
cd "$(dirname "$0")"
umask 077
: "${CARDBOARD:?}" "${ANDROID_NDK_HOME:?}" "${JAVA_HOME:?}" "${BUILD_TOOLS:?}" "${ANDROID_JAR:?}"
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
bin=${tools[0]}
d=$(mktemp -d "$PWD/.cardboard.XXXXXX")
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/lib/arm64-v8a" "$d/classes"
sdk=$CARDBOARD/sdk
python3 -B - "$sdk" <<'PY'
import hashlib
from pathlib import Path
import sys

root = Path(sys.argv[1])
digest = hashlib.sha256()
for pattern in ("head_tracker.*", "include/cardboard.h", "sensors/*.cc", "sensors/*.h",
                "sensors/android/*.cc", "util/*.cc", "util/*.h"):
    for path in sorted(root.glob(pattern)):
        digest.update(str(path.relative_to(root)).encode() + b"\0")
        digest.update(hashlib.sha256(path.read_bytes()).digest())
if digest.hexdigest() != "494c2691c90bb08d5eac6c0699c4ab1288da4680f86d2c1f93e4067fcdf0f166":
    raise SystemExit("Unexpected Google Cardboard sensor SDK sources")
PY
"$bin/aarch64-linux-android34-clang++" -std=c++17 -O2 -mcpu=kryo -fvisibility=hidden \
    -fno-exceptions -fno-rtti -static-libstdc++ -shared -fPIC -I"$sdk" \
    tracker.cpp "$sdk/head_tracker.cc" "$sdk"/sensors/*.cc "$sdk"/sensors/android/*.cc "$sdk"/util/*.cc \
    -landroid -llog -Wl,--no-undefined,-s,-soname,libtracker.so -o "$d/lib/arm64-v8a/libtracker.so"
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$d/classes" Probe.java
"$JAVA_HOME/bin/java" -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 \
    --lib "$ANDROID_JAR" --output "$d" "$d"/classes/org/gorevival/xr14/cardboard/*.class
"$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o "$d/base.apk"
(cd "$d"; zip -q base.apk classes.dex lib/arm64-v8a/libtracker.so)
"$BUILD_TOOLS/zipalign" -p 4 "$d/base.apk" "$d/aligned.apk"
if [[ ! -f tracker.keystore ]]; then
    "$JAVA_HOME/bin/keytool" -genkeypair -keystore tracker.keystore -alias tracker \
        -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 3650 \
        -dname "CN=Local diagnostic"
fi
"$BUILD_TOOLS/apksigner" sign --ks tracker.keystore --ks-pass pass:android \
    --out cardboard.apk "$d/aligned.apk"
"$BUILD_TOOLS/apksigner" verify cardboard.apk
