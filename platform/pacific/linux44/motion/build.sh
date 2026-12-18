#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
[ "$#" -eq 1 ] || exit 2
: "${JAVA_HOME:?}" "${ANDROID_JAR:?}" "${D8_JAR:?}"
here=$(dirname "$0")
mkdir "$1"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$tmp" "$here/Pixels.java" "$here/PrismMotion.java"
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
    --output "$tmp" "$tmp/Pixels.class" "$tmp/PrismMotion.class"
cp "$tmp/classes.dex" "$1/check.dex"
cp "$here/present" "$1/run"
chmod 0444 "$1/run" "$1/check.dex"
