# One reference transform per projection

Add `PACIFIC_PROJECTION=1` to the service build. A projection's views
share a reference space, head device and display timestamp. Looking
up the same transform twice incurs a second blocking service call and
can return a different estimate between eyes.

Reuse the first valid relation for that projection only. Each view
still supplies its own pose and FOV. VIEW layers need no lookup.
Another layer or frame starts with a fresh transform. An invalid or
failed lookup preserves the existing skip behavior.

Run `MONADO=/path/to/monado python3 test_projection.py` to check the
patched helper with a counting tracker and scalar poses. Check stereo
output separately on device. Measure client E calls alongside actual
presentation fences when comparing performance.
