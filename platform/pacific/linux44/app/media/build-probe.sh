#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
[ "$#" = 1 ] || { echo "usage: build-probe.sh NEW_OUTPUT_DIRECTORY" >&2; exit 2; }
mkdir "$1"
out=$(cd "$1" && pwd)
cd "$(dirname "$0")"
ff=${FFMPEG:-ffmpeg}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# 1 s of a static left/right luma step, inverted at t=0.5 s. No user media.
python3 - <<'PY' > "$work/check.yuv"
import sys
for frame in range(12):
    a,b=(40,200) if frame<6 else (200,40)
    sys.stdout.buffer.write((bytes([a])*64+bytes([b])*64)*96 + b'\x80'*6144)
PY
"$ff" -hide_banner -loglevel error -y -f rawvideo -pixel_format yuv420p -video_size 128x96 -framerate 12 -i "$work/check.yuv" \
  -f lavfi -i 'sine=frequency=1000:duration=1:sample_rate=48000' \
  -c:v libx265 -x265-params 'pools=none:frame-threads=1:bframes=0:log-level=error' -tag:v hvc1 -c:a aac -ac 2 -b:a 96k -movflags +faststart "$out/step.mp4"
"$ff" -hide_banner -loglevel error -y -i "$out/step.mp4" -vn -c:a copy "$out/tone.m4a"
"$ff" -hide_banner -loglevel error -y -i "$out/step.mp4" -an -pix_fmt yuv420p -f rawvideo "$work/result"
"$ff" -hide_banner -loglevel error -y -i "$out/tone.m4a" -vn -f s16le "$work/pcm"
python3 - "$work/result" "$work/pcm" <<'PY'
import array, math, sys
d=open(sys.argv[1],'rb').read()
assert len(d)==18432*12
for f in range(12):
 for x in [32,96]:
  assert abs(d[f*18432+x]-(40 if (x<64)==(f<6) else 200))<=5
samples=array.array('h',open(sys.argv[2],'rb').read())[::2]
if sys.byteorder != "little":
    samples.byteswap()
rms=math.sqrt(sum(x*x for x in samples)/len(samples))
hz=sum(a<=0 and b>0 for a,b in zip(samples,samples[1:]))*48000/len(samples)
assert 46000 <= len(samples) <= 52000 and 1000 < rms < 4000 and 900 < hz < 1100
print('Reference HEVC and AAC decode passed')
PY
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$work" MediaProof.java
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" --output "$work" "$work"/*.class
cp "$work/classes.dex" "$out/media-proof.dex"
cp media-run "$out/"
# Use an ordinary app process for Android's package attribution. This key
# signs a single local probe and disappears along with its build directory.
mkdir "$work/assets" "$work/app"
cp "$out/tone.m4a" "$work/assets/"
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$work/app" Player.java
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
    --output "$work/app" "$work/app"/org/gorevival/media14/*.class
aapt package -f -M AndroidManifest.xml -A "$work/assets" -0 m4a -I "$ANDROID_JAR" -F "$work/app/base.apk"
(cd "$work/app" && zip -q base.apk classes.dex)
zipalign -f 4 "$work/app/base.apk" "$work/aligned.apk"
"$JAVA_HOME/bin/keytool" -genkeypair -keystore "$work/probe.p12" -alias test -keyalg EC \
    -groupname secp256r1 -validity 3 -storepass buildonly -dname "CN=RAM lab"
apksigner sign --v4-signing-enabled false --ks "$work/probe.p12" --ks-pass pass:buildonly \
    --out "$out/player.apk" "$work/aligned.apk"
apksigner verify "$out/player.apk"
chmod 0444 "$out"/*
shasum -a 256 "$out"/*
