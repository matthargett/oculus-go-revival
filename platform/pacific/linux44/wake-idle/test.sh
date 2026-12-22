#!/bin/bash
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Werror -Wall -Wextra -O2 test.c -o "$tmp/test"
(cd "$tmp" && ./test)
WAKE_IDLE_FIXTURE="$tmp/test.log" python3 -B test_readback.py
bash test-marker.sh
