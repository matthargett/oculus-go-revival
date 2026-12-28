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
# Chrome's style plugins and warnings-as-errors are off for the whole build: the clients'
# sources also build with the plain NDK and are not written to Chrome's rules. Neither
# setting changes the code the compiler emits.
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

# gn reads only the build files reachable from the root one, so name the clients there.
grep -q '"//prism:prism_p3"' "$dawn/BUILD.gn" || cat >>"$dawn/BUILD.gn" <<'GN'

# Added by Prism's build.sh.
group("prism_clients") {
  deps = [ "//prism:prism_p3" ]
  if (checkout_v8 && dawn_node) {
    deps += [ "//prism:prism_js" ]
  }
}
GN
# Dawn's standalone build runs Chrome's raw_ptr check on its own sources, and an official
# build empties the RAW_PTR_EXCLUSION marker those sources rely on, so the two together do
# not compile (first seen in src/dawn/common/DynamicLib.h). Chrome's official build runs
# without the check; do the same here. Diagnostics only.
python3 -B - "$dawn/src/utils/BUILD.gn" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
old = 'if (is_clang && dawn_standalone && !is_wasm) {\n    configs += [ ":raw_ptr_check" ]'
new = 'if (is_clang && dawn_standalone && !is_wasm && !is_official_build) {\n    configs += [ ":raw_ptr_check" ]'
if new not in text:
    if text.count(old) != 1:
        raise SystemExit('unexpected src/utils/BUILD.gn')
    open(path, 'w').write(text.replace(old, new))
PY
# Dawn fixes the browser's series carries (browser/pacific/dawn-fixes), so that these
# binaries run the Dawn the browser runs. PRISM_DAWN_FIXES=0 builds the bare pin.
if [[ ${PRISM_DAWN_FIXES:-1} != 0 ]]; then
  for fix in "$scene"/../../browser/pacific/dawn-fixes/*.patch; do
    if git -C "$dawn" apply --check "$fix" 2>/dev/null; then
      git -C "$dawn" apply "$fix"
    else
      git -C "$dawn" apply -R --check "$fix" || { echo "cannot apply $fix" >&2; exit 2; }
    fi
  done
fi
# PRISM_OPT=s, 2 or 3 forces one compiler optimisation level on every target and runs the
# link-time optimiser at level 2. Unset keeps Chrome's settings, which at this revision are
# -O2 for Dawn with the link-time optimiser's own passes off, and -O3 with them on for V8.
opt=${PRISM_OPT:-}
case $opt in ''|s|2|3) ;; *) echo 'PRISM_OPT is s, 2 or 3' >&2; exit 2 ;; esac
python3 -B - "$dawn/build/config/compiler/BUILD.gn" <<'PY'
import re, sys
path = sys.argv[1]
text = open(path).read()
if 'prism_opt' not in text:
    head = 'declare_args() {\n  # Added by Prism\'s build.sh. See PRISM_OPT there.\n  prism_opt = ""\n}\n\n'
    at = text.index('declare_args() {')
    text = text[:at] + head + text[at:]
    def close(name, body):
        global text
        start = text.index('config("%s") {\n' % name)
        end = text.index('\n}\n', start) + 1
        text = text[:end] + body + text[end:]
    for name in ('optimize', 'optimize_max', 'optimize_speed'):
        close(name, '  if (prism_opt != "") {\n    cflags += [ "-O" + prism_opt ]\n  }\n')
    for name in ('thinlto_optimize_default', 'thinlto_optimize_max'):
        close(name, '  if (prism_opt != "" && !is_debug && use_thin_lto && is_a_target_toolchain) {\n'
                    '    ldflags += [ "-Wl,--lto-O2" ]\n  }\n')
    open(path, 'w').write(text)
PY
build=$dawn/out/prism-$phase${opt:+-O$opt}
if [[ ${PRISM_OFFICIAL:-1} == 1 ]]; then mode='is_official_build=true'; else mode='use_thin_lto=true'; fi
loader_dir=$(dirname "$KHR_LOADER")
(
  cd "$dawn"
  gn gen "$build" --args="target_os=\"android\" target_cpu=\"arm64\" is_debug=false $mode
    is_component_build=false symbol_level=1 $pgo
    treat_warnings_as_errors=false clang_use_chrome_plugins=false ${opt:+prism_opt=\"$opt\"}
    prism_openxr_include=\"$OPENXR_INCLUDE\" prism_openxr_loader_dir=\"$loader_dir\"
    prism_app_glue=\"$ANDROID_NDK_HOME/sources/android/native_app_glue\" prism_v8_flags=\"${PRISM_V8_FLAGS:-}\""
  gn args "$build" --list --short --overrides-only >"$out/gn-args-$phase${opt:+-O$opt}.txt"
  # The upstream target first: if it fails, the checkout or the arguments are at fault,
  # not this directory's files.
  autoninja -C "$build" dawn_standalone_cts_runner
  autoninja -C "$build" prism:prism_p3 prism:prism_js
)
cp "$build/dawn_standalone_cts_runner" "$out/dawn_standalone_cts_runner-$phase${opt:+-O$opt}"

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
    apksigner sign --ks "$P3_KEYSTORE" ${P3_KEYSTORE_PASS:+--ks-pass env:P3_KEYSTORE_PASS} --out "$out/$3" aligned.apk
    apksigner verify "$out/$3"
  )
  rm -rf "$work"
  shasum -a 256 "$build/$1" "$out/$3"
}
suffix=$phase${opt:+-O$opt}${rung:+-r$rung}
package libprism_p3.so org.gorevival.prism.p3 "p3-$suffix.apk"
package libprism_js.so org.gorevival.prism.js "pjs-$suffix.apk"
