#!/bin/bash
# usage: build-gcc.sh OUTNAME [make args]  -- build with GCC 16.2.0 / binutils 2.47 (kernel.org crosstool), source tree K/kernel-gcc
K=${K:?set K to the study work directory}
G=$K/gcc16/gcc-16.2.0-nolibc/aarch64-linux/bin
name=$1; shift
cd $K; export TMPDIR=$K/$name/.lto-tmp
mkdir -p $K/$name/.lto-tmp
/usr/bin/time -v -o $K/$name.time make -j4 -C ${GSRC:-$K/kernel-gcc} O=$K/$name ARCH=arm64 CROSS_COMPILE=$G/aarch64-linux- CROSS_COMPILE_ARM32=arm-linux-gnueabi- "$@"
echo "build exit $?"
