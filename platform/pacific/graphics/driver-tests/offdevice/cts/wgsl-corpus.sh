#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# wgsl-corpus.sh NODE PROVIDER OUT.jsonl FILE...   one process per file, 300 s limit each
node=$1 provider=$2 out=$3; shift 3
here=$(cd "$(dirname "$0")" && pwd)
for f in "$@"; do
  log=$(timeout 300 "$node" "$here/wgsl-run.cjs" "$provider" "$f" 2>&1); rc=$?
  line=$(grep -a -m1 '^WGSLRESULT ' <<<"$log" | cut -c12-)
  if [[ -n $line ]]; then echo "$line" >>"$out"
  else
    crash=$(grep -a -m1 'RIGCRASH' <<<"$log" | cut -c1-900)
    python3 -I -c 'import json,sys; print(json.dumps({"file":"/".join(sys.argv[1].split("/")[-2:]),"died":int(sys.argv[2]),"crash":sys.argv[3],"tail":sys.argv[4][-600:]}))' "$f" "$rc" "$crash" "$log" >>"$out"
  fi
done
