#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Android arm64 Node under qemu-user, with the fake KGSL layer and the driver in BLOB.
# Give this file to run-cts as -node. Needs WORK (from setup.sh), OUT (the rig's build
# output) and BLOB in the environment.
: "${WORK:?}" "${OUT:?}" "${BLOB:?}"
P=/data/data/com.termux/files/usr
# Listing test cases needs no GPU: the host Node does it far quicker.
for a in "$@"; do if [[ $a == --list ]]; then exec node "$@"; fi; done
exec qemu-aarch64 -L "$WORK/root" \
  -E "LD_LIBRARY_PATH=$WORK/lib:$OUT/lib:${BLOB_OVERRIDE:+$BLOB_OVERRIDE:}$BLOB:$P/lib" \
  -E "LD_PRELOAD=libfakekgsl.so:libcrashlog.so" -E "RIGCRASH_LOG=${RIGCRASH_LOG:-$WORK/crash.log}" \
  ${WGSL_BACKEND:+-E "WGSL_BACKEND=$WGSL_BACKEND"} ${FAKE_KGSL_LOG:+-E "FAKE_KGSL_LOG=$FAKE_KGSL_LOG"} ${FAKE_KGSL_MAXMEM:+-E "FAKE_KGSL_MAXMEM=$FAKE_KGSL_MAXMEM"} ${FAKE_KGSL_DATA:+-E "FAKE_KGSL_DATA=$FAKE_KGSL_DATA"} \
  "$WORK/root$P/bin/node" "$@"
