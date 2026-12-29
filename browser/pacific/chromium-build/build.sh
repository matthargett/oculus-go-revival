#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# Build the Pacific lab Chromium APKs on a rented Linux x86-64 machine.
#
#   bash build.sh                 run every stage in order
#   bash build.sh build collect   run only the named stages
#
# Stages: check deps fetch patch gen build collect. Extra stages: tests,
# profile, pgocheck. Each stage can be repeated. Nothing here touches a headset.
#
# Environment:
#   PACIFIC_WORK         work directory (default ./pacific-chromium)
#   PACIFIC_VARIANT      release  plain release build (default)
#                        official ThinLTO plus Chrome's stock Android profile
#                        pgo-gen  instrumented build that records profiles
#                        pgo-use  ThinLTO plus the profile from the profile stage
#                        Each variant has its own output and deliver directory.
#   PACIFIC_PGO_WEIGHTS  weights file for the profile stage (default
#                        profile-weights beside this script): which recorded
#                        profiles count, how much, and whether Chrome's stock
#                        Android profile is merged in
#   PACIFIC_TARGETS      ninja targets (default chrome_public_apk system_webview_apk)
#   PACIFIC_SKIP         optional series entries to leave out, comma-separated
#                        (adreno-clear, pgo-browser-profile, angle-multiview)
#   PACIFIC_MIN_FREE_GB  free space required before fetching (default 100)
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
WORK=${PACIFIC_WORK:-$PWD/pacific-chromium}
TARGETS=${PACIFIC_TARGETS:-chrome_public_apk system_webview_apk}
SKIP=${PACIFIC_SKIP:-}
MIN_FREE_GB=${PACIFIC_MIN_FREE_GB:-100}
VARIANT=${PACIFIC_VARIANT:-release}
case "$VARIANT" in
    release) OUT_NAME=Pacific; DELIVER_NAME=deliver ;;
    official) OUT_NAME=PacificOfficial; DELIVER_NAME=deliver-official ;;
    pgo-gen) OUT_NAME=PacificPgoGen; DELIVER_NAME=deliver-pgo-gen ;;
    pgo-use) OUT_NAME=PacificPgo; DELIVER_NAME=deliver-pgo ;;
    *) echo "unknown PACIFIC_VARIANT: $VARIANT"; exit 2 ;;
esac

mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd)
SRC=$WORK/chromium/src
OUT=$SRC/out/$OUT_NAME
PROFDATA=$WORK/profile/pacific.profdata
PROFDATA_TOOL=$SRC/third_party/llvm-build/Release+Asserts/bin/llvm-profdata
STAMP=$SRC/.git/pacific-series.json
export PATH="$WORK/depot_tools:$PATH"

pin() {
    python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["pins"][sys.argv[2]])' \
        "$HERE/series.json" "$1"
}

say() { printf '\n== %s\n' "$*"; }

stage_check() {
    say "check host"
    [ "$(uname -s)" = Linux ] && [ "$(uname -m)" = x86_64 ] ||
        { echo "Android Chromium builds need Linux x86-64"; exit 1; }
    local free cores mem
    free=$(df -BG --output=avail "$WORK" | tail -1 | tr -dc '0-9')
    cores=$(nproc)
    mem=$(awk '/MemTotal/ {printf "%d", $2/1048576}' /proc/meminfo)
    echo "free ${free} GB, ${cores} cores, ${mem} GB RAM"
    if [ ! -d "$SRC/.git" ] && [ "$free" -lt "$MIN_FREE_GB" ]; then
        echo "Need ${MIN_FREE_GB} GB free under $WORK for the checkout and one output directory."
        echo "Set PACIFIC_MIN_FREE_GB to override."
        exit 1
    fi
    [ "$mem" -ge 30 ] || echo "warning: under 32 GB RAM; linking may fail or swap"
    [ "$cores" -ge 16 ] || echo "warning: under 16 cores; expect the build to take many hours"
}

stage_deps() {
    say "install bootstrap packages"
    sudo apt-get update -qq
    sudo apt-get install -y -qq git curl python3 python3-jinja2 lsb-release file xz-utils
}

stage_fetch() {
    say "fetch depot_tools, Chromium $(pin chromium) and its Android dependencies"
    if [ -e "$STAMP" ]; then
        echo "The patch series is applied; skipping sync so it is not disturbed."
        echo "Run: python3 $HERE/apply_series.py --src $SRC --sample $WORK/webxr-samples --reset"
        return
    fi
    [ -d "$WORK/depot_tools" ] ||
        git clone -q --depth 1 https://chromium.googlesource.com/chromium/tools/depot_tools.git \
            "$WORK/depot_tools"
    mkdir -p "$SRC"
    # checkout_pgo_profiles runs the DEPS hook that downloads V8's builtin
    # profiles. checkout_clang_coverage_tools fetches the package that holds
    # llvm-profdata. Chrome's stock android-arm64 profile needs neither: it is
    # in the orderfile CIPD package that every Android sync fetches.
    cat > "$WORK/chromium/.gclient" <<'EOF'
solutions = [
  {
    "name": "src",
    "url": "https://chromium.googlesource.com/chromium/src.git",
    "managed": False,
    "custom_deps": {},
    "custom_vars": {
      "checkout_pgo_profiles": True,
      "checkout_clang_coverage_tools": True,
    },
  },
]
target_os = ["android"]
EOF
    if [ ! -d "$SRC/.git" ]; then
        git -C "$SRC" init -q
        git -C "$SRC" remote add origin https://chromium.googlesource.com/chromium/src.git
    fi
    if [ "$(git -C "$SRC" rev-parse -q --verify HEAD 2>/dev/null || true)" != "$(pin chromium)" ]; then
        git -C "$SRC" fetch -q --depth 1 origin "$(pin chromium)"
        git -C "$SRC" checkout -q FETCH_HEAD
    fi
    (cd "$WORK/chromium" && gclient sync --no-history --nohooks -D)
    [ "$(git -C "$SRC/third_party/dawn" rev-parse HEAD)" = "$(pin dawn)" ] ||
        { echo "Dawn is not at the pinned revision"; exit 1; }
    [ "$(git -C "$SRC/third_party/angle" rev-parse HEAD)" = "$(pin angle)" ] ||
        { echo "ANGLE is not at the pinned revision"; exit 1; }

    say "install Chromium's build dependencies (uses sudo)"
    sudo "$SRC/build/install-build-deps.py" --android --no-prompt --no-chromeos-fonts
    (cd "$WORK/chromium" && gclient runhooks)

    if [ ! -d "$WORK/webxr-samples/.git" ]; then
        mkdir -p "$WORK/webxr-samples"
        git -C "$WORK/webxr-samples" init -q
        git -C "$WORK/webxr-samples" remote add origin \
            https://github.com/immersive-web/webxr-samples.git
    fi
    git -C "$WORK/webxr-samples" fetch -q --depth 1 origin "$(pin sample)"
    git -C "$WORK/webxr-samples" checkout -q FETCH_HEAD
}

stage_patch() {
    say "apply the patch series"
    python3 -B "$HERE/apply_series.py" --src "$SRC" --sample "$WORK/webxr-samples" \
        --work "$WORK/series" ${SKIP:+--skip "$SKIP"}
}

llvm_profdata() { "$PROFDATA_TOOL" "$@"; }

need_profdata() {
    [ -x "$PROFDATA_TOOL" ] && return
    # Not in the default clang package. tools/pgo/generate_profile.py fetches
    # it with this same command when it is absent.
    (cd "$SRC" && python3 tools/clang/scripts/update.py --package=coverage_tools)
    [ -x "$PROFDATA_TOOL" ] || { echo "$PROFDATA_TOOL is missing" >&2; exit 1; }
}

# Print the path of Chrome's stock profile for android-arm64, found the way gn
# finds it: build/config/compiler/pgo/BUILD.gn runs this script with these
# arguments when pgo_data_path is empty. The script prints a GN string and
# fails when the file is absent. At the pin the file is
# chrome/android/orderfiles/arm64/pgo_profile.arm64.profdata.
stock_profile() {
    local quoted
    quoted=$(cd "$SRC" && python3 tools/update_pgo_profiles.py --target=android-arm64 get_profile_path) || {
        echo "Chrome's stock android-arm64 profile is missing. gclient sync fetches it with the" >&2
        echo "CIPD package named in DEPS for src/chrome/android/orderfiles/arm64: run the fetch stage." >&2
        exit 1
    }
    python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import gn_helpers
print(gn_helpers.GNValueParser(sys.argv[2]).Parse())' "$SRC/build" "$quoted"
}

# V8's builtin profiles. With chrome_pgo_phase = 2 v8/BUILD.gn hands
# tools/builtins-pgo/profiles/x64.profile to mksnapshot for arm64 and nothing
# checks that the file exists. This is the DEPS hook's own command, run from
# the directory gclient runs it in. It downloads nothing when the profiles for
# this V8 version are present, and fails when they were made for another V8
# revision than DEPS names.
v8_builtin_profiles() {
    (cd "$WORK/chromium" && python3 src/v8/tools/builtins-pgo/download_profiles.py download \
        --depot-tools src/third_party/depot_tools --check-v8-revision --quiet >&2) ||
        { echo "V8's builtin profiles are missing or do not match the V8 revision in DEPS" >&2; exit 1; }
    [ -s "$SRC/v8/tools/builtins-pgo/profiles/x64.profile" ] ||
        { echo "v8/tools/builtins-pgo/profiles/x64.profile is missing" >&2; exit 1; }
}

variant_args() {
    case "$VARIANT" in
        release) ;;
        official)
            stock_profile > /dev/null
            v8_builtin_profiles
            printf '%s\n' 'is_official_build = true' 'enable_resource_allowlist_generation = false' ;;
        pgo-gen)
            printf '%s\n' 'is_official_build = true' 'enable_resource_allowlist_generation = false' \
                'chrome_pgo_phase = 1' ;;
        pgo-use)
            [ -s "$PROFDATA" ] || { echo "Run the profile stage first: $PROFDATA is missing" >&2; exit 1; }
            v8_builtin_profiles
            printf '%s\n' 'is_official_build = true' 'enable_resource_allowlist_generation = false' \
                'chrome_pgo_phase = 2' "pgo_data_path = \"$PROFDATA\"" ;;
    esac
}

# Merge the raw profiles pulled from the headset (files or tar archives at any
# depth under $WORK/profraw) with the toolchain that built the instrumented
# APK. Which files count, and how much, is in the weights file.
stage_profile() {
    say "merge raw profiles into $PROFDATA"
    local raw=$WORK/profraw tar stock= weights=${PACIFIC_PGO_WEIGHTS:-$HERE/profile-weights}
    [ -d "$raw" ] || { echo "Copy the pulled profraw files or tars into $raw"; exit 1; }
    # A tar becomes a directory of the same name, at any depth, so a pull into
    # profraw/babylon-1 stays under that name for the weights file to match.
    find "$raw" -type f -name '*.tar' -print0 | while IFS= read -r -d '' tar; do
        mkdir -p "${tar%.tar}" && tar -xf "$tar" -C "${tar%.tar}" && rm "$tar"
    done
    need_profdata
    if awk '$1 == "@stock" && $2 > 0 { found = 1 } END { exit !found }' "$weights"; then
        stock=$(stock_profile)
    fi
    mkdir -p "$WORK/profile"
    {
        python3 -B "$HERE/merge_profiles.py" --profdata "$PROFDATA_TOOL" --raw "$raw" --out "$PROFDATA" \
            --own-out "$PROFDATA.own" --weights "$weights" ${stock:+--stock "$stock"}
        llvm_profdata show "$PROFDATA"
        echo "$(find "$raw" -name browser.profraw -size +0 | wc -l) browser.profraw files"
        # Evidence that the XR and WebGPU paths were trained, not only page load.
        python3 -B "$HERE/check_profile.py" hot --profdata "$PROFDATA_TOOL" --profile "$PROFDATA.own" || true
    } | tee "$WORK/profile/summary.txt"
    cp "$weights" "$WORK/profile/profile-weights"
    sha256sum "$PROFDATA"
}

# After a build: list what the profile holds for the XR and GPU code, and
# recompile a few of those sources with the profile warnings switched back on.
stage_pgocheck() {
    say "check that $OUT used its profile"
    local profile trained report=$WORK/pgocheck-$VARIANT.txt
    case "$VARIANT" in
        official) profile=$(stock_profile); trained=$profile ;;
        pgo-use) profile=$PROFDATA; trained=$PROFDATA.own ;;
        *) echo "pgocheck applies to the official and pgo-use variants"; exit 2 ;;
    esac
    need_profdata
    {
        python3 -B "$HERE/check_profile.py" hot --profdata "$PROFDATA_TOOL" --profile "$trained" || true
        if grep -rqs --include='*.ninja' -e '--turbo-profiling-input' "$OUT"; then
            echo "V8 builtins: mksnapshot is given a builtin profile"
        else
            echo "V8 builtins: no --turbo-profiling-input in $OUT, so builtins are built without a profile"
        fi
    } | tee "$report"
    python3 -B "$HERE/check_profile.py" used --out "$OUT" --ninja "$SRC/third_party/ninja/ninja" \
        --profile "$profile" | tee -a "$report" || {
        # The stock profile was recorded from unpatched source at another
        # commit, so stale functions are expected there and do not stop the run.
        [ "$VARIANT" = official ] || exit 1
    }
}

stage_gen() {
    say "generate $OUT"
    [ -e "$STAMP" ] || { echo "Run the patch stage first"; exit 1; }
    mkdir -p "$OUT"
    cp "$HERE/args.gn" "$OUT/args.gn"
    variant_args >> "$OUT/args.gn"
    if grep -q '"name": "angle-multiview"' "$STAMP"; then
        echo 'angle_pacific_multiview_test = true' >> "$OUT/args.gn"
    fi
    if [ "$VARIANT" = pgo-gen ] && ! grep -q '"name": "pgo-browser-profile"' "$STAMP"; then
        echo "warning: pgo-browser-profile is not applied. This build will not record the browser"
        echo "process, which runs the OpenXR device and the XR render loop."
    fi
    (cd "$SRC" && gn gen "$OUT")
    (cd "$SRC" && gn args "$OUT" --list=enable_openxr --short) | tee "$WORK/enable_openxr.txt"
    grep -q 'enable_openxr = true' "$WORK/enable_openxr.txt" ||
        { echo "This configuration would build without OpenXR"; exit 1; }
    local arg
    for arg in is_official_build chrome_pgo_phase use_thin_lto optimize_for_size chrome_orderfile_path; do
        (cd "$SRC" && gn args "$OUT" --short --list="$arg" 2>/dev/null) || echo "$arg = (not a build argument here)"
    done | tee "$WORK/optimisation-$VARIANT.txt"
    case "$VARIANT" in official) echo "stock profile = $(stock_profile)" | tee -a "$WORK/optimisation-$VARIANT.txt" ;; esac
}

run_ninja() {
    mkdir -p "$WORK/logs"
    local log
    log=$WORK/logs/build-$(date -u +%Y%m%dT%H%M%SZ).log
    echo "log: $log"
    # shellcheck disable=SC2086  # targets are a word list
    (cd "$SRC" && autoninja -C "$OUT" "$@") 2>&1 | tee "$log"
}

stage_build() {
    say "build $TARGETS"
    # shellcheck disable=SC2086
    run_ninja $TARGETS
}

stage_tests() {
    say "build the Dawn test binaries for Android"
    run_ninja dawn_unittests dawn_end2end_tests
}

stage_collect() {
    say "collect deliverables"
    local deliver=$WORK/$DELIVER_NAME apk found=0
    mkdir -p "$deliver"
    for apk in ChromePublic.apk SystemWebView.apk; do
        if [ -f "$OUT/apks/$apk" ]; then
            cp "$OUT/apks/$apk" "$deliver/"
            found=1
        fi
    done
    [ "$found" = 1 ] || { echo "No APK found under $OUT/apks"; exit 1; }
    cp "$OUT/args.gn" "$deliver/args.gn"
    cp "$STAMP" "$deliver/pacific-series.json"
    cp "$WORK/optimisation-$VARIANT.txt" "$deliver/" 2>/dev/null || true
    case "$VARIANT" in pgo-use) cp "$PROFDATA" "$WORK/profile/summary.txt" "$WORK/profile/profile-weights" "$deliver/" ;; esac
    cp "$WORK/pgocheck-$VARIANT.txt" "$deliver/" 2>/dev/null || true
    (cd "$deliver" && sha256sum -- * > SHA256SUMS && cat SHA256SUMS)
    local signer
    signer=$(find "$SRC/third_party/android_sdk/public/build-tools" -name apksigner 2>/dev/null | sort | tail -1)
    if [ -n "$signer" ]; then
        for apk in "$deliver"/*.apk; do
            echo "-- $(basename "$apk")"
            "$signer" verify --print-certs "$apk" | grep -E 'DN|SHA-256' || true
        done
    fi
    echo "Deliverables are in $deliver"
}

if [ "$#" -eq 0 ]; then
    set -- check deps fetch patch gen build collect
fi
for stage in "$@"; do
    case "$stage" in
        check|deps|fetch|patch|gen|build|tests|collect|profile|pgocheck) "stage_$stage" ;;
        *) echo "unknown stage: $stage"; exit 2 ;;
    esac
done
