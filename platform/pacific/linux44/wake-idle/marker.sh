#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Arm the optional worker only on a verified temporary Pacific guest.
set -eu
case ${1:-} in
    on) action=on ;;
    control) action=control ;;
    off) action=off ;;
    show) action=show ;;
    *) echo "Use on, control, off or show" >&2; exit 2 ;;
esac
test "$(adb -s PACIFICRAM shell uname -r | tr -d '\r')" = 4.4.302-pacific
IFS= read -r -d '' remote <<'SH' || :
set -eu
test "$(id -u)" = 2000
cd /data/local/tmp/apptest
case "$1" in
  on|control)
    test ! -e wake-idle
    test ! -e wake-idle-observe
    set -C
    umask 077
    if test "$1" = on; then : >wake-idle; else : >wake-idle-observe; fi
    sleep .4
    ;;
  off)
    rm -f wake-idle wake-idle-observe
    sleep .5
    ;;
esac
grep '^wake-idle ' /data/pacific-pulse || :
SH
adb -s PACIFICRAM shell "set -- $action
$remote"
