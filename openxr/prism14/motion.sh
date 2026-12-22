#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Standalone reader. This script does not install or start it.
set -euo pipefail
cd "$(dirname "$0")"
umask 077
mkdir -p build
flags=(-O2 -Wall -Wextra -Werror)
case ${IMU_MONADO_PROBE:-0} in
    0) ;;
    1) flags+=(-DPACIFIC_IMU_MONADO_PROBE=1) ;;
    *) echo 'IMU_MONADO_PROBE must be 0 or 1' >&2; exit 2 ;;
esac
case ${IMU_MONADO_SERVICE:-0} in
    0) ;;
    1) flags+=(-DPACIFIC_IMU_MONADO_SERVICE=1) ;;
    *) echo 'IMU_MONADO_SERVICE must be 0 or 1' >&2; exit 2 ;;
esac
case ${IMU_SENSOR_HAL:-0} in
    0) ;;
    1) flags+=(-DPACIFIC_IMU_SENSOR_HAL=1) ;;
    *) echo 'IMU_SENSOR_HAL must be 0 or 1' >&2; exit 2 ;;
esac
case ${IMU_ARRIVALS:-0} in
    0) ;;
    1) flags+=(-DPACIFIC_IMU_ARRIVALS=1) ;;
    *) echo 'IMU_ARRIVALS must be 0 or 1' >&2; exit 2 ;;
esac
case ${IMU_HELLO_XR:-0} in
    0) ;;
    1) flags+=(-DPACIFIC_IMU_HELLO_XR=1) ;;
    *) echo 'IMU_HELLO_XR must be 0 or 1' >&2; exit 2 ;;
esac
if [[ -n ${IMU_THERMAL:-} && -z ${IMU_PROFILE:-} ]]; then
    echo "IMU_THERMAL requires a matching IMU_PROFILE" >&2
    exit 1
fi
if [[ -n ${IMU_PROFILE:-} ]]; then
    header=$(mktemp "$PWD/build/imu.XXXXXXXX")
    trap 'rm -f "$header"' EXIT
    python3 -B unit.py "$IMU_PROFILE" "${IMU_THERMAL:-}" >"$header"
    flags+=("-DPACIFIC_CALIBRATION=\"$header\"")
fi
"${HOSTCC:-cc}" -std=c11 "${flags[@]}" test-fusion.c -lm -o build/test-fusion
build/test-fusion
if [[ ${1:-} == --test ]]; then exit 0; fi
: "${SENSOR_UAPI:?Set SENSOR_UAPI to the patched kernel include/uapi/linux/oculus}"
: "${REPO:?Set REPO to a revival checkout containing the Pacific RAM IMU probe}"
if [[ -z ${TOOL:-} ]]; then
    tools=("${ANDROID_NDK_HOME:?}/toolchains/llvm/prebuilt/"*/bin)
    TOOL=${tools[0]}
fi
probe="${IMU_PROBE_DIR:-$REPO/platform/pacific/linux44}"
if [[ ! -f $probe/probe-imu.h ]]; then
    echo "Set IMU_PROBE_DIR to the directory containing the Pacific RAM probe-imu.h" >&2
    exit 1
fi
"$TOOL/aarch64-linux-android34-clang" -std=gnu11 "${flags[@]}" -mcpu=kryo -Wno-unused-function \
    -I"$probe" -I"$SENSOR_UAPI" motiond.c -llog -lm -Wl,-s -o build/pacific-imu
"$TOOL/llvm-readelf" -d build/pacific-imu | grep NEEDED
shasum -a 256 build/pacific-imu
