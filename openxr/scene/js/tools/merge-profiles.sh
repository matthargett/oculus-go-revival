#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Merge the profiles recorded on the headset into one file for an "optimize" build.
#   bash merge-profiles.sh LLVM_PROFDATA DIR OUT.profdata [WEIGHTS]
# WEIGHTS defaults to ../ci/profile-weights: one "pattern weight" per line. The files of each
# pattern form a group. A group with weight 0 is left out. The others are scaled so that each
# group's share of the merged counts is its weight over the sum of weights, whatever it recorded:
# a program that ran ten times longer does not count ten times more.
set -euo pipefail
[[ $# -eq 3 || $# -eq 4 ]] || { sed -n 3,8p "$0" >&2; exit 2; }
pd=$1 dir=$2 out=$3 weights=${4:-$(dirname "$0")/../ci/profile-weights}
total() { "$pd" show "$1" | sed -n 's/^Total count: //p'; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
shopt -s nullglob
n=0; : >"$tmp/groups"
while read -r pattern weight _; do
  [[ -n "$pattern" && "$pattern" != \#* ]] || continue
  [[ "$weight" =~ ^[0-9]+$ ]] || { echo "$weights: bad weight for $pattern" >&2; exit 2; }
  files=("$dir"/$pattern)
  if [[ "$weight" == 0 ]]; then echo "left out: $pattern (${#files[@]} files, weight 0)"; continue; fi
  if [[ ${#files[@]} -eq 0 ]]; then echo "no files: $pattern"; continue; fi
  n=$((n+1))
  "$pd" merge -o "$tmp/g$n.profdata" "${files[@]}"
  echo "$tmp/g$n.profdata $weight $(total "$tmp/g$n.profdata") ${#files[@]} $pattern" >>"$tmp/groups"
done <"$weights"
[[ $n -gt 0 ]] || { echo "no profiles in $dir match a group with a weight in $weights" >&2; exit 1; }
# llvm-profdata takes integer weights, so scale every group against the largest weighted total.
python3 -I - "$tmp/groups" >"$tmp/args" <<'P'
import sys
rows=[l.split(None,4) for l in open(sys.argv[1])]
want=[int(w)/max(int(t),1) for _,w,t,_,_ in rows]          # multiplier that gives each group "weight" counts
lo=min(want)
for (path,w,t,k,pat),m in zip(rows,want):
    s=max(1,min(100000,round(m/lo)))
    print(f"-weighted-input={s},{path}")
    print(f"group {pat.strip()}: {k} files, total {t}, weight {w}, scale {s}", file=sys.stderr)
P
mapfile -t args <"$tmp/args"
"$pd" merge -o "$out" "${args[@]}"
"$pd" show "$out" | sed -n '/^Total functions/p; /^Total count/p'
