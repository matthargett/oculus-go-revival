#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# One build job of .github/workflows/prism-build.yml; also runs by hand.
#   bash ci-build.sh WORK OUT VARIANT [PROFDATA]
# WORK is the directory host-setup.sh filled. OUT receives the files to publish.
# VARIANT: plain | instrument | optimize | optimize-Os | optimize-O2 | optimize-O3
set -euo pipefail
[[ $# -ge 3 && $1 == /* && $2 == /* ]] || { sed -n 3,7p "$0" >&2; exit 2; }
work=$1 out=$2 variant=$3 prof=${4:-}
js=$(cd "$(dirname "$0")/.." && pwd)
. "$work/env.sh"
dawn=$work/dawn
mkdir -p "$out"
build() { local dir=$1; shift; rm -rf "$dir"; bash "$js/build.sh" "$dawn" "$dir" "$@"; }
args() { sed -e "s|$work|WORK|g" "$1" >"$2"; }   # build settings without this machine's paths
case $variant in
  plain)
    build "$work/o" plain
    cp "$work/o"/{p3-plain.apk,pjs-plain.apk,dawn_standalone_cts_runner-plain} "$out/"
    args "$work/o/gn-args-plain.txt" "$out/gn-args-plain.txt"
    PRISM_V8_FLAGS=--jitless build "$work/oj" plain
    cp "$work/oj/pjs-plain.apk" "$out/pjs-plain-jitless.apk"
    args "$work/oj/gn-args-plain.txt" "$out/gn-args-plain-jitless.txt"
    # The conformance tests and Dawn's run-cts for the machine the headset is plugged into.
    (cd "$dawn/third_party/webgpu-cts" && npm ci --no-audit --no-fund >/dev/null)
    (cd "$dawn" && ./tools/run run-cts zip-cts -o "$out/cts.zip")
    go=$dawn/tools/golang/linux-amd64/bin/go
    for t in linux-amd64 darwin-arm64 darwin-amd64 windows-amd64; do
      (cd "$dawn" && CGO_ENABLED=0 GOOS=${t%-*} GOARCH=${t#*-} "$go" build -trimpath \
        -o "$out/run-cts-$t" ./tools/src/cmd/run-cts)
    done
    mv "$out/run-cts-windows-amd64" "$out/run-cts-windows-amd64.exe"
    cp "$js/tools/profile-cts.sh" "$js/tools/profile-queries.txt" "$out/"
    bash "$js/tools/licenses.sh" "$dawn" "$work/oxr/dl/loader.aar" "$out/THIRD_PARTY_LICENSES.txt" ;;
  instrument)
    build "$work/o" instrument
    cp "$work/o"/{p3-instrument.apk,pjs-instrument.apk,dawn_standalone_cts_runner-instrument} "$out/"
    args "$work/o/gn-args-instrument.txt" "$out/gn-args-instrument.txt" ;;
  optimize)
    [[ -s $prof ]] || { echo 'optimize needs PROFDATA' >&2; exit 2; }
    build "$work/o" optimize "$prof"
    cp "$work/o"/{p3-optimize.apk,pjs-optimize.apk,dawn_standalone_cts_runner-optimize} "$out/"
    args "$work/o/gn-args-optimize.txt" "$out/gn-args-optimize.txt"
    PRISM_RUNG=0 build "$work/o0" optimize "$prof"
    cp "$work/o0"/{p3-optimize-r0.apk,pjs-optimize-r0.apk} "$out/" ;;
  optimize-O[s23])
    [[ -s $prof ]] || { echo 'optimize needs PROFDATA' >&2; exit 2; }
    o=${variant#optimize-O}
    PRISM_OPT=$o build "$work/o" optimize "$prof"
    cp "$work/o"/{p3-optimize-O$o.apk,pjs-optimize-O$o.apk} "$out/"
    args "$work/o/gn-args-optimize-O$o.txt" "$out/gn-args-optimize-O$o.txt" ;;
  *) echo "unknown variant $variant" >&2; exit 2 ;;
esac
ls -l "$out"
