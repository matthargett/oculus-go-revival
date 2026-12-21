# Check the gyro clock used by a warp

Build a private runtime with `USE_IMU=1 PACIFIC_WARP=1 PACIFIC_FRAME_HISTORY=1 PACIFIC_WARP_PACKET=1`.
Keep all PacificXR log lines. Pass the app log and the overlapping layer
timeline from one launch to `python3 -B packet.py LOG TIMELINE`.
Both files may be gzip-compressed. The probe is off by default.

The sample timestamp records when the worker returned from reading the
pose. A fresh packet can have been reused. The probe snapshots its gyro
timestamp under the same mutex as the orientation. A held pose gets a zero
timestamp. Each XR_PACKET line contains six triples of native ID, sample
and gyro timestamp. Batching happens after posting outside the queue
lock. It preserves the XR_HISTORY format and its six-post delay. The
final incomplete packet group has no history rows. The additional
logging can still perturb results.

The decoder matches layer frames to exact acquire-ready timestamps and
requires a matching gyro triple by native ID and sample timestamp. Native
presentation markers that remain pending use the matched layer time.
`confirmed` counts explicit native presentation matches. Fresh and repeat
groups require adjacent post IDs. Held poses are counted and excluded
from timing. Repeated gyro timestamps on consecutive displayed post
IDs count as reuse. Each timing triplet gives median, p95 and maximum
in milliseconds. Gyro-to-present includes sensor delivery and pose
lookup. It ends at the display timestamp and excludes optical scanout
and panel response. Do not add percentiles.

Run `python3 -B -m unittest test_packet test_history` on the host.
