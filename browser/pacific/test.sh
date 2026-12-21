#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
cd "$(dirname "$0")"
d=$(mktemp -d);trap 'rm -rf "$d"' EXIT
javac -d "$d" Loopback.java LoopbackTest.java
java -cp "$d" org.gorevival.webprobe.LoopbackTest
node --test probe.test.cjs canvas.test.cjs packed.test.cjs
python3 -B test_stage.py
