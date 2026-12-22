#!/system/bin/sh
# SPDX-License-Identifier: MIT
# Run after package scan, only in the disposable Android 14 shell.
set -eu
export PATH=/system/bin
test "$(toybox id -u)" = 2000
test "$(toybox uname -r)" = 4.4.302-pacific
test "$(getprop ro.build.version.sdk)" = 34
test -d /data/local/tmp/apptest
test ! -e /dev/block/bootdevice
pkg=org.freedesktop.monado.openxr_runtime
apk=/data/pacific-openxr/base.apk
test -s "$apk"
test -s /data/pacific-openxr/libpacificxr.so
toybox timeout -s KILL 20 cmd package install -r --user 0 --abi arm64-v8a \
    --force-queryable -S "$(toybox stat -c %s "$apk")" <"$apk"
cmd appops set --user 0 "$pkg" SYSTEM_ALERT_WINDOW allow
cmd package path "$pkg"
cmd appops get --user 0 "$pkg" SYSTEM_ALERT_WINDOW
