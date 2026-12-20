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
"$CC25" -O2 -DPACIFIC_KEEP="${PACIFIC_KEEP:-0}" -DPACIFIC_LM="${PACIFIC_LM:-0}" -mcpu=kryo -std=c11 -Wall -Wextra -Werror -s \
    -I"$KERNEL/include/uapi/linux" "$src/pacific-counters.c" -static \
    -Wl,--wrap=arc4random_buf,--wrap=arc4random,--wrap=arc4random_uniform \
    "$src/lab-random.c" -o "${1:?output binary}"
