## Can a single buffer latch before its fence signals?

`latch_policy.py` runs offline against the same archive directories and
`--inputs` as `fence.py`. For older complete unfiltered traces with no
window history, use `python3 -B latch_policy.py --trace trace2`.
Keep the captures private. For streamed traces preserve the following
SurfaceFlinger marker prefixes in addition to the deadline inputs.

```text
shouldLatchUnsignaled:
isSimpleBufferUpdate:
fence unsignaled
hasPendingBuffer
NotReadyBarrier
DeleteStaleBuffer
frameIsEarly
!isVsyncValid
not current desiredPresentTime:
```

The older filtered runs discarded these markers. Empty counters do not
establish whether a policy was enabled. Record both startup properties
and check the exact donor's source. On the
[Android 14 QPR1 branch](https://android.googlesource.com/platform/frameworks/native/+/refs/tags/android-14.0.0_r25/services/surfaceflinger/SurfaceFlinger.cpp#494)
an unset `debug.sf.auto_latch_unsignaled` defaults to true and
`debug.sf.latch_unsignaled` defaults to false.

* A candidate is a transaction SurfaceFlinger considered for speculative
  latch. A separate global veto can still prevent that decision. A named
  fence rejection includes the immediately preceding reason from the
  same leader when available. Counters distinguish markers from commits.
* Backpressure means another buffer was already selected for this layer.
  It occurs before the fence check. The successor breakdown relates
  a displayed post to its numerically next producer ID in such a commit.
  The marker does not contain a post ID, so a ready successor alone
  cannot prove which buffer was blocked or predict a safe latency saving.
* Gaps use adjacent exact displayed matches. Intervening decisions name
  the layer and belong to the last intervening commit. A candidate
  marker cannot identify a specific post. The native latch and acquire
  timestamps independently show whether a displayed buffer was latched
  before it became ready. A zero count does not mean the policy was off.
* Compare `ready_minus_latch_group_ms` with the reason for this commit.
  A negative value is possible if the acquire fence became ready after
  the rejection but before latchBuffers entry. For one skipped scan,
  one intervening commit and consecutive native post IDs, the estimate
  `estimated_slot_minus_ready_ms` uses the preceding presentation plus
  one measured scan. A negative estimate places fence readiness after
  that target. A positive value cannot prove the hardware would have
  presented the image in time.
