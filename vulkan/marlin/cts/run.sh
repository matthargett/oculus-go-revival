#!/bin/bash
# Usage: ./run.sh info|smoke|multiview|features|focus [output.qpa]
set -euo pipefail
cd "$(dirname "$0")"
pkg=org.gorevival.deqp
group=${1:-info}
case "$group" in
    info) cases='dEQP-VK.info.*' ;;
    smoke) cases='dEQP-VK.api.smoke.*' ;;
    multiview) cases='dEQP-VK.multiview.*' ;;
    features) cases='dEQP-VK.draw.shader_draw_parameters.*,dEQP-VK.spirv_assembly.instruction.compute.variable_pointers.compute.*' ;;
    focus) cases=$(paste -sd, focus.txt) ;;
    *) echo 'Expected info, smoke, multiview, features or focus.' >&2; exit 2 ;;
esac
[[ $cases =~ ^[a-zA-Z0-9_.*,-]+$ ]] || { echo "Invalid case list" >&2; exit 2; }
[[ ${TIMEOUT:-90} =~ ^[0-9]+$ ]] || { echo "Expected TIMEOUT in seconds" >&2; exit 2; }
mkdir -p build
out=${2:-build/$group.qpa}
name=$group-$$-$RANDOM.qpa
log=/data/data/$pkg/files/$name
opts="deqp --deqp-case=$cases --deqp-log-filename=$log --deqp-shadercache=disable --deqp-log-images=disable"
adb shell "am force-stop $pkg; am start -W -n $pkg/android.app.NativeActivity --es cmdLine '$opts'"
if [[ $(adb shell id -u | tr -d '\r') == 0 ]]; then
    reader=
    file=$log
else
    reader="run-as $pkg"
    file=files/$name
fi
for ((i=0; i<${TIMEOUT:-90}; ++i)); do
    sleep 1
    if adb shell "$reader grep -q '^#endTestsCasesTime' $file" 2>/dev/null; then break; fi
    adb shell "pidof $pkg" >/dev/null || break
done
adb exec-out "$reader cat $file" > "$out"
if ! grep -q '^#endTestsCasesTime' "$out"; then
    echo "Incomplete dEQP result in $out" >&2
    exit 1
fi
adb shell "$reader rm $file"
grep -E '^(#beginTestCaseResult|#endTestsCasesTime)|<Result StatusCode=' "$out" | tail -24
