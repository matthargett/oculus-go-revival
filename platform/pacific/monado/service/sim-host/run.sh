#!/bin/bash
# SPDX-License-Identifier: MIT
# Host check of ../sim.patch and ../pacific_sim.cpp against the pinned Monado.
# Applies the patches build.sh applies, swaps the IMU socket for a synthetic
# packet thread, and runs an OpenXR client shaped like Chromium's back end,
# in process and across the IPC, steered through the mode file and through a
# stand-in for the property. The same client then runs once more each way
# with what Chromium does not ask for: the PS VR2 Sense's own profile, the
# gamepad's, and haptic outputs.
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
# The service's socket is $out/.sim.XXXXXX/rN/monado_comp_ipc, 31 bytes more than $out, and Monado takes
# a socket path of at most 107 bytes (ipc_server_mainloop_linux.c:103).
bytes=$(printf %s "$out" | wc -c)
if ((bytes > 76)); then
    echo "The output directory's path is $bytes bytes long. Use one of at most 76: the service's socket path is 31 longer, and Monado takes at most 107." >&2
    exit 1
fi
d=$(mktemp -d "$out/.sim.XXXXXX")
trap 'rm -rf "$d"' EXIT
src="$d/src"
mkdir -p "$src"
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
cp "$service/pacific_sim.cpp" "$service/pacific_sim_mode.h" "$here/host_head.cpp" "$service/prediction.hpp" "$service/../profile/pacific.hpp" \
   "$repo/openxr/prism14/pose.h" "$driver/"

client="$d/sim_check"
"${CXX:-c++}" -std=c++17 -O1 -Wall -Wextra -Wno-missing-field-initializers \
    -I"$src/src/external/openxr_includes" "$here/sim_check.cpp" -o "$client" -ldl
# What counts as a mode, which source wins, and what one poll of the file costs here. No Monado needed.
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror -I"$service" "$here/mode_check.cpp" -o "$d/mode_check"
mkdir "$d/unit"
echo "== mode sources without Monado, on $(stat -f -c %T "$d/unit")"
"$d/mode_check" "$d/unit" || { echo "sim-host: FAILED" >&2; exit 1; }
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
status=0
bad() { echo "$*" >&2; status=1; }
# The runtime gets both names in every run. The file is the mode file, named here because the host has
# no /data/local/tmp/apptest. The property is a file that stands in for debug.pacific.sim. A source is
# absent when its file is.
mkdir "$d/apptest"
export PACIFIC_SIM_FILE="$d/apptest/sim-mode" PACIFIC_SIM_PROPERTY="$d/property"
sources() {  # File content or -, property content or -.
    rm -f "$PACIFIC_SIM_FILE" "$PACIFIC_SIM_PROPERTY"
    [[ $1 == - ]] || printf '%b' "$1" >"$PACIFIC_SIM_FILE"
    [[ $2 == - ]] || printf '%b' "$2" >"$PACIFIC_SIM_PROPERTY"
}
# A PACIFIC_SIM build says so once per start, with a source or without one, and says what it found.
notice() {  # Log, devices, what the start line says of the sources.
    local n
    n=$(grep -c '^PacificSim PACIFIC_SIM build, not for release' "$1" || true)
    echo "start notice lines in $(basename "$1"): $n"
    [[ $n == 1 ]] || bad "expected one start notice"
    grep -q "scripted devices $2\$" "$1" || bad "start notice does not say the devices are $2"
    grep -q "At start: $3, scripted devices" "$1" || bad "start notice does not say: $3"
}
modes() { grep '^PacificSim mode=' "$1" | cut -d' ' -f2- | tr '\n' ' ' | sed 's/ $//' || true; }
# Every mode line of a walk names the source that steered it: the start, and each write the client
# counted as a change. The client says how many those were in its last line but one.
walked() {  # Runtime log, source, client log.
    local n want
    n=$(grep -c "^PacificSim mode=[0-9]* source=$2\$" "$1" || true)
    want=$(sed -n 's/^wrote [0-9]* modes, \([0-9]*\) of them a change$/\1/p' "$3")
    want=$((${want:--2} + 1))
    echo "$(basename "$1") has $n mode lines from the $2, $(grep -c '^PacificSim mode=' "$1" || true) in all"
    [[ $n == "$want" && $(grep -c '^PacificSim mode=' "$1") == "$want" ]] || bad "expected $want mode lines, all from the $2"
}
# A vibration reaches the device that holds the role, and the runtime says so, at most once a second
# for each output. Chromium has no haptic action at the pin, so its walk leaves no such line.
outputs() {  # Runtime log, yes or no.
    local n=0 each
    for each in 'left PS VR2 Sense" name=0xc000' 'right PS VR2 Sense" name=0xc000' 'Xbox gamepad" name=0x6000' \
        'Xbox gamepad" name=0x6100' 'Xbox gamepad" name=0x6200' 'Xbox gamepad" name=0x6300'; do
        ! grep -q "^PacificSim output device=\"Scripted $each type=0 amplitude=0.50 calls=1\$" "$1" || n=$((n + 1))
    done
    echo "$(basename "$1") has the first vibration of $n of 6 outputs, $(grep -c '^PacificSim output' "$1" || true) output lines in all"
    if [[ $2 == yes ]]; then
        [[ $n == 6 ]] || bad "expected a line for each Sense and for the gamepad's four outputs"
        ! grep '^PacificSim output' "$1" | grep -q Touch || bad "a Touch has no output"
    else
        ! grep -q '^PacificSim output' "$1" || bad "an output line without a haptic action"
    fi
}
# What a run shows beyond its failures and its last line. The first walk shows what was suggested, what
# a Sense is bound to, and the measurements. The patched runs show theirs.
shown() {
    case $1 in
    on-file) echo '^(suggest |not suggested|[0-9]+ of Chromium|runtime lists|mode +[0-9]+ held|mode [0-9]+[:,] [^p])';;
    patched) echo '^(suggest .*(sense|xbox)|device [0-9]|mode +[0-9]+:|mode [0-9]+, |gamepad through)';;
    ipc-file) echo '^(mode +[0-9]+ held|mode +[0-9]+:|mode [0-9]+, )';;
    ipc-patched) echo '^(mode [0-9]+[:,] [^p]|gamepad through)';;
    *) echo '^mode +[0-9]+ held';;
    esac
}
# What sim_check's edges and late runs must leave in the log, and nothing else: no line for a source
# that went away, and none from the source that did not give the mode at start, which is not read.
edges='mode=2 source=file mode=7 source=file mode=5 source=file mode=3 source=file'
late='mode=4 source=property mode=5 source=property'
said() {  # Log, the mode lines it must hold.
    echo "$(basename "$1"): $(modes "$1")"
    [[ $(modes "$1") == "$2" ]] || bad "expected: $2"
}
inert() {  # Name, what the start line says.
    "$client" "$d/OFF/$lib" off >"$d/$1.log" 2>"$d/$1.err" || status=1
    grep '^FAIL ' "$d/$1.log" | cut -c1-170 || true
    tail -2 "$d/$1.log"
    notice "$d/$1.err" 'absent until the service restarts' "$2"
    ! grep -q '^PacificSim mode=' "$d/$1.err" || bad "a mode line without a valid source"
}
process() {  # Name, then the client's arguments after the library.
    local name=$1
    shift
    "$client" "$d/OFF/$lib" "$@" >"$d/$name.log" 2>"$d/$name.err" || status=1
    grep '^FAIL ' "$d/$name.log" | cut -c1-170 || true
    grep -E "$(shown "$name")" "$d/$name.log" || true
    tail -1 "$d/$name.log"
    # The scripted position has to sit on a predicted orientation, as on the device (pacific.cpp, prediction.hpp).
    grep '^HostHead ' "$d/$name.err" || true
    grep -Eq '^HostHead calls=[0-9]+ predicted=[1-9][0-9]* check=1$' "$d/$name.err" || bad "the head never gave a predicted pose"
}
runs=0
served() {  # Name, then the client's arguments after the library. The log is $d/$name.service.
    local name=$1 hold server run
    shift
    # A runtime directory per service, with a short name: its socket's path has a fixed limit.
    runs=$((runs + 1))
    run="$d/r$runs"
    mkdir "$run"
    chmod 700 "$run"
    mkfifo "$d/stdin-$name"
    sleep 300 >"$d/stdin-$name" &
    hold=$!
    XDG_RUNTIME_DIR="$run" "$d/ON/src/xrt/targets/service/monado-service" \
        <"$d/stdin-$name" >"$d/$name.service" 2>&1 &
    server=$!
    for _ in $(seq 100); do [[ -S "$run/monado_comp_ipc" ]] && break; sleep .1; done
    if [[ -S "$run/monado_comp_ipc" ]]; then
        XDG_RUNTIME_DIR="$run" "$client" "$d/ON/$lib" "$@" 2>/dev/null >"$d/$name.log" || status=1
    else
        bad "the service of $name made no socket at $run/monado_comp_ipc. The end of its log:"
        tail -5 "$d/$name.service" >&2
        : >"$d/$name.log"
    fi
    kill "$server" "$hold" 2>/dev/null || true
    wait "$server" 2>/dev/null || true
    # Every mode of a walk is shown once, for the file. The other runs show their failures and what held.
    grep '^FAIL ' "$d/$name.log" | cut -c1-170 || true
    grep -E "$(shown "$name")" "$d/$name.log" || true
    tail -1 "$d/$name.log"
}
none='file not usable (errno 2), property unset or not 0-1023, mode source none'

echo "== in process, no file and no property"
sources - -
inert off "$none"
echo "== in process, no file, and the property not named at all"
(unset PACIFIC_SIM_PROPERTY; inert unnamed "$none"; exit $status) || status=1
echo "== in process, file malformed at start"
sources '1024\n' -
inert bad-file 'file not usable (not 0-1023), property unset or not 0-1023, mode source none'
echo "== in process, file empty at start"
sources '' -
inert empty-file 'file not usable (not 0-1023), property unset or not 0-1023, mode source none'
echo "== in process, property malformed at start"
sources - '1024\n'
inert bad-property "$none"

echo "== in process, steered by the file"
sources '0\n' -
process on-file on "$PACIFIC_SIM_FILE"
notice "$d/on-file.err" present 'file valid, property unset or not 0-1023, mode source file'
walked "$d/on-file.err" file "$d/on-file.log"
outputs "$d/on-file.err" no
echo "== in process, steered by the property"
sources - '0\n'
process on-property on "$PACIFIC_SIM_PROPERTY"
notice "$d/on-property.err" present 'file not usable (errno 2), property valid, mode source property'
walked "$d/on-property.err" property "$d/on-property.log"
echo "== in process, a client that also asks for the Sense's profile, the gamepad and haptics"
sources '0\n' -
process patched patched "$PACIFIC_SIM_FILE"
notice "$d/patched.err" present 'file valid, property unset or not 0-1023, mode source file'
walked "$d/patched.err" file "$d/patched.log"
outputs "$d/patched.err" yes
echo "== in process, both valid and different at start: the file gives the mode, the property is not read"
sources '2\n' '4\n'
process edges edges "$PACIFIC_SIM_FILE" "$PACIFIC_SIM_PROPERTY"
notice "$d/edges.err" present 'file valid, property valid, mode source file'
said "$d/edges.err" "$edges"
echo "== in process, started on the property, then a file appears: it is not read"
sources - '4\n'
process late late "$PACIFIC_SIM_FILE" "$PACIFIC_SIM_PROPERTY"
notice "$d/late.err" present 'file not usable (errno 2), property valid, mode source property'
said "$d/late.err" "$late"

echo "== service process and IPC client, steered by the file"
sources '0\n' -
served ipc-file on "$PACIFIC_SIM_FILE"
notice "$d/ipc-file.service" present 'file valid, property unset or not 0-1023, mode source file'
walked "$d/ipc-file.service" file "$d/ipc-file.log"
outputs "$d/ipc-file.service" no
echo "== service process and IPC client, steered by the property"
sources - '0\n'
served ipc-property on "$PACIFIC_SIM_PROPERTY"
notice "$d/ipc-property.service" present 'file not usable (errno 2), property valid, mode source property'
walked "$d/ipc-property.service" property "$d/ipc-property.log"
echo "== service process and IPC client that also asks for the Sense's profile, the gamepad and haptics"
sources '0\n' -
served ipc-patched patched "$PACIFIC_SIM_FILE"
notice "$d/ipc-patched.service" present 'file valid, property unset or not 0-1023, mode source file'
walked "$d/ipc-patched.service" file "$d/ipc-patched.log"
outputs "$d/ipc-patched.service" yes
echo "== service process and IPC client, both valid and different at start: the file gives the mode"
sources '2\n' '4\n'
served ipc-edges edges "$PACIFIC_SIM_FILE" "$PACIFIC_SIM_PROPERTY"
notice "$d/ipc-edges.service" present 'file valid, property valid, mode source file'
said "$d/ipc-edges.service" "$edges"
echo "== service process and IPC client, started on the property, then a file appears: it is not read"
sources - '4\n'
served ipc-late late "$PACIFIC_SIM_FILE" "$PACIFIC_SIM_PROPERTY"
notice "$d/ipc-late.service" present 'file not usable (errno 2), property valid, mode source property'
said "$d/ipc-late.service" "$late"
[[ $status == 0 ]] && echo "sim-host: all checks passed" || echo "sim-host: FAILED"
exit $status
