#!/bin/sh
set -eu
: "${CC25:?path to aarch64-linux-android25-clang}"
: "${LAB:?path to platform/pacific/linux44}"
: "${KERNEL:?path to prepared kernel source}"
src=$(cd "$(dirname "$0")" && pwd)
"$CC25" -std=gnu11 -static -O2 -mcpu=kryo -Wall -Wextra -Werror -Wl,-s \
    -Wl,--build-id=none -iquote "$LAB" -iquote "$KERNEL/include/uapi/linux" \
    -Wl,--wrap=arc4random_buf,--wrap=arc4random,--wrap=arc4random_uniform \
    "$LAB/lab-random.c" "$src/prism-display.c" -o "${1:?output binary}"
