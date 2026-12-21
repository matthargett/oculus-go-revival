#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
cd "$(dirname "$0")"
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
javac --release 8 -d "$temp" SampleServer.java SampleServerTest.java
java -cp "$temp" org.gorevival.websamples.SampleServerTest "$@"
node --test observe.test.cjs
