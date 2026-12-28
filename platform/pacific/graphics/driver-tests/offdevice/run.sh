#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Run an arm64 Android program against the Adreno driver with the fake KGSL layer.
#   run.sh <program in out/> [args...]         e.g.  run.sh bindseq --only R1
# Environment: BLOB (driver directory), OUT (build output, default ./out), ROOT (Android root,
#              default ./root), BLOB_OVERRIDE (directory searched first, e.g. a patched driver copy),
#              KLOG (ioctl log file), QEMU_EXTRA (extra qemu options),
#              FAKE_KGSL_BACKTRACE=1 (log registers and the frame chain of a SIGSEGV to KLOG),
#              QUIET=1 (drop driver/property chatter), any FAKEPROP_* / FAKE_KGSL_* variable.
set -euo pipefail
W="$(cd "$(dirname "$0")" && pwd)"
BLOB="${BLOB:?directory holding the driver files copied from your own headset}"
O="${OUT:-$W/out}"; ROOT="${ROOT:-$W/root}"
KLOG="${KLOG:-$O/kgsl.log}"
prog="$1"; shift
env=(-E "LD_LIBRARY_PATH=$O/lib:${BLOB_OVERRIDE:+$BLOB_OVERRIDE:}$BLOB" -E LD_PRELOAD=libfakekgsl.so -E "FAKE_KGSL_LOG=$KLOG")
[[ "${QUIET:-0}" == 1 ]] || env+=(-E FAKE_LOG=1 -E VKSHIM_LOG=1)
while IFS='=' read -r k v; do case "$k" in FAKEPROP_*|FAKE_KGSL_CHIP|FAKE_KGSL_DUMP|FAKE_KGSL_VERBOSE|FAKE_KGSL_BACKTRACE|VKSHIM_HAL|VKT_DEVICE) env+=(-E "$k=$v");; esac; done < <(env)
# shellcheck disable=SC2086
exec qemu-aarch64 ${QEMU_EXTRA:-} -L "$ROOT" "${env[@]}" "$O/$prog" "$@"
