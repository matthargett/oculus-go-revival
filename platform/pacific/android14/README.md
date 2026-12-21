# Keep a redundant auto-refresh write eligible for AutoSingleLayer

This is an experimental source patch for the legacy Layer path in
[Android 14 QPR1](https://android.googlesource.com/platform/frameworks/native/+/refs/tags/android-14.0.0_r25/services/surfaceflinger/Layer.cpp#3678).
It cannot change an installed SurfaceFlinger by itself.

In the Go guest, a late Vulkan image repeatedly produced a
`has denied flags 0x100000000000` marker followed by a rejection for
the same layer. That mask is
[eAutoRefreshChanged](https://android.googlesource.com/platform/frameworks/native/+/refs/tags/android-14.0.0_r25/libs/gui/include/gui/LayerState.h#211).
[BLAST](https://android.googlesource.com/platform/frameworks/native/+/refs/tags/android-14.0.0_r25/libs/gui/BLASTBufferQueue.cpp#614)
submits this field with each buffer. The mask says that the transaction
supplied the field. It does not say whether the value changed.

AOSP tracks this interaction as [bug 331513837](https://android.googlesource.com/platform/frameworks/native/+/58bca588b79f339a2ae26f4348b88ac93084e038/services/surfaceflinger/surfaceflinger_flags_new.aconfig#93).

Allow a supplied false value past the initial flag test only if the
layer already has auto-refresh off. Retain the veto for both transitions
and continued auto-refresh. Preserve other flags, geometry checks,
transaction order, barriers, competing updates and all fences. This is
a conservative adaptation of the newer
[front-end classifier](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/android17-qpr2-release/services/surfaceflinger/FrontEnd/RequestedLayerState.cpp#720).
Leave forced unsignaled latching disabled.

## Check on a host

Point NATIVE at a clean frameworks/native checkout for android-14.0.0_r25.
Run from this directory. The script patches only a temporary copy. It
extracts the initial flag gate and the actual flag values and compiles
a small C++17 test. It covers all combinations of the eight remaining
veto flags, presence of buffer and auto-refresh, and both boolean values.

```sh
git -C "$NATIVE" apply --check "$PWD/auto-refresh-off.patch"
python3 -B check_refresh.py "$NATIVE"
```

The check ends before the position test. It does not exercise the
rest of SurfaceFlinger. Check the precise donor revision and active
front end before rebuilding. Apply the patch to a disposable tree only.
Test the platform's surfaceflinger unit tests and a matching guest build.
Do not mix a standalone framework binary with a different platform ABI.

## Measured on a Go

The [follow-up RAM tests](../../../docs/pacific-response.md) ran an equivalent
change in the guest's exact ARM64 executable. In two timed traces on this
path, 50 of 50 eligible transactions latched before their acquire fences
signalled. Missing display periods fell from 17 / 9,989 to 7 / 9,981 across
the two matched workload windows. All 14 modified windows together showed
519 target candidates, all latched, 482 confirmed before readiness. The
remaining candidates may already have been ready at latch time. These results
do not establish that an arbitrary platform build can use this optimization.

## Hardware acceptance

Verify the old and supplied auto-refresh values, other flags and actual
transaction decisions. A successful classification is only a candidate.
Compare against stock at the same clock phase. Check earlier ready
alternatives, acquire fence signaling, hardware composer stalls,
presentation gaps, old poses and input response. Include app switches,
system dialogs, resizing, true auto-refresh and deliberately late frames.
Keep the previous complete frame available. A fence can miss even the
next display refresh. A missed latch cannot be counted as recovered
unless the corresponding image actually appears on time.
