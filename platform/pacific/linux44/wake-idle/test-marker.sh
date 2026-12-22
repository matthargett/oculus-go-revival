#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Test the exact one-argument transport with a fake guest, stdin closed.
set -eu
unset KERNEL GUEST_UID
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/apptest"
export PACIFIC_FAKE="$tmp"
export PATH="$tmp:$PATH"
cat >"$tmp/adb" <<'MOCK'
#!/bin/bash
set -eu
test "$1 $2 $3" = '-s PACIFICRAM shell'
shift 3
if test "$*" = 'uname -r'; then
    echo "${KERNEL:-4.4.302-pacific}"
    exit 0
fi
test "$#" = 1
cmd=${1//\/data\/local\/tmp\/apptest/$PACIFIC_FAKE\/apptest}
cmd=${cmd//\/data\/pacific-pulse/$PACIFIC_FAKE\/pulse}
test "${cmd#*cd /data/}" = "$cmd"
sh -c "$cmd"
MOCK
chmod +x "$tmp/adb"
test "$(command -v adb)" = "$tmp/adb"
cat >"$tmp/id" <<'MOCK'
#!/bin/sh
echo "${GUEST_UID:-2000}"
MOCK
chmod +x "$tmp/id"
printf 'thermal\nwake-idle arm 1 mode=1\n' >"$tmp/pulse"
exec </dev/null
if KERNEL=wrong bash marker.sh on; then exit 1; fi
if GUEST_UID=0 bash marker.sh control; then exit 1; fi
test ! -e "$tmp/apptest/wake-idle"
test ! -e "$tmp/apptest/wake-idle-observe"
test "$(bash marker.sh on)" = 'wake-idle arm 1 mode=1'
test -f "$tmp/apptest/wake-idle"
if bash marker.sh control; then exit 1; fi
bash marker.sh off >/dev/null
bash marker.sh control >/dev/null
test -f "$tmp/apptest/wake-idle-observe"
test "$(bash marker.sh off)" = 'wake-idle arm 1 mode=1'
test ! -e "$tmp/apptest/wake-idle-observe"
echo 'Wake hint host transport passed'
