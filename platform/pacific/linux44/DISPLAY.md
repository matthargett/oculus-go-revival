# Pacific display and restart checks

These are host checks for the MSM8996 4.4 kernel port. They do not establish panel safety on hardware, working scanout, latency or frame pacing.

## Display

Apply `pacific-panel.patch` then `pacific-panel-power.patch` with the Pacific board and DSI panel device trees. The new controls require `CONFIG_PACIFIC_BOARD=y` and the panel's Oculus duty-cycle properties. The display paths do not need the HTC battery driver.

- BOE's 72 Hz node uses `nt35597` in its path but names an NT57860 panel. The Oculus duty properties select the strobe code independently of this naming difference. DSI0 sends DCS for the two 720 × 2560 halves. The Go's full output is 1440 × 2560.
- The backlight uses DCS page 0x25, registers 0x65–0x67. It times a pulse at the end of the scan. The driver includes blanking rows in the calculation and resends the pulse when the vertical front porch changes. The DT opt-out prevents input-triggered refresh resets. No per-frame draw translation is needed.
- The three original fb0 duty-cycle controls remain decimal values. All writers now enforce the original intended 0–20% limit. The factory ratio is 1000/10000. A 20% duty on JDI at 5126 rows could wrap the old 8-bit width to zero. The new code saturates at 255 instead.
- Both controllers describe TLMM GPIO52. Only DSI0 requests it, once per powered interval. On EVT the reset path also drives PM8994 GPIO11 after GPIO52 and releases it before GPIO52. During bootloader handoff the driver claims pins without re-driving them. The older board lacks this extra gate.

Predicted register bytes at level 4095 and the factory ratio follow. The 60 Hz boot timings and the 60 Hz dynamic timings on BOE differ.

| Panel | Mode | Total rows | 0x65 | 0x66 | 0x67 |
|---|---|---:|---:|---:|---:|
| BOE | 72 | 4183 | 01 | d6 | 68 |
| BOE | 72 → 60 | 5019 | 02 | 34 | 7d |
| BOE | Native 60 | 4740 | 02 | 15 | 76 |
| JDI | 72 | 4272 | 01 | e0 | 6a |
| JDI | 72 → 60 or native 60 | 5126 | 02 | 40 | 80 |

Run `sh test-pacific-panel.sh KERNEL` for the pulse arithmetic and `sh test-pacific-io.sh KERNEL` for mocked DCS and GPIO checks. The arithmetic test covers 516,096 vectors plus boundary cases. The I/O test compiles the actual reset and DCS functions and injects GPIO failures. The compiled arm64 object inlined the pulse calculation with native integer multiply and divide operations. This does not measure cache misses.

## Userspace compatibility

Run `python3 audit-pacific-uapi.py GO_318 KERNEL NDK_TOOLCHAIN/bin/clang`. For the original 3.18 and Marlin 4.4 trees all 107 graphics ioctl encodings examined matched on both Android API 24 arm64 and armv7 targets. These comprise 46 MSMFB, 49 KGSL and 12 ION encodings. Of 163 named structs examined, `mdp_destination_scaler_data` grew from 24 to 40 bytes. Neither board DT advertised `qcom,mdss-has-dest-scaler`. Two reserved-array offsets moved. Matching ioctl numbers are insufficient to confirm runtime behavior.

The Pacific driver recognizes the 3.18 `mdp_layer_buffer.color_type`
at byte 76 of the existing buffer. On this little-endian board it accepts
only 1, 2 or 3 in the reserved 32-bit word. This requires the upper bytes
to be zero. Non-Pacific panels, YUV, shorter unpack formats and other
values retain ordinary blending. The driver clears the selection on
overlay reuse and reprograms the pipe when the channel changes.

Run `sh test-pacific-rgb.sh KERNEL` for unpack patterns, constant alpha,
input rejection and validation cache transitions. This does not change
the shared UAPI or grow the pipe structure. The compositor's actual
use of this feature remains unverified.

## Isolated boot diagnostics

Apply `ramoops-memory-region.patch` then `ramoops-dt-size.patch`. Pixel legacy Android properties keep priority. Go uses the standard `memory-region` phandle and single-cell size fields. The unmodified donor skipped the standard parser after allocating platform data and its size helper expected two cells. Run `sh test-pacific-boot.sh KERNEL` to check parser selection, field widths and warm reset logic with mocked hardware.

Go reserves 1 MiB at 0x9ff00000. Both kernels use five 128 KiB crash records, then console at 0x9ffa0000, ftrace at 0x9ffc0000 and pmsg at 0x9ffe0000. Ftrace signatures include the kernel version. Prefer the prior console when looking for normal reboot markers. Normal restarts do not generate a crash record.

The diagnostic configuration uses `CONFIG_QCOM_PRESERVE_MEM=y` and `CONFIG_QCOM_DLOAD_MODE=n`. Keep the primary and secondary PMIC PON devices, SPMI, PS_HOLD, IMEM restart reason, ramoops and the matching reserved-memory node. The Qualcomm restart routine requests warm reset type 1 on both PMICs and disables secure debug image handling. Successful probes, firmware memory retention and recovery of the console require a live check. A failure before ramoops registration can leave no record.
