#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
src="$(cd "$(dirname "$0")" && pwd)"
mkdir "$1"
cd "$1"
mkdir obj
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d obj "$src/Pixels.java" "$src/PrismGfx.java"
"$JAVA_HOME/bin/java" -cp "${D8_JAR:-$BUILD_TOOLS/lib/d8.jar}" com.android.tools.r8.D8 \
    --min-api 34 --lib "$ANDROID_JAR" --output obj obj/Pixels.class obj/PrismGfx.class
cp obj/classes.dex check.dex
chmod 0444 check.dex
"$JAVA_HOME/bin/javac" --release 8 -cp obj -d obj "$src/TestPixels.java"
c++ -O2 -std=c++17 -Wall -Wextra -Werror "$src/verify-composer.cpp" -o verify-composer
