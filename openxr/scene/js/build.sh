#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Build Prism's two Dawn clients inside a Dawn checkout with Chrome's toolchain and flags.
# No device commands. Needs a Linux host with depot_tools, node and python3 on PATH.
#
#   bash build.sh DAWN OUT plain                  ThinLTO, no profile
#   bash build.sh DAWN OUT instrument             writes profile counters on the headset
#   bash build.sh DAWN OUT optimize PROFDATA      ThinLTO using a merged profile
#
# DAWN is a checkout made with scripts/standalone-with-v8.gclient plus target_os android, at
# the revision the browser pins. OUT is a fresh absolute directory. PRISM_RUNG selects a rung
# of the effect ladder. The environment is the one ipc/p3/build.sh documents.
#
# PRISM_OFFICIAL=0 drops is_official_build and asks for ThinLTO alone, in case Chrome's
# official-build settings want something a Dawn checkout does not have.
# The same tree also builds Dawn's own dawn_standalone_cts_runner, copied to OUT. It shares
# every Dawn and V8 object with the clients, so a profile from it is valid for them.
set -euo pipefail
umask 077
pin=08ce7086e35ffafb3058289d36752e6a2882fb54
if [[ $# -lt 3 || $1 != /* || $2 != /* ]]; then sed -n 3,18p "$0" >&2; exit 2; fi
dawn=$1 out=$2 phase=$3 profdata=${4:-}
here=$(cd "$(dirname "$0")" && pwd)
scene=$(cd "$here/.." && pwd)
: "${ANDROID_NDK_HOME:?NDK, for native_app_glue}" "${ANDROID_JAR:?API 34 android.jar}" "${BUILD_TOOLS:?SDK build-tools}"
: "${JAVA_HOME:?JDK}" "${OPENXR_INCLUDE:?OpenXR include directory}" "${KHR_LOADER:?arm64 libopenxr_loader.so}"
: "${P3_KEYSTORE:?local test signing keystore}"
[[ $(git -C "$dawn" rev-parse HEAD) == "$pin" || -n ${PRISM_DAWN_ANY:-} ]] ||
  { echo "Dawn checkout is not at $pin; set PRISM_DAWN_ANY=1 to build it anyway" >&2; exit 2; }
case $phase in
  plain) pgo='chrome_pgo_phase=0' ;;
  instrument) pgo='chrome_pgo_phase=1 prism_profile=true' ;;
  optimize)
    [[ -s $profdata && $profdata == /* ]] || { echo 'optimize needs an absolute PROFDATA file' >&2; exit 2; }
    pgo="chrome_pgo_phase=2 pgo_data_path=\"$profdata\"" ;;
  *) echo "unknown phase $phase" >&2; exit 2 ;;
esac
rung=${PRISM_RUNG:-}
mkdir -p "$out"

# Stage the verified P3 sources, then add the V8 host and the script for this rung.
stage=$dawn/prism
rm -rf "$stage"
mkdir -p "$stage/js"
P3_STAGE=$stage bash "$scene/ipc/p3/build.sh" "$out" --source-only
cp "$here"/{BUILD.gn,procs.cc} "$stage/"
cp "$here"/{host.cc,profile.h} "$stage/js/"
cp "$here/profile.h" "$stage/dawn-vk/"
python3 -B - "$stage/dawn-vk/renderer.cpp" <<'PY'
import sys
path = sys.argv[1]
text = old = open(path).read()
for a, b in (('#include "vk-bridge.h"\n', '#include "vk-bridge.h"\n#include "profile.h"\n'),
             ('    ++frames;\n#ifdef PRISM_DAWN_VERIFY', '    ++frames;\n    profile::tick(frames);\n#ifdef PRISM_DAWN_VERIFY'),
             ('void shutdown(){\n', 'void shutdown(){\n    profile::write();\n')):
    if text.count(a) != 1:
        raise SystemExit('unexpected P3 renderer at ' + repr(a))
    text = text.replace(a, b)
open(path, 'w').write(text)
PY
{
  printf 'constexpr const char prismScript[]=R"prismjs('
  node "$here/bundle.mjs" "${PRISM_INNER:-768}" ${rung:+"$rung"}
  printf ')prismjs";\n'
} >"$stage/js/bundle.h"
if grep -q ')prismjs"' <(node "$here/bundle.mjs" "${PRISM_INNER:-768}" ${rung:+"$rung"}); then exit 3; fi

build=$dawn/out/prism-$phase
if [[ ${PRISM_OFFICIAL:-1} == 1 ]]; then mode='is_official_build=true'; else mode='use_thin_lto=true'; fi
loader_dir=$(dirname "$KHR_LOADER")
(
  cd "$dawn"
  gn gen "$build" --args="target_os=\"android\" target_cpu=\"arm64\" is_debug=false $mode
    is_component_build=false symbol_level=1 $pgo
    prism_openxr_include=\"$OPENXR_INCLUDE\" prism_openxr_loader_dir=\"$loader_dir\"
    prism_app_glue=\"$ANDROID_NDK_HOME/sources/android/native_app_glue\" prism_v8_flags=\"${PRISM_V8_FLAGS:-}\""
  gn args "$build" --list --short --overrides-only >"$out/gn-args-$phase.txt"
  # The upstream target first: if it fails, the checkout or the arguments are at fault,
  # not this directory's files.
  autoninja -C "$build" dawn_standalone_cts_runner
  autoninja -C "$build" prism:prism_p3 prism:prism_js
)
cp "$build/dawn_standalone_cts_runner" "$out/dawn_standalone_cts_runner-$phase"

export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
package() {  # library, package name, APK name
  local work
  work=$(mktemp -d "$out/apk.XXXXXXXX")
  mkdir -p "$work/lib/arm64-v8a" "$work/assets/licenses"
  cp "$build/$1" "$work/lib/arm64-v8a/libprism.so"
  cp "$KHR_LOADER" "$work/lib/arm64-v8a/libopenxr_loader.so"
  cp "$dawn/LICENSE" "$work/assets/licenses/dawn-license.txt"
  [[ $1 != libprism_js.so ]] || cp "$dawn/third_party/v8/src/LICENSE" "$work/assets/licenses/v8-license.txt"
  sed -e "s/package=\"org.gorevival.prism.p3\"/package=\"$2\"/" "$stage/clients/AndroidManifest.xml" >"$work/AndroidManifest.xml"
  grep -q "package=\"$2\"" "$work/AndroidManifest.xml"
  (
    cd "$work"
    aapt2 link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o base.apk
    zip -q base.apk lib/arm64-v8a/*.so assets/licenses/*
    zipalign -f -p 4 base.apk aligned.apk
    apksigner sign --ks "$P3_KEYSTORE" --out "$out/$3" aligned.apk
    apksigner verify "$out/$3"
  )
  rm -rf "$work"
  shasum -a 256 "$build/$1" "$out/$3"
}
suffix=$phase${rung:+-r$rung}
package libprism_p3.so org.gorevival.prism.p3 "p3-$suffix.apk"
package libprism_js.so org.gorevival.prism.js "pjs-$suffix.apk"
