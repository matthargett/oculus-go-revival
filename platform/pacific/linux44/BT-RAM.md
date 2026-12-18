# Pacific Bluetooth RAM diagnostic

This is for a dedicated, unlocked Pacific Go with no running Android
Bluetooth service. Use the one-shot RAM diagnostic only. Return control
to the installed system after each trial. Do not flash the diagnostic
or redistribute firmware, controller identifiers, bond files or logs.

## Transport

The Pacific uses QCA6174 Rome on the 7570000 high-speed UART. Keep
`CONFIG_SERIAL_MSM_HS`, `CONFIG_RFKILL` and `CONFIG_MSM_BT_POWER`
built in. Leave the existing PMIC, UART and `qca,qca6174` nodes intact.
The direct test uses the `bt_power` rfkill control and `ttyHS0` without
an HCI line discipline. The test needs a writable sysfs mount for rfkill
and a writable RAM-backed /dev for device nodes. Storage stays disabled.

The private initramfs uses the original Go firmware in /lib/firmware.
The table gives the SHA-256 digests of the files observed on one headset.

| File | SHA-256 |
| --- | --- |
| rampatch_tlv_3.2.tlv | `7ae2bb233c6700228143ad3b334dcd60db82584d80669ce3f23ed835528f8741` |
| nvm_tlv_3.2.bin | `007fcae05ea10e7f3758a7045d1dcac4441744245a3e92f612e7589272a1d591` |
| rampatch_tlv_3.0.tlv | `9584672a4e10be572407cb9ca65f3982b7b076f1e03b003fd1d34268a342eee7` |
| nvm_tlv_3.0.bin | `49ff6642e97e1037dfba05ab9616b30710c1d861293aeaa42576fb9a05994f56` |

The helper opens the UART at 115200 baud with RTS/CTS, votes the MSM
clock on, reads the controller product and ROM, and selects only its
matching image. It verifies the patch header, byte counts and TLV
boundaries. The downloaded patch and per-boot settings live in RAM.
The settings discard the firmware template's address and disable sleep
during the diagnostic. An HCI reset, local version, BR/EDR features
and ACL credits test the command path. The clock vote is removed and
the rfkill state checked during cleanup.

The pinned 4.4 tree's `drivers/bluetooth/btqca.c` rejects a correctly
sized image in the default branch of its size test. The diagnostic
loads the transport itself. Enable `CONFIG_BT_HCIUART=y` and
`CONFIG_BT_HCIUART_H4=y` for Linux handoff, leaving the QCA protocol
unselected. The H4 line discipline inherits an initialized controller.

## Stages

* The basic `probe_bt()` path performs the direct controller check.
* Some cold controllers may have no public identity. With
  `PACIFIC_BT_LOCAL=1`, include the same Go’s own six-byte adapter address
  in HCI byte order as private `/bt-host`. This substitutes a RAM copy of
  the transport tag for the duration of the session. The management
  path also checks readback before attaching. No addresses are logged.
* With `PACIFIC_BT_MGMT=1`, the diagnostic first validates the
  controller address without logging it. It then binds a management
  socket, switches the UART to H4, waits for the new index, checks SSP
  and BR/EDR power and detaches. This path does no inquiry.
* `PACIFIC_BT_FAST=1` selects 3 Mbaud. It checks that the ROM still
  answers at the new rate before loading either TLV. At 115200 baud
  the 8N1 payload ceiling is only 11,520 bytes/s. A stream of 78-byte
  reports at 250 Hz would already require 19,500 bytes/s before ACL
  and L2CAP framing.
* Only the separate `--pair` path calls `probe_bt_pair(peer)`. This
  requires the exact six-byte Classic address of the previously
  identified DualSense in HCI byte order. Keep that input and the RAM
  image private. Start rapid blinking with Create + PS near the time
  of the RAM boot. The probe performs up to 30 seconds of inquiry,
  requires an address match, rejects a conflicting Device ID, stops
  inquiry and initiates a non-bonding SSP session. It does not enable
  page scan, write keys or accept arbitrary numeric comparisons.
  A reported connection alone does not prove pairing or HID delivery.
  With `PACIFIC_HID=1` the paired session passes to the HID helper.

## Hardware observations on one EVT

* The ROM reported product 8, build 0x0302 and SoC 0x44. Both 115200
  and 3000000 baud accepted the 13,208-byte patch, revision 0x0164,
  and the 1,960-byte volatile configuration with the real adapter ID.
* A command-credit event carried opcode 0x0000. Treating that event as a
  standard command completion caused the first patch segment to fail.
  At 3 Mbaud the final 86-byte patch transfer produced
  `04 0e 04 01 00 00 00`, a lone `80` and, 83 ms later, the expected
  `04 ff 03 00 04 00`. Tolerate that one byte only during this handoff.
* HCI returned version 7, manufacturer 29, LMP revision 0x025a, BR/EDR,
  LE, SSP and seven ACL credits of 1024 bytes. Linux H4 reported
  settings 0xc1 with Classic, SSP and power enabled. The corrected
  kernel detached and powered down cleanly at 3 Mbaud. HCI readiness
  alone does not prove Sony pairing or input.

## Offline checks

Run the fixtures on the host. Their traffic stays on private socket
pairs. The generated TLVs contain no vendor code. These tests verify
framing, response matching, error and timeout paths, TLV truncation,
address filtering, management events and confirmation handling.

```sh
work=$(mktemp -d)
for test in test-pacific-bt test-pacific-bt-mgmt; do
    cc -std=c11 -Wall -Wextra -Werror -O2 -pthread -fsanitize=address,undefined \
        "$test.c" -o "$work/$test" && "$work/$test"
done
cc -std=c11 -Wall -Wextra -Werror -O2 -pthread -fsanitize=address,undefined \
    -DPACIFIC_BT_LOCAL=1 test-pacific-bt.c -o "$work/local" && "$work/local"
```
