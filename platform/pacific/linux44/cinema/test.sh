#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$JAVA_HOME/bin/javac" --release 8 -d "$work" MovieClock.java TestMovieClock.java FrameReport.java TestFrameReport.java
"$JAVA_HOME/bin/java" -cp "$work" org.gorevival.cinema14.TestMovieClock
"$JAVA_HOME/bin/java" -cp "$work" org.gorevival.cinema14.TestFrameReport
python3 -B verify.py
apksigner verify cinema.apk
zipalign -c 4 cinema.apk
unzip -p cinema.apk assets/cinema.mp4 > "$work/clip"
cmp "$work/clip" assets/cinema.mp4
aapt dump permissions cinema.apk > "$work/permissions"
! grep -q uses-permission "$work/permissions" || exit 1
aapt dump badging cinema.apk | grep -q "targetSdkVersion:'34'"
aapt dump badging cinema.apk | grep -q "launchable-activity: name='org.gorevival.cinema14.Cinema'"
echo "PASS verified APK, target SDK, permission list and movie payload"
