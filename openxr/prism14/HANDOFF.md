# Give a due Vulkan warp one turn before the next eye pair

Prism and the presentation worker share one queue. An application
submission immediately ahead of a ready warp can make the warp wait for
a whole stereo scene. A longer fixed offset takes time from every scene.

This experiment hands the queue to an **already due** warp on the first
acquire, while both previous eyes are still available. It is off by
default. Enable it in a Vulkan [grid build](PACING.md) with
`PACIFIC_WARP_HANDOFF=1` in the runtime build environment. It has no
effect on the GLES synchronization path.

* The worker publishes its next monotonic wake time before sleeping.
  It signals completion under the queue mutex after submission.
* Under the same mutex, a producer without a queue reservation can yield
  for up to 2 ms, ending no later than 2.75 ms after the nominal wake.
  The condition wait releases the mutex. It holds no acquired Vulkan eye
  reservation and no producer-wait count. A wake with a different ticket
  ends the wait, even if the worker has already gone back to sleep.
* Never defer a release, second acquire or publication. Preserve fences,
  ownership, command order and the usual shutdown path. This is a bound
  on the requested sleep. Dispatch and reacquiring the mutex can take
  longer. Check `XR_HANDOFF` waits, timeouts and maximum observed delay.
* For comparison keep the scene, panel phase, service priorities, history
  and clock lead fixed. Track missed scans, unseen pairs and pose age,
  plus how often delayed warps follow the producer in the GPU queue.
  A close pair of enqueue timestamps alone cannot prove the cause.

Host test for the wait boundary, spurious wakeups, ticket rollover and
timeout path

```sh
c++ -std=c++17 -Wall -Wextra -Werror -pthread test-handoff.cpp -o "$OUT/test-handoff"
"$OUT/test-handoff"
```
