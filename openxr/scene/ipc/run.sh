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
pkg=org.gorevival.prism.ipc
apk=/data/local/tmp/apks/native.apk
test -s "$apk"
inner=1280
center=10
check=0
linear=0
case "$check" in
    1) budget=11 ;;
    0) budget=25 ;;
    *) exit 2 ;;
esac
cd /data/local/tmp/apptest
if ! cmd package path "$pkg" | toybox grep -q '^package:'; then
    toybox timeout -s KILL 20 cmd package install -r --user 0 --abi arm64-v8a "$apk"
fi
cmd package path "$pkg"
cmd activity force-stop --user 0 "$pkg"
trap 'cmd activity force-stop --user 0 "$pkg" || :' EXIT
echo "Prism inner=$inner center=$center linear=$linear check=$check"
read now rest </proc/uptime
end=$((${now%%.*}+budget))
test "$end" -lt 305
toybox timeout -s KILL 15 cmd activity start -W --user 0 -n "$pkg/android.app.NativeActivity" \
    --ei inner "$inner" --ei center "$center" --ei check "$check" --ei linear "$linear"
while read now rest </proc/uptime; do
    if [ "${now%%.*}" -ge "$end" ]; then break; fi
    layer=$(toybox timeout 2 dumpsys SurfaceFlinger --list |toybox grep -F 'SurfaceView[Monado](BLAST)' |toybox head -1 || :)
    if [ -n "$layer" ]; then
        echo "SURFACE $now $layer"
        toybox timeout 2 dumpsys SurfaceFlinger --latency "$layer" || :
    fi
    toybox sleep 1
done
