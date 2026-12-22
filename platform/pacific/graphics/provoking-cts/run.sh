#!/system/bin/sh
# Temporary Pacific guest only.
set -eu
export PATH=/system/bin
t=/system/bin/toybox
test "$($t id -u)" = 2000
test "$($t uname -r)" = 4.4.302-pacific
test "$(getprop ro.build.version.sdk)" = 34
test -d /data/local/tmp/apptest
test ! -e /dev/block/bootdevice
$t timeout -s KILL 25 cmd package install -r --user 0 --abi arm64-v8a /data/local/tmp/apks/deqp14.apk
pkg=org.gorevival.deqp14
report=$($t mktemp /data/local/tmp/deqp.XXXXXX)
trap '$t rm "$report"' EXIT
$t chmod 0622 "$report"
opts="deqp --deqp-case=dEQP-VK.rasterization.provoking_vertex.* --deqp-log-filename=$report --deqp-shadercache=disable --deqp-log-images=disable"
$t timeout -s KILL 12 cmd activity start -W --user 0 -n "$pkg/android.app.NativeActivity" --es cmdLine "$opts" || :
for n in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    $t sleep 1
    if [ "$($t grep -c '^#endTestCaseResult' "$report" || :)" = 63 ]; then break; fi
done
cmd activity force-stop --user 0 "$pkg" || :
$t chmod 0600 "$report"
echo BEGIN_QPA
$t cat "$report"
echo END_QPA
