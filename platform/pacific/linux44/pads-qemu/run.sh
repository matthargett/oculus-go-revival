#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# The kernel round trip of the lab's pad hook (README.md): boots the 4.4
# kernel once under qemu-system-aarch64 with init.c as PID 1, which calls
# pads_start() of ../framework-pads.h, and compares what happened with
# expected/transcript.txt.
#
#   run.sh KERNEL-TREE [BUILD-DIR]
#
# KERNEL-TREE is the prepared source tree that this directory's parent
# builds. BUILD-DIR defaults to build/ beside this file, which git
# ignores. The kernel is the one of input/padsim/qemu (the lab
# configuration plus that directory's kernel.config); KERNEL_OUT names a
# tree that run already built, and saves its 450 MB and its minutes.
#
# Needs on PATH: the LLVM that ../make.sh uses for the kernel, GNU make,
# qemu-system-aarch64, a C compiler for static arm64 Linux programs
# (CROSS_CC, default aarch64-linux-gnu-gcc), cpio, gzip and python3.
# The pad player must be built: input/padsim/build/padsim, or PADSIM names
# a build/padsim that has the player's keylayout/ beside build/.
#
# UPDATE=1 writes the transcript to expected/ and does not compare.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
lab=$(cd "$here/.." && pwd)
repo=$(cd "$here/../../../.." && pwd)
if [[ $# -lt 1 || $# -gt 2 || ! -f $1/Makefile ]]; then
    echo "usage: run.sh KERNEL-TREE [BUILD-DIR]" >&2
    exit 2
fi
kernel=$(cd "$1" && pwd)
mkdir -p "${2:-$here/build}"
build=$(cd "${2:-$here/build}" && pwd)
kernel_out=${KERNEL_OUT:-$build/kernel}
padsim=${PADSIM:-$repo/input/padsim/build/padsim}
cross_cc=${CROSS_CC:-aarch64-linux-gnu-gcc}
options_file=$repo/input/padsim/qemu/kernel.config

if [[ ! -x $padsim ]]; then
    echo "run.sh: $padsim is missing; run input/padsim/build.sh first or set PADSIM" >&2
    exit 1
fi

make_kernel() {
    SRC=$kernel OUT=$kernel_out JOBS=${JOBS:-$(nproc)} "$lab/make.sh" "$@"
}

options() {
    grep '^CONFIG_' "$options_file"
}

# A configured tree is left alone, so that a second run compiles nothing.
if [[ ! -f $kernel_out/.config ||
    $(options | grep -cxFf "$kernel_out/.config") != $(options | wc -l) ]]; then
    make_kernel pacific_defconfig
    options >> "$kernel_out/.config"
    make_kernel olddefconfig
fi
missing=$(options | grep -vxFf "$kernel_out/.config" || true)
if [[ -n $missing ]]; then
    echo "run.sh: the kernel configuration lost:" >&2
    echo "$missing" >&2
    exit 1
fi
make_kernel Image
image=$kernel_out/arch/arm64/boot/Image

# The header the hook includes comes from the image builder's own two
# functions, with the checks it applies to a pad player: the digest, a
# static arm64 program, the names and the text of the key layouts.
root=$build/root
rm -rf "$root" "$build/include"
mkdir -p "$root/framework-ld" "$build/include"
digest=$(sha256sum "$padsim" | cut -d' ' -f1)
python3 -B "$here/header.py" "$padsim" "$digest" "$build/include" "$kernel_out/.config"

"$cross_cc" -std=gnu11 -Wall -Wextra -Werror -O2 -static -I "$lab" -I "$build/include" \
    "$here/init.c" -o "$root/init"
cp "$padsim" "$root/framework-ld/padsim"
chmod 0755 "$root/framework-ld/padsim"
(cd "$root" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 2>/dev/null) |
    gzip -9n > "$build/initramfs.cpio.gz"

# One processor and instruction counting, as in input/padsim/qemu/run.sh:
# guest time does not depend on how busy the host is. The console is the
# kernel log on the early PL011 console.
status=0
timeout -s KILL "${TIMEOUT:-900}" qemu-system-aarch64 \
    -M virt,gic-version=2,dtb-randomness=off,virtualization=on -cpu cortex-a57 \
    -smp 1 -m 1024 -icount shift=0 -rtc base=2020-01-01T00:00:00,clock=vm \
    -nographic -no-reboot -monitor none -serial stdio -net none \
    -kernel "$image" -initrd "$build/initramfs.cpio.gz" \
    -append "console=ttyAMA0 earlycon=pl011,0x9000000 panic=-1 loglevel=7 keep_bootcon" \
    < /dev/null > "$build/raw.log" 2>&1 || {
    echo "run.sh: qemu failed or timed out; see $build/raw.log" >&2
    status=1
}
if ! grep -q 'reboot: Power down' "$build/raw.log"; then
    echo "run.sh: the guest did not reach the end; see $build/raw.log" >&2
    exit 1
fi
if python3 -I "$here/transcript.py" "$build/raw.log" "$build/include/framework-pad-files.h" "$padsim" \
    > "$build/transcript.txt"; then
    echo "$(grep -c '^  ok ' "$build/transcript.txt") checks passed"
else
    echo "checks failed:" >&2
    grep '^  FAIL' "$build/transcript.txt" >&2 || true
    status=1
fi
if [[ ${UPDATE:-} == 1 ]]; then
    mkdir -p "$here/expected"
    cp "$build/transcript.txt" "$here/expected/transcript.txt"
elif ! diff -u "$here/expected/transcript.txt" "$build/transcript.txt" > "$build/transcript.diff"; then
    echo "differs from expected/transcript.txt; see $build/transcript.diff" >&2
    status=1
fi
exit $status
