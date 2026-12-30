#!/bin/bash
# usage: qrun-fax.sh OUT LOG train PROFRAW [timeout-seconds] ["extra kernel args"]
#        qrun-fax.sh OUT LOG measure|dry - [timeout-seconds] ["extra kernel args"]
#
# Boots $K/OUT under QEMU with the facsimile root filesystem (mkroot.sh).
#   train    -smp 4, no icount; the guest writes the raw PGO profile to a
#            second virtio disk, extracted here to PROFRAW.
#   measure  -smp 1 -icount shift=0, the same machine as tools/qrun.sh; RESULT
#            lines in LOG are read by tools/qtab.py.
#   dry      the training sequence on a kernel without PGO (for debugging).
# The root image is attached read-only, so several runs can share it.
: "${K:?set K to the work directory}"
out=$1; log=$2; mode=$3; prof=$4; to=${5:-3600}; extra=$6
img=${FAXIMG:-$K/fax/root.img}
case "$log" in /*) ;; *) log=$K/$log;; esac
disk=$log.disk
rm -f "$disk"; truncate -s 64M "$disk"
if [ "$mode" = measure ]; then
  cpu="-smp 1 -icount shift=0 -rtc base=2020-01-01T00:00:00,clock=vm"
else
  cpu="-smp ${FAX_SMP:-4} -accel tcg,thread=${FAX_TCG_THREAD:-single} -rtc base=2020-01-01T00:00:00"
fi
# the root disk is listed last: virtio-mmio transports are probed in reverse order, so it becomes vda
timeout -s KILL "$to" qemu-system-aarch64 \
  -M virt,gic-version=2,dtb-randomness=off,virtualization=on -cpu cortex-a57 -m 2048 $cpu \
  -nographic -no-reboot -monitor none -serial stdio -net none \
  -drive if=none,file="$disk",format=raw,id=d1 -device virtio-blk-device,drive=d1 \
  -drive if=none,file="$img",format=raw,id=d0,readonly=on -device virtio-blk-device,drive=d0 \
  -kernel "$K/$out/arch/arm64/boot/Image" \
  -append "console=ttyAMA0 earlycon=pl011,0x9000000 panic=-1 loglevel=7 keep_bootcon root=/dev/vda rootfstype=ext4 ro init=/fax/faxinit fax.mode=$mode $extra" \
  < /dev/null > "$log" 2>&1
echo "qemu exit $?" >> "$log"
rc=0
if [ "$mode" = train ]; then
  python3 -I - "$disk" "$prof" <<'PY' || rc=1
import sys, struct
f = open(sys.argv[1], 'rb'); h = f.read(16)
if h[:8] != b'PGOPROF\0':
    print('no profile header on disk'); sys.exit(1)
n = struct.unpack('<Q', h[8:])[0]
open(sys.argv[2], 'wb').write(f.read(n)); print('extracted', n, 'bytes')
PY
fi
rm -f "$disk"
exit $rc
