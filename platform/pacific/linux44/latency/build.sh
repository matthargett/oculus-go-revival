#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
[ "$#" = 1 ] || { echo "usage: build-probe.sh NEW_OUTPUT_DIRECTORY" >&2; exit 2; }
mkdir "$1"
out=$(cd "$1" && pwd)
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$work" Markers.java TestMarkers.java Latency.java
"$JAVA_HOME/bin/java" -cp "$work" TestMarkers
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
    --output "$work" "$work/Markers.class" "$work/Latency.class"
cp "$work/classes.dex" "$out/latency.dex"
cp run "$out/run"
chmod 0444 "$out/latency.dex" "$out/run"
