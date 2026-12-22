# Recover from repeated compositor overruns

Build with `PACIFIC_RECOVERY=1` alongside the comparison's existing
flags. This enables the phase and bounded handoff path. No tracking,
wait or synchronization checks are removed.

On boot 263 the active Everest media window showed 118 one-layer GPU
timestamps at a median 14.480 ms and 111 two-layer ones at 15.567 ms.
The period was about 13.904 ms. The next pose lookup followed the prior
work's completion by 11.702 and 9.529 ms respectively at the median.
Being over half a millisecond late caused an entire slot to be skipped.

After three consecutive active, successful, timewarped frames with a
valid phase lock, GPU time at least one period and total work more
than 0.5 ms late but under two periods, request the window's actual
72 Hz cadence via Android's seamless-only frame rate API. A successful
vote does not establish a GPU speed or even a display mode change.
The runtime never requests a GPU clock or changes any power limit.

If the next wake is 0.5 ms to three quarters of a scan late, start
one new warp immediately. The prior frame must already be complete.
After 16 consecutive recoveries wait at least 48 completed frames
before another burst. If GPU load subsides, resume normal pacing.
Exclude startup, empty, missing timestamp and stale phase intervals
when attributing any change.

`PacificM U` gives frame ID, GPU duration, total work duration and
window vote result. `PacificM D` gives frame ID, actual requested wake
and nominal trailing sleep avoided. Durations are nanoseconds.
Compare adjacent presentation fences, phase errors, pose age, client
source changes and actual device clocks.

To exercise the patched timing policy on the host from this directory:

```sh
d=$(mktemp -d)
mkdir -p "$d/src/xrt/compositor/main"
cp pacific_phase.h "$d/src/xrt/compositor/main/"
patch_file=$PWD/recovery.patch
(cd "$d" && git apply --unidiff-zero --include=src/xrt/compositor/main/pacific_phase.h "$patch_file")
cc -std=c11 -Wall -Wextra -Werror -I"$d/src/xrt/compositor/main" test_recovery.c -o "$d/test"
"$d/test"
```
