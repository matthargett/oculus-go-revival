#!/bin/bash
# usage: qrun-pgo.sh OUTNAME LOGNAME PROFRAW_OUT [timeout]  -- training run: boots OUT with the PGO wrapper initramfs,
# the guest writes the raw profile to a virtio disk; it is extracted to PROFRAW_OUT
K=${K:?set K to the study work directory}
out=$1; log=$2; prof=$3; to=${4:-900}
disk=$K/$log.disk
rm -f $disk; truncate -s 256M $disk
timeout -s KILL $to qemu-system-aarch64 \
  -M virt,gic-version=2,dtb-randomness=off,virtualization=on -cpu cortex-a57 -smp 1 -m 1024 \
  -icount shift=0 -rtc base=2020-01-01T00:00:00,clock=vm \
  -nographic -no-reboot -monitor none -serial stdio -net none \
  -drive if=none,file=$disk,format=raw,id=d0 -device virtio-blk-device,drive=d0 \
  -kernel $K/$out/arch/arm64/boot/Image -initrd $K/bench/initramfs-pgo.cpio.gz \
  -append "console=ttyAMA0 earlycon=pl011,0x9000000 panic=-1 loglevel=7 keep_bootcon" \
  < /dev/null > $K/$log 2>&1
echo "qemu exit $?" >> $K/$log
python3 -I - "$disk" "$prof" <<'PY'
import sys, struct
f = open(sys.argv[1], 'rb'); h = f.read(16)
if h[:8] != b'PGOPROF\0':
    print('no profile header on disk'); sys.exit(1)
n = struct.unpack('<Q', h[8:])[0]
open(sys.argv[2], 'wb').write(f.read(n)); print('extracted', n, 'bytes')
PY
rm -f $disk
