#!/system/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# One-shot test in the temporary Pacific Android 14 activity guest only.
set -eu
export PATH=/system/bin
test "$(toybox id -u)" = 2000
test "$(toybox uname -r)" = 4.4.302-pacific
test "$(getprop ro.build.version.sdk)" = 34
test -d /data/local/tmp/apptest
test ! -e /dev/block/bootdevice
pkg=org.gorevival.direct
apk=/data/local/tmp/apks/direct.apk
test -s "$apk"
check=1
vk=0
case "$check" in
    1) budget=14 ;;
    0) budget=19 ;;
    *) exit 2 ;;
esac
cd /data/local/tmp/apptest
echo 43 >ipc-mode;toybox chmod 644 ipc-mode
if ! cmd package path "$pkg" | toybox grep -q '^package:'; then
    toybox timeout -s KILL 20 cmd package install -r --user 0 --abi arm64-v8a "$apk"
fi
cmd package path "$pkg"
cmd activity force-stop --user 0 "$pkg"
trap 'cmd activity force-stop --user 0 "$pkg" || :' EXIT
read now rest </proc/uptime
end=$((${now%%.*}+budget))
test "$end" -lt 305
toybox timeout -s KILL 15 cmd activity start -W --user 0 -n "$pkg/android.app.NativeActivity" \
    --ei check "$check" --ei vk "$vk"
while read now rest </proc/uptime; do
    if [ "${now%%.*}" -ge "$end" ]; then break; fi
    layer=$(toybox timeout 2 dumpsys SurfaceFlinger --list |toybox grep -F 'SurfaceView[Monado](BLAST)' |toybox head -1 || :)
    if [ -n "$layer" ]; then
        echo "SURFACE $now $layer"
        captures=$((${captures:-0}+1))
        if test "$check" = 1 && test "$captures" = 4; then
            toybox timeout 3 screencap /data/local/tmp/direct.raw || :
        fi
        toybox timeout 2 dumpsys SurfaceFlinger --latency "$layer" || :
    fi
    toybox sleep 1
done
