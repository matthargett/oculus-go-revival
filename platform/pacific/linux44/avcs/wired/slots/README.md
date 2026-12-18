# Propagate WCD9335 SLIMbus allocation failures

The pinned 4.4 WCD9335 codec allocates its RX and TX arrays in one
device-managed block. The generic SLIMbus initializer calls `kfree`
on a failed array, even when it is the TX slice inside that block.
Partial channel reservations can also survive an error. The initializer
can then report success and the codec and machine ignore its return.

The optional [patch](pacific-wcd9335.patch) handles Pacific WCD9335
reservations separately. It validates the board's complete RX and TX
map, counts each acquired handle, unwinds on the first error and leaves
memory ownership with devres. It rejects another map while references
are held. Codec teardown releases handles before dropping the array
pointers. The codec propagates setup errors before linking the MAD port
and the Pacific machine returns failure before AFE configuration.

The full 13 RX and 16 TX entries reflect the driver's channel table.
Reservation creates no capture stream. The [headphone candidate](../README.md)
allows only the RX2/RX3 pair in its PCM parameter callback.

## Offline checks

Use the existing Pacific 4.4 built-in kernel, trusted Kbuild output,
NDK and fresh private destination described in the [AVCS lab](../../README.md).
Run from this directory.

```sh
python3 -B test.py "$TREE"
python3 -B build.py "$OUT" "$TREE" "$CC25" "$DEST/slots"
```

The host test applies the patch to temporary copies and compiles the
actual MFD and codec callbacks with simulated bus operations. It passed
58 independent port and channel acquisition failures, all 29 single-slot
changes, missing inputs, repeated setup, both MAD variants and duplicate
teardown. It checks the returned error and reference counts, and aborts
on attempted manual freeing of codec memory.

The object build uses Clang VFS overlays, Kbuild flags, genksyms and
`ld.lld -r`. All three unmodified rebuilds matched their original objects
byte for byte. All 26 exported symbol CRCs matched after the patch.
The only added undefined symbol was the existing built-in
`wcd9xxx_deinit_slimslave`. No kernel, module or boot image is produced.

This tests allocation and rollback before use. A live SLIMbus, active
stream teardown, deallocation errors and subsystem restarts remain
untested. The donor machine's analog and lineout setup occurs earlier
than channel mapping. This change cannot make that machine safe to run.
