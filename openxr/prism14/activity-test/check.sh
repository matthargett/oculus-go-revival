#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Host fixtures only. Never put android.* doubles on an APK classpath.
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
javac --release 8 -d "$out" android/{util,app,os,view}/*.java ../RuntimeSurface.java Test.java
java -ea -cp "$out" Test
