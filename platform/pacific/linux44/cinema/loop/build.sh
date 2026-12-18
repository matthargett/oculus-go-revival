#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
umask 077
if [ "$#" -ne 2 ]; then
    echo 'usage: build.sh CINEMA_MP4 NEW_PRIVATE_OUTPUT_DIRECTORY' >&2
    exit 2
fi
movie=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
test -f "$movie"
mkdir -m 700 "$2"
out=$(cd "$2" && pwd)
cd "$(dirname "$0")"
work=$(mktemp -d "$out/work.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
python3 -B reference.py "$movie" "$work"
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$work" \
    "$work/Reference.java" CinemaLoop.java Match.java Host.java
"${FFMPEG:-ffmpeg}" -v error -i "$movie" -vn -ar 48000 -ac 2 -f s16le - |
    "$JAVA_HOME/bin/java" -cp "$work" Host
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 \
    --min-api 34 --lib "$ANDROID_JAR" --output "$work" \
    "$work/Reference.class" "$work/CinemaLoop.class" "$work/Match.class"
sh -n run
python3 -B test_run.py
python3 -B test_verify.py
cp "$work/classes.dex" "$out/loop.dex"
cp run "$out/run"
chmod 0444 "$out/loop.dex" "$out/run"
