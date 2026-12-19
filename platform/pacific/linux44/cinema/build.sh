#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
out=${1:-cinema.apk}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$work" Cinema.java AudioFeed.java MovieClock.java FrameReport.java DirectMovie.java
"$JAVA_HOME/bin/java" -cp "$D8_JAR" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" --output "$work" "$work"/org/gorevival/cinema14/*.class
aapt package -f -M AndroidManifest.xml -A assets -0 mp4 -I "$ANDROID_JAR" -F "$work/base.apk"
(cd "$work"; zip -q base.apk classes.dex)
zipalign -f 4 "$work/base.apk" "$work/aligned.apk"
"$JAVA_HOME/bin/keytool" -genkeypair -keystore "$work/probe.p12" -alias test -keyalg EC -groupname secp256r1 -validity 30 -storepass buildonly -dname "CN=RAM lab"
apksigner sign --v4-signing-enabled false --ks "$work/probe.p12" --ks-pass pass:buildonly --out "$out" "$work/aligned.apk"
apksigner verify "$out"
shasum -a 256 "$out"
