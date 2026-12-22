#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${CC25:?path to aarch64-linux-android25-clang}"
: "${KERNEL:?path to the prepared kernel source}"
src=$(cd "$(dirname "$0")" && pwd)
case ${PACIFIC_LM:-0} in
    0|1) ;;
    *) echo 'Expected PACIFIC_LM=0 or 1' >&2; exit 2 ;;
esac
case ${PACIFIC_KEEP:-0} in
    0|1) ;;
    *) echo 'Expected PACIFIC_KEEP=0 or 1' >&2; exit 2 ;;
esac
case ${PACIFIC_KEEP_SECONDS:-50} in
    50) ;;
    120) if [ "${PACIFIC_KEEP:-0}" != 1 ]; then
             echo 'PACIFIC_KEEP_SECONDS=120 needs PACIFIC_KEEP=1' >&2; exit 2
         fi ;;
    *) echo 'Expected PACIFIC_KEEP_SECONDS=50 or 120' >&2; exit 2 ;;
esac
case ${PACIFIC_FAULT_SITES:-0} in
    0|1) ;;
    *) echo 'Expected PACIFIC_FAULT_SITES=0 or 1' >&2; exit 2 ;;
esac
case ${PACIFIC_GPU_AUDIT:-0} in
    0) audit=0 reverse=0 ;;
    1) audit=1 reverse=0 ;;
    reverse) audit=1 reverse=1 ;;
    *) echo 'Expected PACIFIC_GPU_AUDIT=0, 1 or reverse' >&2; exit 2 ;;
esac
if [ "$audit" = 1 ] && [ "${PACIFIC_LM:-0}" != 1 ]; then
    echo 'PACIFIC_GPU_AUDIT needs PACIFIC_LM=1' >&2; exit 2
fi
case ${PACIFIC_TILE:-0} in
    0) ;;
    1) if [ "$audit" != 1 ] || [ "${PACIFIC_KEEP:-0}" != 1 ]; then
           echo 'PACIFIC_TILE needs PACIFIC_GPU_AUDIT=1 or reverse and PACIFIC_KEEP=1' >&2; exit 2
       fi ;;
    *) echo 'Expected PACIFIC_TILE=0 or 1' >&2; exit 2 ;;
esac
"$CC25" -DPACIFIC_KEEP_SECONDS="${PACIFIC_KEEP_SECONDS:-50}" -DPACIFIC_TILE="${PACIFIC_TILE:-0}" -DPACIFIC_FAULT_SITES="${PACIFIC_FAULT_SITES:-0}" -DPACIFIC_GPU_AUDIT="$audit" -DPACIFIC_REVERSE="$reverse" -O2 -DPACIFIC_KEEP="${PACIFIC_KEEP:-0}" -DPACIFIC_LM="${PACIFIC_LM:-0}" -mcpu=kryo -std=c11 -Wall -Wextra -Werror -s \
    -iquote "$KERNEL/include/uapi/linux" "$src/pacific-counters.c" -static \
    -Wl,--wrap=arc4random_buf,--wrap=arc4random,--wrap=arc4random_uniform \
    "$src/lab-random.c" -o "${1:?output binary}"
