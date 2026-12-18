#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Standalone reader. This script does not install or start it.
set -euo pipefail
cd "$(dirname "$0")"
umask 077
mkdir -p build
"${HOSTCC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror test-fusion.c -lm -o build/test-fusion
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
"$TOOL/aarch64-linux-android34-clang" -std=gnu11 -O2 -mcpu=kryo -Wall -Wextra -Werror -Wno-unused-function \
    -I"$probe" -I"$SENSOR_UAPI" motiond.c -llog -lm -Wl,-s -o build/pacific-imu
"$TOOL/llvm-readelf" -d build/pacific-imu | grep NEEDED
