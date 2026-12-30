#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Run the profile-recording conformance runner on the headset over adb and bring the
# profile back. One runner process per line of the query file, so that a driver crash or
# a time limit loses that line only; every process adds to the same profile file.
#
#   bash profile-cts.sh RUNNER CTS_ZIP QUERY_FILE OUT_DIR
#
# RUNNER is dawn_standalone_cts_runner-instrument, CTS_ZIP is cts.zip, QUERY_FILE is
# profile-queries.txt. Needs adb on PATH and one device. Environment:
#   PER_QUERY   seconds one line may take (default 300)
#   TOTAL       seconds for the whole run (default 2400); later lines are skipped
#   DEV         directory on the headset (default /data/local/tmp/cts)
set -u
if [ $# -ne 4 ]; then sed -n 3,13p "$0" >&2; exit 2; fi
runner=$1 zip=$2 queries=$3 out=$4
per=${PER_QUERY:-300} total=${TOTAL:-2400} dev=${DEV:-/data/local/tmp/cts}
mkdir -p "$out" || exit 2
adb shell "mkdir -p $dev/prof && rm -f $dev/prof/*.profraw" </dev/null || exit 2
adb push "$runner" "$dev/runner" >/dev/null </dev/null || exit 2
adb push "$zip" "$dev/cts.zip" >/dev/null </dev/null || exit 2
adb shell "chmod 755 $dev/runner" </dev/null
start=$(date +%s); ran=0; skipped=0
while IFS= read -r q <&3; do
  [ -n "$q" ] || continue
  if [ $(( $(date +%s) - start )) -ge "$total" ]; then skipped=$((skipped + 1)); continue; fi
  ran=$((ran + 1))
  echo "== $q"
  adb shell "cd $dev && LLVM_PROFILE_FILE=$dev/prof/cts-%m.profraw timeout $per ./runner --cts-zip cts.zip -q '$q' >last.log 2>&1; echo exit=\$?; grep -A4 -F '** Summary **' last.log" </dev/null
done 3<"$queries" 2>&1 | tee "$out/profile-cts.log"
ran=$(grep -c '^== ' "$out/profile-cts.log"); lines=$(grep -c . "$queries")
echo "lines run: $ran of $lines; seconds: $(( $(date +%s) - start ))" | tee -a "$out/profile-cts.log"
adb shell "ls -l $dev/prof" </dev/null | tee -a "$out/profile-cts.log"
adb pull "$dev/prof" "$out/" </dev/null
ls -l "$out/prof"
