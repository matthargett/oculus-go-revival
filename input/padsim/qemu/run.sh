#!/usr/bin/env bash
# The kernel round trip of padsim: builds the 4.4 kernel with the lab
# configuration plus kernel.config, boots it four times under
# qemu-system-aarch64 with padsim as an unprivileged child of init, and
# compares what the kernel made of the pads with expected/.
#
#   run.sh KERNEL-TREE [BUILD-DIR]
#
# KERNEL-TREE is the prepared source tree that platform/pacific/linux44
# builds. BUILD-DIR defaults to build/ beside this file, which git
# ignores; the kernel objects take about 450 MB of it and five to ten
# minutes on eight cores. A second run reuses them.
#
# Needs on PATH: the LLVM that make.sh uses for the kernel, GNU make,
# qemu-system-aarch64, a C compiler for static arm64 Linux programs
# (CROSS_CC, default aarch64-linux-gnu-gcc), cpio, gzip and python3.
# ../build.sh must have built ../build/padsim, or PADSIM names it.
#
# UPDATE=1 writes the transcripts to expected/ and does not compare.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
if [[ $# -lt 1 || $# -gt 2 || ! -f $1/Makefile ]]; then
    echo "usage: run.sh KERNEL-TREE [BUILD-DIR]" >&2
    exit 2
fi
kernel=$(cd "$1" && pwd)
mkdir -p "${2:-$here/build}"
build=$(cd "${2:-$here/build}" && pwd)
kernel_out=${KERNEL_OUT:-$build/kernel}
padsim=${PADSIM:-$here/../build/padsim}
cross_cc=${CROSS_CC:-aarch64-linux-gnu-gcc}
scenarios=(sony generic clones plug)

if [[ ! -x $padsim ]]; then
    echo "run.sh: $padsim is missing; run ../build.sh first or set PADSIM" >&2
    exit 1
fi

make_kernel() {
    SRC=$kernel OUT=$kernel_out JOBS=${JOBS:-$(nproc)} \
        "$repo/platform/pacific/linux44/make.sh" "$@"
}

options() {
    grep '^CONFIG_' "$here/kernel.config"
}

# A configured tree is left alone, so that a second run compiles nothing.
if [[ ! -f $kernel_out/.config ||
    $(options | grep -cxFf "$kernel_out/.config") != $(options | wc -l) ]]; then
    make_kernel pacific_defconfig
    options >> "$kernel_out/.config"
    make_kernel olddefconfig
fi
# An option that Kconfig dropped would only show as a missing driver.
missing=$(options | grep -vxFf "$kernel_out/.config" || true)
if [[ -n $missing ]]; then
    echo "run.sh: the kernel configuration lost:" >&2
    echo "$missing" >&2
    exit 1
fi
make_kernel Image
image=$kernel_out/arch/arm64/boot/Image

root=$build/root
rm -rf "$root"
mkdir -p "$root/steps"
flags=(-std=c11 -Wall -Wextra -Werror -O2 -static)
"$cross_cc" "${flags[@]}" "$here/init.c" -o "$root/init"
"$cross_cc" "${flags[@]}" "$here/evread.c" -o "$root/evread"
cp "$padsim" "$root/padsim"
cp "$here"/steps/*.txt "$root/steps/"
(cd "$root" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 2>/dev/null) |
    gzip -9n > "$build/initramfs.cpio.gz"

# One processor and instruction counting: a guest instruction takes one
# nanosecond of guest time however busy the host is, so the four boots
# can share it. An idle guest still follows the host's clock, so two runs
# agree to a few milliseconds and not to the instruction. The console is
# the kernel log on the early PL011 console: this kernel does not bind its
# PL011 driver on the virt board, and init writes to /dev/kmsg.
boot() {
    timeout -s KILL "${TIMEOUT:-900}" qemu-system-aarch64 \
        -M virt,gic-version=2,dtb-randomness=off,virtualization=on -cpu cortex-a57 \
        -smp 1 -m 1024 -icount shift=0 -rtc base=2020-01-01T00:00:00,clock=vm \
        -nographic -no-reboot -monitor none -serial stdio -net none \
        -kernel "$image" -initrd "$build/initramfs.cpio.gz" \
        -append "console=ttyAMA0 earlycon=pl011,0x9000000 panic=-1 loglevel=7 keep_bootcon steps=$1" \
        < /dev/null > "$build/raw-$1.log" 2>&1
}

pids=()
for name in "${scenarios[@]}"; do
    boot "$name" &
    pids+=($!)
done
status=0
for index in "${!scenarios[@]}"; do
    name=${scenarios[$index]}
    if ! wait "${pids[$index]}"; then
        echo "run.sh: qemu failed or timed out in $name; see $build/raw-$name.log" >&2
        status=1
    fi
done

for name in "${scenarios[@]}"; do
    if ! grep -q 'reboot: Power down' "$build/raw-$name.log"; then
        echo "$name: the guest did not reach the end of its steps" >&2
        status=1
        continue
    fi
    if python3 -I "$here/check.py" "$build/raw-$name.log" > "$build/$name.txt"; then
        echo "$name: $(grep -c '^  ok ' "$build/$name.txt") checks passed"
    else
        echo "$name: checks failed:" >&2
        grep '^  FAIL' "$build/$name.txt" >&2 || true
        status=1
    fi
    if [[ ${UPDATE:-} == 1 ]]; then
        cp "$build/$name.txt" "$here/expected/$name.txt"
    elif ! diff -u "$here/expected/$name.txt" "$build/$name.txt" > "$build/$name.diff"; then
        echo "$name: differs from expected/$name.txt; see $build/$name.diff" >&2
        status=1
    fi
done
exit $status
