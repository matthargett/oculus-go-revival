# Reclaim duplicate loop-cache pages in the activity guest

The lab holds its compressed image in sealed RAM for the entire boot.
Reading from the outer loop device can also leave hundreds of MiB of clean
blocks in memory. Reclaim during the first stereo surface allocation
can block the requesting task.

Use `--trim-loop-cache` with `--activities`. Send the first framework shell
request after the system starts. The guest issues one DONTNEED advisory on
the verified outer read-only loop descriptor, closes it, then runs the
request. The check requires the same sealed backing inode, device, size,
read-only mount and automatic loop cleanup. It excludes nested APEX images,
regular files and physical storage. No system-wide cache flush occurs.

Read `loop0 fadvise=` in the first request log. Zero means the kernel
accepted the advisory. Missing or mismatched identity gives -1. Other
values report errors. Check Buffers and MemFree on either side, then
measure launch time and direct reclaim through the handoff. Reclaimable
pages already contribute to MemAvailable. Evicting clean pages can incur
more read work later.
