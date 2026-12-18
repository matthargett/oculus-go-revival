# Start the Pacific audio DSP in a RAM boot

This checks signed firmware loading and the lifetime of one subsystem
reference. The ASoC sound card stays disabled. The low-level codec bus
can probe when the audio DSP comes online. There are no mixer writes or
PCM streams. Do this off-head, with no headphones connected.

Use [LAB.md](LAB.md) for build and recovery. Set `FW` to the Go's private
`system/vendor/firmware` directory. The builder checks the pinned hashes
of the MDT and seven file-backed ELF segments. The kernel zero-fills the
other two loads. Keep the extracted inputs, image and full log private.

```sh
python3 -B test-adsp.py "$OUT"
python3 -B lab.py "$OUT" "$TREE" "$CC25" "$BACKUP" "$PRIVATE/adsp.img" \
    --no-display --adsp "$FW"
```

Verify the unlocked target and both boot hashes. Temporarily boot with
`fastboot -s "$SERIAL" boot "$PRIVATE/adsp.img"`. After the automatic
return to Android compare both hashes and inspect the previous console
for `pacific-lab: adsp`, `qcom,lpass`, `SSCTL` and `wcd9335`.

On the pinned 4.4 kernel, the initial public subsystem state can read
`OFFLINING`. It is the zero enum value in `subsystem_restart.c`, present
on this unit even before the first client. Recheck it on this fresh RAM
boot. Do not generalize that observation to a running phone or headset.
Use the boot loader sysfs control once, poll the public state, require
20 consecutive online checks and zero crashes, then release only a
reference requested by the test. Expect `released=OFFLINE` and `rc=0`
when this is the only client.

The EVT run reached the ready interrupt and SSCTL service. SLIMbus
identified the WCD9335 v2.0. The log also reported WSA881x address errors,
MHI registration failures and a GLINK loopback error during teardown.
Check the actual board routes and dependencies before enabling a sound
card. A running DSP cannot establish APR audio routing, PCM continuity,
channel mapping, speaker protection or audible playback.
