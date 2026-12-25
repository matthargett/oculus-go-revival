#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# Build the Pacific lab Chromium APKs on a rented Linux x86-64 machine.
#
#   bash build.sh                 run every stage in order
#   bash build.sh build collect   run only the named stages
#
# Stages: check deps fetch patch gen build collect. Extra stages: tests,
# profile. Each stage can be repeated. Nothing here touches a headset.
#
# Environment:
#   PACIFIC_WORK         work directory (default ./pacific-chromium)
#   PACIFIC_VARIANT      release  plain release build (default)
#                        official ThinLTO plus Chrome's stock Android profile
#                        pgo-gen  instrumented build that records profiles
#                        pgo-use  ThinLTO plus the profile from the profile stage
#                        Each variant has its own output and deliver directory.
#   PACIFIC_PGO_STOCK    1 (default) = the profile stage merges Chrome's stock
#                        Android profile, trained on Chromium's own benchmarks,
#                        with the headset profile at equal total weight.
#                        0 = headset profile only.
#   PACIFIC_PGO_OWN_WEIGHT  override the computed weight of the headset profile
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

llvm_profdata() { "$SRC/third_party/llvm-build/Release+Asserts/bin/llvm-profdata" "$@"; }

stock_profile() {
    # Chrome's own Android arm64 profile, from the public bucket DEPS names.
    (cd "$SRC" && python3 tools/update_pgo_profiles.py --target=android-arm64 update \
        --gs-url-base=chromium-optimization-profiles/pgo_profiles >&2)
    local name
    name=$(cat "$SRC/chrome/build/android-arm64.pgo.txt")
    [ -s "$SRC/chrome/build/pgo_profiles/$name" ] || { echo "stock profile $name is missing" >&2; exit 1; }
    echo "$SRC/chrome/build/pgo_profiles/$name"
}

profile_total() { llvm_profdata show --detailed-summary "$1" | awk '/^Total count:/ { print $3 }'; }

variant_args() {
    case "$VARIANT" in
        release) ;;
        official)
            stock_profile > /dev/null
            printf '%s\n' 'is_official_build = true' 'enable_resource_allowlist_generation = false' ;;
        pgo-gen)
            printf '%s\n' 'is_official_build = true' 'enable_resource_allowlist_generation = false' \
                'chrome_pgo_phase = 1' ;;
        pgo-use)
            [ -s "$PROFDATA" ] || { echo "Run the profile stage first: $PROFDATA is missing" >&2; exit 1; }
            printf '%s\n' 'is_official_build = true' 'enable_resource_allowlist_generation = false' \
                'chrome_pgo_phase = 2' "pgo_data_path = \"$PROFDATA\"" ;;
    esac
}

# Merge the raw profiles pulled from the headset (files or tar archives under
# $WORK/profraw) with the toolchain that built the instrumented APK.
stage_profile() {
    say "merge raw profiles into $PROFDATA"
    local raw=$WORK/profraw tar
    [ -d "$raw" ] || { echo "Copy the pulled profraw files or tars into $raw"; exit 1; }
    for tar in "$raw"/*.tar; do
        [ -e "$tar" ] || continue
        mkdir -p "${tar%.tar}" && tar -xf "$tar" -C "${tar%.tar}" && rm "$tar"
    done
    mapfile -t files < <(find "$raw" -name '*.profraw' -size +0 | sort)
    [ "${#files[@]}" -gt 0 ] || { echo "No .profraw files under $raw"; exit 1; }
    echo "${#files[@]} raw profiles"
    mkdir -p "$(dirname "$PROFDATA")"
    llvm_profdata merge -o "$PROFDATA.own" "${files[@]}"
    if [ "${PACIFIC_PGO_STOCK:-1}" = 1 ]; then
        # Chrome's profile comes from much longer runs. Scale ours so that both
        # carry about the same total weight, or the headset runs are drowned out.
        local stock own_total stock_total weight
        stock=$(stock_profile)
        own_total=$(profile_total "$PROFDATA.own")
        stock_total=$(profile_total "$stock")
        weight=${PACIFIC_PGO_OWN_WEIGHT:-$(awk -v a="$own_total" -v b="$stock_total" \
            'BEGIN { w = (a > 0) ? int(b / a + 0.5) : 1; if (w < 1) w = 1; if (w > 100000) w = 100000; print w }')}
        echo "own total $own_total, stock total $stock_total, own weight $weight"
        llvm_profdata merge -o "$PROFDATA" --weighted-input="$weight,$PROFDATA.own" "$stock"
    else
        cp "$PROFDATA.own" "$PROFDATA"
    fi
    llvm_profdata show "$PROFDATA" | tee "$WORK/profile/summary.txt"
    # Evidence that the XR and WebGPU paths were trained, not only page load.
    llvm_profdata show --all-functions --counts "$PROFDATA.own" |
        awk '/^  [^ ].*:$/ { name = $1; seen = 0 }
             /Function count:|Block counts:/ {
                 gsub(/[^0-9 ]/, " ")
                 for (i = 1; i <= NF && !seen; i++) if ($i + 0 > 0) { print name; seen = 1 }
             }' > "$WORK/profile/hot-functions.txt"
    # Substrings of mangled names.
    for probe in dawn openxr xrframe xrsession webgpu wasm; do
        printf '%-14s %s executed functions\n' "$probe" "$(grep -c -i -- "$probe" "$WORK/profile/hot-functions.txt" || true)"
    done | tee -a "$WORK/profile/summary.txt"
    sha256sum "$PROFDATA"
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
    (cd "$SRC" && gn gen "$OUT")
    (cd "$SRC" && gn args "$OUT" --list=enable_openxr --short) | tee "$WORK/enable_openxr.txt"
    grep -q 'enable_openxr = true' "$WORK/enable_openxr.txt" ||
        { echo "This configuration would build without OpenXR"; exit 1; }
    local arg
    for arg in is_official_build chrome_pgo_phase use_thin_lto optimize_for_size chrome_orderfile_path; do
        (cd "$SRC" && gn args "$OUT" --short --list="$arg" 2>/dev/null) || echo "$arg = (not a build argument here)"
    done | tee "$WORK/optimisation-$VARIANT.txt"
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
    case "$VARIANT" in pgo-use) cp "$PROFDATA" "$WORK/profile/summary.txt" "$deliver/" ;; esac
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
        check|deps|fetch|patch|gen|build|tests|collect|profile) "stage_$stage" ;;
        *) echo "unknown stage: $stage"; exit 2 ;;
    esac
done
