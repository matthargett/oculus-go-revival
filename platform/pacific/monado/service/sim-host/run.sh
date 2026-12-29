#!/bin/bash
# SPDX-License-Identifier: MIT
# Host check of ../sim.patch and ../pacific_sim.cpp against the pinned Monado.
# Applies the patches build.sh applies, swaps the IMU socket for a synthetic
# packet thread, and runs an OpenXR client shaped like Chromium's back end,
# in process and across the IPC.
# Nothing is written outside the output directory. See ../SIM.md.
set -euo pipefail
umask 077
here=$(cd "$(dirname "$0")" && pwd)
service=$(cd "$here/.." && pwd)
repo=$(cd "$service/../../../.." && pwd)
: "${MONADO:?Pinned upstream checkout}" "${EIGEN3_DIR:?Eigen3Config.cmake directory}"
out=${1:?Scratch output directory outside this checkout}
revision=1f117617d2589fe9d6e163f94cca8df5a3df3edd
grep -q "^revision=$revision\$" "$service/build.sh" || { echo 'build.sh pins another Monado revision' >&2; exit 1; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
case $out/ in "$repo"/*) echo 'Use an output directory outside this checkout' >&2; exit 1;; esac
d=$(mktemp -d "$out/.sim.XXXXXX")
trap 'rm -rf "$d"' EXIT
src="$d/src"
mkdir -p "$src" "$d/xdg"
chmod 700 "$d/xdg"
git -C "$MONADO" archive "$revision" | tar -xf - -C "$src"
(cd "$src" && git apply --unidiff-zero "$service/combined-samplers.patch" "$service/guest.patch")
(cd "$src" && git apply --unidiff-zero "$service/sim.patch")
echo "sim.patch applies after guest.patch"
(cd "$src" && git apply --unidiff-zero "$here/host.patch")
driver="$src/src/xrt/drivers/simulated"
# A synthetic lens table. The Go calibration is private and is not used here.
(cd "$repo/openxr/prism14"
 python3 -B -c 'from test_lens import synthetic; import sys; sys.stdout.buffer.write(synthetic())') >"$d/fixture.bin"
REPO="$repo" python3 -B "$repo/openxr/prism14/lens.py" "$d/fixture.bin" "$driver/lens.h"
cp "$service/pacific_sim.cpp" "$here/host_head.cpp" "$service/prediction.hpp" "$service/../profile/pacific.hpp" \
   "$repo/openxr/prism14/pose.h" "$driver/"

client="$d/sim_check"
"${CXX:-c++}" -std=c++17 -O1 -Wall -Wextra -Wno-missing-field-initializers \
    -I"$src/src/external/openxr_includes" "$here/sim_check.cpp" -o "$client" -ldl
export XRT_COMPOSITOR_NULL=1
for mode in OFF ON; do
    # CMAKE_EXTRA carries host-specific definitions, such as a libudev outside the system paths.
    # shellcheck disable=SC2086
    cmake -S "$src" -B "$d/$mode" -G Ninja -DCMAKE_BUILD_TYPE=Release -DEigen3_DIR="$EIGEN3_DIR" \
        -DXRT_FEATURE_SERVICE=$mode -DXRT_BUILD_DRIVER_SIMULATED=ON -DBUILD_TESTING=OFF \
        ${CMAKE_EXTRA:-} >"$d/configure-$mode.log" 2>&1 || { tail -20 "$d/configure-$mode.log"; exit 1; }
    cmake --build "$d/$mode" --target openxr_monado $([[ $mode == ON ]] && echo monado-service) \
        -j "${JOBS:-4}" >"$d/build-$mode.log" 2>&1 || { tail -40 "$d/build-$mode.log"; exit 1; }
    if grep -n 'warning:' "$d/build-$mode.log" | grep -E 'pacific_sim|host_head|android_prober|target_builder_legacy'; then
        echo "warnings in the changed files" >&2
        exit 1
    fi
done
lib=src/xrt/targets/openxr/libopenxr_monado.so
# A PACIFIC_SIM build says so once per start, with the property or without it.
notice() {
    local n
    n=$(grep -c '^PacificSim PACIFIC_SIM build, not for release' "$1" || true)
    echo "start notice lines in $(basename "$1"): $n"
    [[ $n == 1 ]] || { echo "expected one start notice" >&2; status=1; }
    grep -q "scripted devices $2\$" "$1" || { echo "start notice does not say the devices are $2" >&2; status=1; }
}
status=0

echo "== in process, property unset"
env -u PACIFIC_SIM_FILE "$client" "$d/OFF/$lib" off >"$d/off.log" 2>"$d/off.err" || status=1
tail -2 "$d/off.log"
notice "$d/off.err" 'absent until the service restarts'
! grep -q '^PacificSim mode=' "$d/off.err" || { echo "a mode line without the property" >&2; status=1; }
echo "== in process, property malformed at start"
echo 16 >"$d/mode"
PACIFIC_SIM_FILE="$d/mode" "$client" "$d/OFF/$lib" off >"$d/bad.log" 2>"$d/bad.err" || status=1
tail -1 "$d/bad.log"
notice "$d/bad.err" 'absent until the service restarts'
echo "== in process, property set"
echo 0 >"$d/mode"
PACIFIC_SIM_FILE="$d/mode" "$client" "$d/OFF/$lib" on >"$d/on.log" 2>"$d/on.err" || status=1
grep '^FAIL' "$d/on.log" | cut -c1-170 || true
grep '^suggest ' "$d/on.log"
tail -1 "$d/on.log"
notice "$d/on.err" present
# The scripted position has to sit on a predicted orientation, as on the device (pacific.cpp, prediction.hpp).
grep '^HostHead ' "$d/on.err" || true
grep -Eq '^HostHead calls=[0-9]+ predicted=[1-9][0-9]* check=1$' "$d/on.err" || { echo "the head never gave a predicted pose" >&2; status=1; }

echo "== service process and IPC client"
echo 0 >"$d/mode"
mkfifo "$d/stdin"
sleep 300 >"$d/stdin" &
hold=$!
XDG_RUNTIME_DIR="$d/xdg" PACIFIC_SIM_FILE="$d/mode" \
    "$d/ON/src/xrt/targets/service/monado-service" <"$d/stdin" >"$d/service.log" 2>&1 &
server=$!
for _ in $(seq 100); do [[ -S "$d/xdg/monado_comp_ipc" ]] && break; sleep .1; done
XDG_RUNTIME_DIR="$d/xdg" PACIFIC_SIM_FILE="$d/mode" "$client" "$d/ON/$lib" on 2>/dev/null >"$d/ipc.log" || status=1
kill "$server" "$hold" 2>/dev/null || true
wait "$server" 2>/dev/null || true
grep -E '^(FAIL|mode +[0-9]+:)' "$d/ipc.log" | cut -c1-170
tail -1 "$d/ipc.log"
notice "$d/service.log" present
echo "service saw $(grep -c '^PacificSim mode=' "$d/service.log") mode lines"
[[ $status == 0 ]] && echo "sim-host: all checks passed" || echo "sim-host: FAILED"
exit $status
