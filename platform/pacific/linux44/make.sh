#!/bin/sh
# Run Kbuild with an LLVM toolchain first on PATH. Use separate source and object dirs.
set -eu
: "${SRC:?set SRC to the prepared kernel directory}"
: "${OUT:?set OUT to a separate absolute output directory}"
case "$OUT" in /*) ;; *) echo "OUT must be absolute" >&2; exit 2;; esac
export LC_ALL=C
export KBUILD_BUILD_USER="${KBUILD_BUILD_USER:-pacific}"
export KBUILD_BUILD_HOST="${KBUILD_BUILD_HOST:-builder}"
set -- -j"${JOBS:-4}" -C "$SRC" O="$OUT" ARCH=arm64 LLVM=1 LLVM_IAS=1 \
    CC=clang CROSS_COMPILE=aarch64-linux-gnu- CROSS_COMPILE_ARM32=arm-linux-gnueabi- \
    CLANG_TRIPLE=aarch64-linux-gnu- "$@"
if [ "$(uname -s)" = Darwin ]; then
    : "${LIBCRYPTO:?set LIBCRYPTO to the built openssl source directory}"
    : "${HOST_INCLUDE:?set HOST_INCLUDE to the directory containing elf.h}"
    set -- "$@" HOSTCC=/usr/bin/clang HOSTCXX=/usr/bin/clang++ \
        HOSTCFLAGS="-O2 -I$HOST_INCLUDE -Wno-deprecated-declarations -Wno-error=implicit-function-declaration" \
        CRYPTO_LIBS="$LIBCRYPTO/libcrypto.a" CRYPTO_CFLAGS="-I$LIBCRYPTO/include"
fi
exec make "$@"
