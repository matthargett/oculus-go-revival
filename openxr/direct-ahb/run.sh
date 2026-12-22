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
trial=off
seconds=10
case "$trial" in
    off) ;;
    deadline-on|deadline-off) vk=1; check=0; seconds=120 ;;
    vk-check) vk=1; check=1 ;;
    vk-time|vk-repeat|vk-only) vk=1; check=0 ;;
    gl-time) vk=0; check=0 ;;
    *) exit 2 ;;
esac
case "$check" in
    1) budget=14 ;;
    0) budget=$((seconds+12)) ;;
    *) exit 2 ;;
esac
cd /data/local/tmp/apptest
echo 43 >ipc-mode;toybox chmod 644 ipc-mode
if ! cmd package path "$pkg" | toybox grep -q '^package:'; then
    toybox timeout -s KILL 20 cmd package install -r --user 0 --abi arm64-v8a "$apk"
fi
cmd package path "$pkg"
cmd activity force-stop --user 0 "$pkg"
finish() {
    if test "$trial" = vk-repeat || test "$trial" = vk-only; then
        (umask 022; set -C; echo stop >gpu315-stop) || :
    fi
    case "$trial" in
        deadline-on|deadline-off) toybox rm -f warp-deadline-enabled ;;
    esac
    cmd activity force-stop --user 0 "$pkg" || :
}
trap finish EXIT
case "$trial" in
    deadline-on|deadline-off)
        test ! -e gpu315-start && test ! -e gpu315-stop || exit 1
        test ! -e warp-deadline-enabled || exit 1
        if test "$trial" = deadline-on; then
            (umask 022; set -C; echo 1 >warp-deadline-enabled)
        fi ;;
esac
case "$trial" in
    vk-check)
        test ! -e gpu315-start && test ! -e gpu315-stop || exit 1
        (umask 022; set -C; echo start >gpu315-start)
        ;;
    vk-time|gl-time|vk-repeat)
        test -f gpu315-start && test ! -e gpu315-stop || exit 1
        ;;
esac
read now rest </proc/uptime
end=$((${now%%.*}+budget))
test "$end" -lt 305
toybox timeout -s KILL 15 cmd activity start -W --user 0 -n "$pkg/android.app.NativeActivity" \
    --ei check "$check" --ei vk "$vk" --ei seconds "$seconds"
while read now rest </proc/uptime; do
    if [ "${now%%.*}" -ge "$end" ]; then break; fi
    layer=$(toybox timeout 2 dumpsys SurfaceFlinger --list |toybox grep -F 'SurfaceView[Monado](BLAST)' |toybox head -1 || :)
    if [ -n "$layer" ]; then
        if test "$trial" = vk-only && test "${captures:-0}" = 0; then
            test ! -e gpu315-start && test ! -e gpu315-stop || exit 1
            (umask 022; set -C; echo start >gpu315-start)
            echo "TRIAL START $now"
        fi
        echo "SURFACE $now $layer"
        captures=$((${captures:-0}+1))
        if test "$check" = 1 && test "$captures" = 4; then
            toybox timeout 3 screencap /data/local/tmp/direct.raw || :
        fi
        toybox timeout 2 dumpsys SurfaceFlinger --latency "$layer" || :
    fi
    toybox sleep 1
done
