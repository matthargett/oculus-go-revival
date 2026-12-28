#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# cts.sh NAME JOBS [run-cts flags...] QUERY...    results in $WORK/res/NAME.{json,log,out}
# Example: cts.sh api-s0 3 -shard-count 5 -shard-index 0 'webgpu:api,operation,*'
: "${WORK:?}" "${OUT:?}" "${BLOB:?}"
here=$(cd "$(dirname "$0")" && pwd)
name=$1 jobs=$2; shift 2
mkdir -p "$WORK/res"
cd "$WORK/dawn-src" && exec "$WORK/run-cts" node -bin "$WORK/dawn" -cts "$WORK/cts" -node "$here/node.sh" \
  -build=false -backend vulkan -flag enable-dawn-features=allow_unsafe_apis -j "$jobs" -case-timeout 4m \
  -colors=false -output "$WORK/res/$name.json" -log "$WORK/res/$name.log" "$@" >"$WORK/res/$name.out" 2>&1
