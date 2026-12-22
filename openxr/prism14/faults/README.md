# Find per-frame Vulkan minor faults

A process-wide total combines ART, runtime and render work. For the
temporary Go guest, the Vulkan client and compositor can sample their
own thread counters at native API boundaries. Keep the session private.
The diagnostic does not collect addresses or contents.

In the [private build](../README.md), set the same options as the
comparison build. Require the Vulkan warp path, disable GPU timers,
warp readback and command replay. Test and build in the staging copy.

```sh
export PACIFIC_WARP=1 USE_IMU=1 USE_VK=1 PACIFIC_VK_FAULTS=1
export XR_GPU=0 XR_PERF=0 PACIFIC_WARP_AUDIT=0
unset PACIFIC_VK_REPLAY
python3 -B faults/test_phase.py
c++ -std=c++17 -Wall -Wextra -Werror faults/test-phase.cpp -o /tmp/phase-test
/tmp/phase-test
./build.sh
./clients.sh
./default-runtime.sh
./verify.sh
```

XR_FAULT rows identify scene draws or warp submissions. Each complete
window follows 24 warmups, spans 64 iterations and uses RUSAGE_THREAD.
All phase fields and outside count minor faults. The maj field counts
major faults. Divide a phase by 64 to get faults per scene or warp.
Only use valid=1. The counters include work between marks. For example,
draw includes every pass, bind includes pipeline setup and push may
include descriptor binding. Outside includes logs and other work before
the next iteration. A minor fault need not represent a new allocation,
a storage access, a GPU page fault or a shader register spill.

A syscall at every mark changes CPU scheduling. Verify the result in a
separate run with PACIFIC_VK_FAULTS=0, using process counters and layer
timestamps. Do not use these instrumented runs for a performance claim.

## Check a suspected allocation site

See the [Go measurements and symbol matching steps](findings.md). Use
the matching driver and libc before interpreting the defaults. Obtain a
private log with frame history enabled and counters with optional app
fault sites. The analysis expects one Vulkan session and the Go test
thread names. An empty series gives no evidence of per-frame behavior.

```sh
python3 -B test_attribution.py
python3 -B attribution.py "$PRIVATE/counters" "$PRIVATE/vulkan.log"
```
