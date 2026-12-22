# Pacific compositor affinity trial

On this four-core RAM guest the two CPU clusters scale independently.
A compositor thread joining a slow cluster has little time to wait
for a clock transition before the next scan.

For a controlled comparison, enable `PACIFIC_WARP_CPUS=1` in the
[service build](build.sh) for the treatment only. Keep the same
[stage tracing](STAGES.md), scene and thermal policy for both arms.
There is no fixed CPU or GPU clock. The modified service requests
CPUs 0 and 1 for the Monado multi-client render loop only. This is
a hard affinity mask for the thread during active sessions. Threads
created by the loop while active could inherit the mask.

Require an initial mask of exactly 0–3. On stop or exit, restore the
previous mask only if it still matches the experiment. Leave a
pre-existing subset or external change alone. Check the service
log for verification or failure and use the Z record endpoints to
confirm actual compositor placement.

```sh
cc -std=c11 -Wall -Wextra -Werror test_warp_cpus.c -o /tmp/test_warp_cpus
/tmp/test_warp_cpus
```

The host test mocks the affinity calls. It checks refusal of a subset,
permission failure, session entry and restoration, and preservation
of an intervening change.

## Two-minute on-device comparison

The mode 6, 72 Hz DirectAHB transport trial kept the same stage trace
and GPU deadline policy. Only the service's loop placement changed.
The client library was byte-identical. All recorded endpoints on the
pinned run were CPUs 0 or 1. A thermal limit was never sampled on either
arm. Temperatures below are TSENS sensor readings, not battery readings.

| Metric | 284 unrestricted | 286 CPUs 0–1 |
|---|---:|---:|
| Covered display time, s | 119.906 | 119.822 |
| Missing scans | 59 | 40 |
| Unpresented warps / skipped slots | 57 / 2 | 34 / 6 |
| Actual presents / fresh sources per s | 71.43 / 69.89 | 71.59 / 69.84 |
| Pose to present median / p95, ms | 21.510 / 21.592 | 21.511 / 21.591 |
| First-delayed pose to submit median, ms | 4.137 | 1.314 |
| Temperature median / peak, °C | 64.7 / 66.9 | 61.1 / 62.4 |

With the [first-delay grouping](STAGES.md), pose-to-submit cases fell
from 35 to 5. Scheduled wake to pose grew from 2 to 7 and submit to
acquire less GPU duration from 10 to 19. Ready cases fell from 11 to 9.
Three of the 19 residuals spent 2.260–4.346 ms inside the host submission
bracket. Sixteen retained a 2.088–7.216 ms lower bound after subtracting
both the host bracket and the GPU timestamps. Fifteen of those sixteen
overlapped the client producer at submission. Check KGSL context order
and hardware start times before treating these as GPU queue stalls.

The affinity trial eliminated the cold-cluster placement seen in 284.
The original, less instrumented trial 280 also missed 40 scans. Fresh
source rate did not improve here, and one comparison does not isolate
temperature or scheduling variation. Keep the option experimental.

Run 286 had 8,618 active W rows. Five absent W IDs are excluded by
the adjacent-poll checks. One ordinary displayed ID, 7376, lacked its Z
companion in the same missing log burst as the four-frame-delayed W
7372. Its W row and SF history establish that it displayed normally.
No stage values were imputed. To reproduce these results use

```sh
python3 -B stages.py LOG TIMELINE --pulse PULSE --allow-missing-shown
python3 -B missed.py LOG TIMELINE
```

The analyzer lists skipped companions in `missing_shown_stages` and
removes them from CPU and stage distributions. It still rejects any
missing companion on a drop, a long-interval endpoint, or an unknown
presentation. Without the flag every companion is required.
