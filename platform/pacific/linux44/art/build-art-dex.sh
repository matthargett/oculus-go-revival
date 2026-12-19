#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${JAVA_HOME:?JDK 17}" "${D8_JAR:?Android build tools lib/d8.jar}" "${ANDROID_JAR:?Android API jar}"
dst=$1
cinema=$2
here=$(dirname "$0")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$work" "$here/PacificArt.java" "$here/PacificPayload.java"
for src in PacificArt PacificPayload; do
    case "$src" in PacificArt) name=check ;; *) name=probe ;; esac
    "$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" --output "$work" "$work/$src.class"
    mv "$work/classes.dex" "$dst/$name.dex"
    chmod 0444 "$dst/$name.dex"
done
"$JAVA_HOME/bin/javac" --release 8 -d "$work" "$cinema/StereoLayout.java" "$cinema/StereoLayoutTest.java"
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
    --output "$work" "$work"/org/gorevival/cinema/*.class
mv "$work/classes.dex" "$dst/cinema.dex"
chmod 0444 "$dst/cinema.dex"
