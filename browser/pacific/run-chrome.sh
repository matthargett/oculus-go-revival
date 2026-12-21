#!/system/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
set -eu
export PATH=/system/bin
t=/system/bin/toybox
test "$($t id -u)" = 2000
test "$($t uname -r)" = 4.4.302-pacific
test "$(getprop ro.build.version.sdk)" = 34
test -d /data/local/tmp/apptest
test ! -e /dev/block/bootdevice
cd /data/local/tmp/apks
pkg=org.gorevival.webprobe
browser=org.chromium.chrome
cmd package path "$browser"
$t timeout -s KILL 16 cmd package install -r --user 0 "$PWD/WebProbe.apk"
cmd activity force-stop --user 0 "$browser"
# Remove this temporary userdebug command line on exit.
file=/data/local/tmp/chrome-command-line
test ! -e "$file"
test ! -L "$file"
trap '/system/bin/toybox rm -f "$file"' EXIT
case "$#,${1:-}" in
    0,) echo '_ --disable-fre --no-first-run --disable-background-networking' >"$file" ;;
    1,openxr) echo '_ --disable-fre --no-first-run --disable-background-networking --force-webxr-runtime=openxr --enable-features=OpenXR,WebXRWebGPUBinding --enable-webgpu-developer-features' >"$file" ;;
    1,binding) echo '_ --disable-fre --no-first-run --disable-background-networking --enable-features=WebXRWebGPUBinding' >"$file" ;;
    1,provider) echo '_ --disable-fre --no-first-run --disable-background-networking --force-webxr-runtime=openxr --enable-features=OpenXR,WebXRWebGPUBinding' >"$file" ;;
    *) echo 'Expected no arguments, binding, provider or openxr' >&2; exit 2 ;;
esac
$t chmod 0644 "$file"
getprop ro.build.type
cmd activity start --user 0 -n "$pkg/.Main" --es browser "$browser"
$t sleep 4
for tix in 1 2 3 4 5 6 7 8 9;do
  report=$($t timeout -s KILL 3 dumpsys activity "$pkg/.Main" | $t grep XRWEB || true)
  echo "$report" | $t grep -Eq 'XRWEB (complete|server|launch)' && break
  $t sleep 3
done
echo "$report"
$t timeout -s KILL 3 dumpsys window displays | $t grep mCurrentFocus || true
$t timeout -s KILL 4 dumpsys activity activities | $t grep -i chromium | $t head -8 || true
cmd activity force-stop --user 0 "$browser"
cmd activity force-stop --user 0 "$pkg"
echo "$report"|$t grep -q 'XRWEB complete'
