#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Merge the profiles recorded on the headset into one file for an "optimize" build.
#   bash merge-profiles.sh LLVM_PROFDATA DIR OUT.profdata
# DIR holds go-p3-*.profraw and go-pjs-*.profraw (the two clients drawing frames) and
# go-cts-*.profraw (the conformance runner). The runner executes far more instructions than
# the clients do in the time recorded, so a plain sum would rank the frame loop as cold.
# The clients' counts are therefore scaled up until the two groups have about the same total.
set -euo pipefail
[[ $# -eq 3 ]] || { sed -n 3,8p "$0" >&2; exit 2; }
pd=$1 dir=$2 out=$3
shopt -s nullglob
app=("$dir"/go-p3-*.profraw "$dir"/go-pjs-*.profraw)
cts=("$dir"/go-cts-*.profraw)
total() { "$pd" show "$1" | sed -n 's/^Total count: //p'; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
if [[ ${#app[@]} -eq 0 || ${#cts[@]} -eq 0 ]]; then
  all=("${app[@]}" "${cts[@]}")
  [[ ${#all[@]} -gt 0 ]] || { echo "no go-*.profraw in $dir" >&2; exit 1; }
  "$pd" merge -o "$out" "${all[@]}"
  echo "merged ${#all[@]} profiles from one group, unweighted"
else
  "$pd" merge -o "$tmp/app.profdata" "${app[@]}"
  "$pd" merge -o "$tmp/cts.profdata" "${cts[@]}"
  a=$(total "$tmp/app.profdata") c=$(total "$tmp/cts.profdata")
  w=$(python3 -c "import sys; a,c=int(sys.argv[1]),int(sys.argv[2]); print(max(1,min(1000,round(c/max(a,1)))))" "$a" "$c")
  "$pd" merge -o "$out" -weighted-input="$w,$tmp/app.profdata" "$tmp/cts.profdata"
  echo "clients: ${#app[@]} profiles, total $a; runner: ${#cts[@]} profiles, total $c; client weight $w"
fi
"$pd" show "$out" | sed -n '/^Total functions/p; /^Total count/p'
