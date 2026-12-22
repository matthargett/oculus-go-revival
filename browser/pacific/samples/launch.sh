#!/system/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Execute only in a disposable activity lab. See AUTOMATION.md.
set -eu
export PATH=/system/bin
t=/system/bin/toybox
test "$($t id -u)" = 2000
test "$($t uname -r)" = 4.4.302-pacific
test "$(getprop ro.build.version.sdk)" = 34
test "$(getprop ro.build.type)" = userdebug
test -d /data/local/tmp/apptest
test ! -e /dev/block/bootdevice
$t grep -Eq '^[^ ]+ /data tmpfs ' /proc/self/mounts
pkg=org.gorevival.websamples
browser=org.chromium.chrome
apks=/data/local/tmp/apks
file=/data/local/tmp/chrome-command-line
cd /data/local/tmp/apptest
test ! -e "$file" && test ! -L "$file" || exit 1
test ! -e return-web
test ! -e done-web
test -r "$apks/WebSamples.apk"
test -r "$apks/samples.zip"
features=OpenXR,WebXRWebGPUBinding
blink=
angle=
unsafe=
everest=false
substitute=false
for arg in "$@"; do
  case "$arg" in
    --everest) test -r "$apks/everest.mp4"; everest=true ;;
    --substitute) substitute=true ;;
    --media-binding) blink="${blink:+$blink,}WebXRMediaBinding" ;;
    --frame-rate) blink="${blink:+$blink,}WebXRFrameRate" ;;
    --angle-xr) angle=--use-cmd-decoder=passthrough ;;
    # Temporary lab diagnostic only. This also changes adapter filtering.
    --unsafe-webgpu-probe) unsafe=--enable-unsafe-webgpu ;;
    --layers) features=OpenXR,WebXRWebGPUBinding,WebXRLayers ;;
    *) echo "Unknown launch option" >&2; exit 2 ;;
  esac
done

# The Android XR binding disables ANGLE locally. Let only compatible
# processes choose Vulkan and avoid a process-wide implementation override.
if test -n "$angle"; then
  features=OpenXR,WebXRWebGPUBinding,WebXRLayers,DefaultANGLEVulkan,SkipVulkanBlocklist
fi

if test -n "$unsafe"; then
  case ",$features," in
    *,WebXRLayers,*) ;;
    *) echo "--unsafe-webgpu-probe requires --layers or --angle-xr" >&2; exit 2 ;;
  esac
  echo "WebGPU unsafe test mode. Use only offline with trusted loopback pages." >&2
fi

cmd package path "$browser"
$t timeout -s KILL 16 cmd package install -r --user 0 "$apks/WebSamples.apk"
previous=$(cmd settings get global adb_enabled)
case "$previous" in
  0|1|null) ;;
  *) echo "Unexpected guest debugging state" >&2; exit 1 ;;
esac
# Reserve a new file. Do not change any existing Chrome configuration.
set -C
: >"$file"
cleanup() {
  rc=$?
  trap - EXIT HUP INT TERM
  set +e
  $t timeout 3 cmd activity force-stop --user 0 "$browser" || rc=1
  $t timeout 3 cmd activity force-stop --user 0 "$pkg" || rc=1
  $t rm -f "$file" done-web return-web || rc=1
  exit "$rc"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
cmd activity force-stop --user 0 "$browser"
cmd activity force-stop --user 0 "$pkg"
# Do not disable ADB in this guest. It carries the root filesystem.
# The setting lives only on the tmpfs checked above, until RAM exit.
if test "$previous" != 1; then
  cmd settings put global adb_enabled 1
  test "$(cmd settings get global adb_enabled)" = 1
fi
echo "_ --disable-fre --no-first-run ${angle:+$angle }--disable-background-networking --remote-debugging-port=0 --force-webxr-runtime=openxr --enable-features=$features --enable-webgpu-developer-features ${unsafe:+$unsafe }${blink:+--enable-blink-features=$blink}" >>"$file"
$t chmod 0644 "$file"
cmd activity start --user 0 -n "$pkg/.Main" --ez everest "$everest" --ez substitute "$substitute"
# If a failed session leaves XrHostActivity in front, return to Chrome.
# Host CDP owns page selection and verifies visibility before activating.
while read -r now rest </proc/uptime; do
  if test "${now%%.*}" -ge 309 || test -e done-web; then break; fi
  if test -e return-web; then
    $t timeout 2 cmd activity start --user 0 -a android.intent.action.MAIN \
      -c android.intent.category.LAUNCHER -n "$browser/com.google.android.apps.chrome.Main" || :
    $t rm -f return-web
  fi
  $t sleep 0.21
done
$t timeout 3 dumpsys activity "$pkg/.Main" | $t grep 'XRSAMPLE ' | $t grep -v 'root:' || :
