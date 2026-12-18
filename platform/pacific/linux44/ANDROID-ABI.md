# Android kernel interfaces in RAM

An enabled kernel option does not prove that a userspace process can use
it. Run a short root worker with no Android services, persistent storage
or peripheral firmware. Follow [LAB.md](LAB.md) for boot and recovery.
Keep both boot partitions unchanged.

```sh
python3 -B lab.py "$OUT" "$TREE" "$CC25" "$BACKUP" "$PRIVATE/abi.img" \
    --no-display --android-abi
```

Filter the previous boot console for `pacific-lab: android`. On the tested
Pacific EVT the three distinct Binder devices each reported protocol 8
and accepted a read-only transaction mapping. Both ashmem and memfd
shared a word between mappings. The kernel created a temporary BPF array,
accepted a value and returned that value. Each operation returned zero.
No BPF programs were loaded. The maps and descriptors die with the worker.

The loop and device mapper control entries existed. The memory PSI file
was absent, so check the chosen low-memory daemon's fallback before using
it. These observations are informational. This test exercises no actual
Binder transactions, service managers, BPF network programs, APEX mounts,
SELinux application domains or Android framework code.

For the first Android userspace boot, use a separate test root with
disposable data, Pacific early init and the donor's legacy Android
adaptations. Preserve the original Go data and boot slots. Check service
registration and networking under that exact build, then verify composer,
input, audio and codecs before testing an OpenXR runtime.
