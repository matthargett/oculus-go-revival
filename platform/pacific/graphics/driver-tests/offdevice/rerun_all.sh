#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Rebuild and rerun everything: Adreno 530 Vulkan driver 512.384 under qemu-aarch64 user mode with
# the fake KGSL layer, driven by the repository's bindseq test (unmodified) and by the same test
# with the same-stage cases of bindseq-samestage.patch. Results land in out/results/.
#   ./rerun_all.sh
# Needs: BLOB (the driver files, from your own headset), ANDROID_NDK_HOME, KGSL_UAPI (directory of
# the kernel header msm_kgsl.h), qemu-user, e2fsprogs, and network access for the first run.
set -euo pipefail
W="$(cd "$(dirname "$0")" && pwd)"
: "${BLOB:?directory holding the driver files copied from your own headset}"; export BLOB
command -v qemu-aarch64 >/dev/null || apt-get install -y qemu-user
command -v debugfs >/dev/null || apt-get install -y e2fsprogs
export OUT="${OUT:-$W/out}" ROOT="${ROOT:-$W/root}"
mkdir -p "$OUT"
[[ -x "$ROOT/system/bin/linker64" ]] || bash "$W/scripts/fetch_root.sh" "$OUT" "$ROOT"
bash "$W/build.sh"
R="$OUT/results"; rm -rf "$R"; mkdir -p "$R"
echo "== bionic hello"; qemu-aarch64 -L "$ROOT" "$OUT/hello" | tee "$R/hello.txt"
run() {  # run <result name> <program> [args]
    local name="$1"; shift
    QUIET=1 FAKE_KGSL_BACKTRACE=1 KLOG="$R/$name.kgsl.log" timeout 900 "$W/run.sh" "$@" 2>&1 | grep -E '^(bindseq|device|case|summary)' > "$R/$name.txt" || true
}
for t in bindseq bindseq-samestage; do
    run "$t.direct" "$t" --model
    run "$t.shim" "$t" --shim --model
    run "$t.rebind-only" "$t" --shim-rebind-only --model
done
# the 24-byte patch of reports/latent_bugs.md, on a copy of the driver, application calls unchanged
mkdir -p "$OUT/blob-lb1patch"
python3 -I "$W/scripts/apply_lb1_patch.py" "$BLOB/vulkan.msm8996.so" "$OUT/blob-lb1patch/vulkan.msm8996.so"
BLOB_OVERRIDE="$OUT/blob-lb1patch" run bindseq-samestage.direct-patched-driver bindseq-samestage --model
QUIET=1 KLOG=/dev/null timeout 300 "$W/run.sh" vkcaps > "$R/vkcaps.txt" 2>/dev/null || echo "vkcaps failed"
echo; grep -h '^device' "$R/bindseq.direct.txt"; grep -h '^extensions.count' "$R/vkcaps.txt" || true
echo; echo "== repository bindseq (14 cases)"
python3 -I "$W/scripts/table.py" direct="$R/bindseq.direct.txt" shim="$R/bindseq.shim.txt" rebind-only="$R/bindseq.rebind-only.txt" | tee "$R/table-bindseq.txt"
echo; echo "== bindseq + bindseq-samestage.patch (S cases added)"
python3 -I "$W/scripts/table.py" direct="$R/bindseq-samestage.direct.txt" shim="$R/bindseq-samestage.shim.txt" rebind-only="$R/bindseq-samestage.rebind-only.txt" \
    direct+patched-driver="$R/bindseq-samestage.direct-patched-driver.txt" | tee "$R/table-samestage.txt"
echo; echo "== faults (pc, registers, frame chain)"; grep -h SIGNAL "$R"/*.kgsl.log | sed 's/^\[kgsl [0-9]*\] //' | sort | uniq -c | tee "$R/faults.txt"
echo; echo "== KGSL ioctls issued, all runs"; cat "$R"/*.kgsl.log | grep '\] ioctl' | awk '{k=$4" "$5; c[k]++} END{for(k in c) print c[k],k}' | sort -rn | tee "$R/ioctls.txt"
