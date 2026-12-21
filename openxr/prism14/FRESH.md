# Test a later gyro sample on a fresh pair

This opt-in experiment targets the 72 Hz Pacific panel and 36 Hz
single-queue Vulkan client. It leaves the producer grid, repeat wakeup
and warp ticket times unchanged. It does not change the render resolution.
It requires the [gyro timestamp probe](PACKET.md).

The baseline often queues the first warp of a newly published pair
behind scene rendering. The next repeat usually has no such wait.
Moving both clocks later can make a late latch more likely for every
frame. Instead, take the first pose slightly later on the opposite scan
from the producer, only when the following conditions hold.

* The worker is on its first attempt and less than 1 ms late.
* Its current pair immediately follows the last posted source. It was
  published 8–13 ms before the target and both eyes remain available.
* There is no queue owner or producer waiting.

Sleep until 1.25 ms past the target using a monotonic absolute deadline.
Release the mutex for the sleep. Check shutdown, the latest pair and
queue ownership again before composing. Never change submitted uniforms.
A busy retry uses the normal path. The deadline bounds the requested
sleep. The scheduler or lock can still delay return. This trades one
additional wake on eligible posts for a potentially newer gyro sample.
The runtime allocates no additional render targets or buffers for it.

Add `PACIFIC_WARP_SLACK=1` to the anchored 3500 µs handoff build with
`PACIFIC_WARP_PACKET=1`. Leave both off for normal use. The periodic
`XR_SLACK attempts` count measures how often the timer was requested.
Build and run the eligibility checks on the host with

```sh
c++ -std=c++17 -Wall -Wextra -Werror test-slack.cpp -o "$OUT/test-slack"
"$OUT/test-slack"
```

Compare sensor-to-present time separately on fresh and repeated source
pairs. Also measure missed layer periods, p95 pose age, held samples
and displayed source rate. Fewer frames can bias a median downward.
Use multiple launch orders before choosing a default.
