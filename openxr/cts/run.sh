#!/bin/bash
# Run one API 25 OpenXR CTS subset. Install the appropriate test APK first.
set -euo pipefail
cd "$(dirname "$0")"
plugin=${1:-OpenGLES}
group=${2:-group.txt}
case $plugin in
    OpenGLES|Vulkan2|Vulkan) ;;
    *) echo "usage: $0 OpenGLES|Vulkan2|Vulkan [group.txt]" >&2; exit 2 ;;
esac
pkg=org.khronos.openxr.cts
timeout=${TIMEOUT:-90}
[[ $timeout =~ ^[0-9]+$ ]] || exit 2
tag=$plugin-$$-$RANDOM
remote=/sdcard/Android/data/$pkg/files/$tag.xml
mkdir -p build
args=$(python3 report.py --args --group "$group")
adb shell "am force-stop $pkg; am start -W -n $pkg/android.app.NativeActivity --esa args '$args' -e graphicsPlugin $plugin -e xmlFilename $tag.xml"
# The test activity exits its own process after completing the report.
for ((i=0; i<timeout; ++i)); do
    sleep 1
    if adb shell "test -s $remote && ! pidof $pkg >/dev/null"; then break; fi
done
if ! adb pull "$remote" "build/$tag.xml"; then
    echo "Missing XML. Check the activity, broker selection and OpenXR_Conformance log." >&2
    exit 2
fi
echo "Saved build/$tag.xml"
status=0
python3 report.py "build/$tag.xml" --plugin "$plugin" --group "$group" || status=$?
if [[ $status == 0 || $status == 1 ]]; then adb shell "rm $remote"; fi
exit "$status"
