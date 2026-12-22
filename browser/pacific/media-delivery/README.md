# Experimental Android XR MediaStream delivery patch

**Source experiment only.** The ChromePublic APK is unchanged. This patch
has not been built as Chromium, installed on a headset or verified with the
Android Blink test runner.

## Reproduced failure

During RAM run 265, showing XrHostActivity hid the browser task. The
unmodified Android browser's stream endpoint kept accepting Sloths pictures
(228 delivered to the page). The video element stopped at 46 frames, only
one earlier than the server's 47th picture at 5.395 s. There were 417 XR
callbacks and zero new video callbacks while the layer was active. Changing
the browser background-media switches did not prevent this. In run 266
with focus emulation the stereo and mono Sloths controls counted 25 and
41 video callbacks in their active windows. That comparison also changed
transport size and audio routing. It supports further testing, without
isolating visibility as the only changed variable or proving scanout.

For [Chromium snapshot 1779132](../README.md), Android's
[WebMediaPlayerMS hidden-page path][hidden] suspends its frame deliverer
unless video is in picture-in-picture. The [Android receive path][drop]
then drops frames before they reach the compositor even if audio continues.
[XRMediaDrawingContext][xr] reads the current player frame and can thus copy
a stale picture. Separately, the ordinary MediaStream compositor marks
frames rendered via [PutCurrentFrame][put], while the [XR getter][get]
only retrieves the frame. [Replacement accounting][counter] can label
those source frames dropped. Do not infer headset display rate from that
counter, or from requestVideoFrameCallback alone.

## Proposed change

Allow Android delivery only for the matching player while a visible
immersive session uses an active media layer from the same execution context.
Register when the layer actually receives an XR drawing target. Track layers
independently so two references to the same player cannot prematurely
release each other. Weak player pointers permit source replacement. Release
on removal from the applied layer list, XR visibility loss or session
shutdown. Frame closure still forces suspension. No request for page focus,
unmuting, permission changes or autoplay is added. Ordinary hidden pages
and inactive or inline layers receive no delivery exemption.

## Verification

Use a checkout of `b8b3d567f935b5119cf60ac377e3b9cfcc8bc657` as the
argument. Only the seven pinned files are read. Python 3, Git and a C++20
compiler are required.

```sh
python3 -B test.py /path/to/chromium/src
```

The host check applies the patch to a temporary copy, verifies lifecycle
call sites and runs selected patched C++ methods against test doubles. It
covers inactive layers, repeated and shared consumers, source replacement,
expired weak references, hidden sessions, frame closure and teardown. It
cannot exercise the Blink scheduler, Oilpan ownership, GPU copies or Android
audio. The patch also adds an Android `WebMediaPlayerMSTest` case to run
alongside `HiddenPlayerTests` in a normal Chromium Android test build.

Before proposing upstream, repeat on a rebuilt browser with focus emulation
off. Require the source page to remain hidden while the session is visible,
actual advancing images sampled from each eye, no delivery to a second
hidden tab, and suspension after replacing or removing the final layer, XR
visibility loss, navigating away, or ending the session. Check audio both
muted and unmuted. Also test a video source changed during presentation.
Layer removal here means the applied render state. The pinned revision's
unimplemented `XRCompositionLayer::destroy()` needs a separate fix.

[hidden]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms.cc#L1228-L1259
[drop]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms.cc#L186-L193
[xr]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_media_drawing_context.cc#L91-L100
[put]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms_compositor.cc#L733-L753
[get]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms.cc#L1176-L1181
[counter]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/mediastream/web_media_player_ms_compositor.cc#L1178-L1182
