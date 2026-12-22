# Keep a visible immersive session running

The Android XR host activity can cover the tab that supplies its WebXR
frames. In [Chromium at our pin][feature], Android's stop-in-background
feature is on by default. The [page scheduler][timer] can freeze a
hidden, silent page after one minute. A separate renderer-backgrounding
or timer-throttling override does not disable that policy. Blink posts
the [immersive frame callback][frame] to an internal media queue.

During Go RAM boot 273, delivery stopped roughly a minute after XR entry.
The document was hidden. OpenXR was still polling and Monado kept
warping. A 32 s delay before release ended with manual cancellation.
This timing suggests a freeze. No freeze event was captured on that
run, so do not infer causality from the duration alone.

This source experiment holds a scoped scheduler token only while an
immersive session is visible. It preserves the document's true visibility
and explicit freezes. Release on blur, hide, shutdown or disposal
restores the usual background grace period. The scheduler is referenced
weakly. No permanent launch flag or simulated audio is necessary.

## Validate locally

Use pristine Chromium b8b3d567f935b5119cf60ac377e3b9cfcc8bc657.
From this directory run

```sh
python3 -B test_foreground.py "$SRC"
git -C "$SRC" apply --check "$PWD/foreground.patch"
```

The script checks the source digests and applies the patch in a temporary
directory. It compiles isolated edited methods with test doubles. We
also checked applying missing-image.patch, foreground.patch and the
prepared view-instancing Chromium patch together. Run each source check
against the pristine inputs first, since the XR patches touch a common
file.

The full browser and the Blink scheduler tests in this patch have not
been built. On an Android build compare an ordinary hidden tab, inline
XR and visible immersive XR beyond 60 seconds. Exercise blur, session
end, context teardown and explicit page freezing. Check that only the
visible immersive session escapes automatic freezing. Record document
freeze and resume events, XR visibility and GPU queue progress with
the [minute harness](../samples/GPU-PASSES.md). The guest-only
`--disable-features=stop-in-background` comparison affects every tab
in that process and is unsuitable as a shipping fix.

[feature]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/common/features.cc#L2194
[timer]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/platform/scheduler/main_thread/page_scheduler_impl.cc
[frame]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_frame_provider.cc#L582-L590
