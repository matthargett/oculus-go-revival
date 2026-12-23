#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# Build the Pacific lab Chromium APKs on a rented Linux x86-64 machine.
#
#   bash build.sh                 run every stage in order
#   bash build.sh build collect   run only the named stages
#
# Stages: check deps fetch patch gen build collect. Extra stage: tests.
# Each stage can be repeated. Nothing here touches a headset.
#
# Environment:
#   PACIFIC_WORK         work directory (default ./pacific-chromium)
#   PACIFIC_TARGETS      ninja targets (default chrome_public_apk system_webview_apk)
#   PACIFIC_SKIP         optional series entries to leave out, comma-separated
#                        (adreno-clear, angle-multiview)
#   PACIFIC_MIN_FREE_GB  free space required before fetching (default 100)
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
WORK=${PACIFIC_WORK:-$PWD/pacific-chromium}
TARGETS=${PACIFIC_TARGETS:-chrome_public_apk system_webview_apk}
SKIP=${PACIFIC_SKIP:-}
MIN_FREE_GB=${PACIFIC_MIN_FREE_GB:-100}

mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd)
SRC=$WORK/chromium/src
OUT=$SRC/out/Pacific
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
    cat > "$WORK/chromium/.gclient" <<'EOF'
solutions = [
  {
    "name": "src",
    "url": "https://chromium.googlesource.com/chromium/src.git",
    "managed": False,
    "custom_deps": {},
    "custom_vars": {},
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

stage_gen() {
    say "generate $OUT"
    [ -e "$STAMP" ] || { echo "Run the patch stage first"; exit 1; }
    mkdir -p "$OUT"
    cp "$HERE/args.gn" "$OUT/args.gn"
    if grep -q '"name": "angle-multiview"' "$STAMP"; then
        echo 'angle_pacific_multiview_test = true' >> "$OUT/args.gn"
    fi
    (cd "$SRC" && gn gen "$OUT")
    (cd "$SRC" && gn args "$OUT" --list=enable_openxr --short) | tee "$WORK/enable_openxr.txt"
    grep -q 'enable_openxr = true' "$WORK/enable_openxr.txt" ||
        { echo "This configuration would build without OpenXR"; exit 1; }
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
    local deliver=$WORK/deliver apk found=0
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
        check|deps|fetch|patch|gen|build|tests|collect) "stage_$stage" ;;
        *) echo "unknown stage: $stage"; exit 2 ;;
    esac
done
