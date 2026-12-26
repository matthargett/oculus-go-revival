#!/bin/bash
# usage: qrun.sh OUTNAME LOGNAME [timeout-seconds] [extra kernel args]
K=${K:?set K to the study work directory}
out=$1; log=$2; to=${3:-600}; extra=$4
timeout -s KILL $to qemu-system-aarch64 \
  -M virt,gic-version=2,dtb-randomness=off,virtualization=on -cpu cortex-a57 -smp 1 -m 1024 \
  -icount shift=0 -rtc base=2020-01-01T00:00:00,clock=vm \
  -nographic -no-reboot -monitor none -serial stdio -net none \
  -kernel $K/$out/arch/arm64/boot/Image -initrd $K/bench/initramfs.cpio.gz \
  -append "console=ttyAMA0 earlycon=pl011,0x9000000 panic=-1 loglevel=7 keep_bootcon $extra" \
  < /dev/null > $K/$log 2>&1
echo "qemu exit $?" >> $K/$log
