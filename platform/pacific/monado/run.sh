#!/system/bin/sh
# SPDX-License-Identifier: Apache-2.0
set -eu
export PATH=/system/bin
test "$(toybox id -u)" = 2000
test "$(toybox uname -r)" = 4.4.302-pacific
test "$(getprop ro.build.version.sdk)" = 34
test -d /data/local/tmp/apptest
test ! -e /dev/block/bootdevice
case "$#,${1:-}" in
    0,) apk=monado.apk ;;
    1,profile) apk=profile.apk ;;
    *) exit 2 ;;
esac
pkg=org.gorevival.xr14.monado
toybox timeout -s KILL 20 cmd package install -r --user 0 --abi arm64-v8a "/data/local/tmp/apks/$apk"
cmd activity force-stop --user 0 "$pkg"
toybox timeout -s KILL 15 cmd activity start -W --user 0 -n "$pkg/.Probe"
toybox sleep 4
cmd activity force-stop --user 0 "$pkg"
