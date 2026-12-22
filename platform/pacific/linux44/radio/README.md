# Passive scans in a Pacific RAM boot

Use this diagnostic once in a private, storage-disabled Pacific 4.4 RAM
boot. It checks the controller and kernel paths without pairing, joining
a network, requesting credentials or contacting a server. It runs outside
Android's private network namespace. It cannot establish whether Android
apps can use either radio.

## Build and test

From this directory, point `CC25` at the NDK
`aarch64-linux-android25-clang` wrapper and use a private output directory.

```sh
work=$(mktemp -d)
./build.sh "$work/scan-radio"
cc -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined \
    test-reports.c -o "$work/test-reports"
"$work/test-reports"
```

The static binary uses the existing [randomness adapter](../lab-random.c)
for kernels without `MADV_WIPEONFORK`. The host tests supply synthetic
information elements and LE advertising reports. They cover case, hidden
and binary names, size boundaries, duplicate observations, malformed
reports, address types and the count limit.

## Private image inputs

Keep the device-specific inputs, boot image and full logs private. Verify
them against the same device and kernel build before image assembly.

* Follow [the Bluetooth RAM diagnostic](../BT-RAM.md) for firmware,
  UART and rfkill. Include the board's own six-byte adapter identity as
  `/bt-host` in HCI order. The scanner uses the 3 Mbaud direct path.
* Preserve the board's `/soc/qcom,pcie@600000` and `/soc/qcom,cnss`
  nodes for WLAN. Keep UFS and persistent storage disabled. Supply a
  signed `/radio.ko` from the same 4.4 QCA kernel build.
  [sign-wlan.py](../sign-wlan.py) prepares this file.
* Use the Go's own `bdwlan30.bin`, `otp30.bin` and `qwlan30.bin` under
  `/vendor/firmware` with `/lib/firmware` pointing there. Include the
  matching `WCNSS_qcom_cfg.ini` under
  `/vendor/firmware/wlan/qca_cld/`.
* Place the literal SSID bytes in root-only `/scan-ssid`. Supply 1–32
  bytes without a line terminator. The scanner reads up to 33 bytes to
  detect overflow and rejects all-zero targets. Embedded NULs count as
  bytes. Capitalization matters.

Run the binary as root in a separate bounded child of the RAM supervisor
with exclusive access to both radios. Leave the independent reboot
watchdog enabled. The executable checks the kernel release and refuses if
`/dev/block/bootdevice` exists. These checks alone cannot guarantee
storage isolation. The binary has a 48-second alarm. It leaves the signed
module loaded until reboot. No radio settings are persisted.

## Interpreting the result

Only a normal exit with status 0 passes. Exit 1 means Bluetooth failed,
2 means WLAN failed and 3 means both failed. Other failures include
missing image inputs, an unsupported environment or an interrupted test.
Decode `waitpid` results with `WIFEXITED` and `WEXITSTATUS`.

Filter for `pacific-scan:` and inspect the return codes before using any
counts. The helper emits aggregate counts only. The driver can write
sensitive information elsewhere in the log.

* An eight-second passive LE scan counts reports and distinct pairs of
  address type and address, capped at 256 pairs. Addresses may rotate.
  This is not a count of unique devices. The scan must receive at least
  one report and stop successfully. The helper then powers down Bluetooth.
* WLAN requests up to two passive scans of `wlan0` with no SSID list.
  Seven seconds after an accepted trigger the helper dumps the kernel
  scan cache. Each BSS contributes at most once per dump, even if both
  beacon and response IEs include the same SSID. An interrupted dump,
  failed trigger or busy radio cannot count as success.
* `BSS` and `target` count all entries and all exact matches in the dump.
  `fresh` requires an age since the current trigger with 30 ms of clock
  tolerance. `targetFresh` counts only those fresh entries with a
  byte-for-byte match. At least one is required. The other fields count
  fresh entries with equal names after ASCII case folding, folded
  substring matches, visible names and entries in the 2.4 and 5 GHz
  bands. These are overlapping diagnostics. The helper restores the
  original interface flags on normal completion.
