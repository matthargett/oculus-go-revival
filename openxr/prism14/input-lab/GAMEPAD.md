# Native gamepad D-pad dispatch

A key can reach the native queue twice. The default
[NDK native app glue](https://android.googlesource.com/platform/ndk/+/refs/heads/main/sources/android/native_app_glue/android_native_app_glue.c)
calls AInputQueue_preDispatchEvent before onInputEvent. Android's
[ViewRootImpl](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android14-release/core/java/android/view/ViewRootImpl.java)
has native stages before and after the input method. When pre-dispatch
takes ownership,
[InputQueue](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android14-release/core/jni/android_view_InputQueue.cpp)
finishes that delivery as unhandled. The next native poll after the
framework round trip can be a frame later in a paced game.

## Integration

The optional [gamepad helper](gamepad-input.h) is for native apps which
explicitly own D-pad gameplay input. Include it after
android_native_app_glue.h. The callback must consume only actions the
focused game actually handles and return false without side effects for
all other events. Disable consumption in text entry, overlays and menus
which depend on ordinary IME or focus navigation.

```cpp
android->inputPollSource.process=[](android_app* app,android_poll_source*){
    auto* game=static_cast<Game*>(app->userData);
    gamepad_input::dispatch(app,[game](AInputEvent* event){
        return game->inFocusedGameplay() && game->acceptDpad(event);
    });
};
```

Installation occurs in android_main on the looper thread. The app still
processes all ordinary lifecycle commands and framework input. The
helper considers only GAMEPAD-source direction keys while resumed. It
finishes accepted events exactly once. When pre-dispatch takes an
unaccepted event the helper never touches it again. Do not retain event
pointers or replace the input queue inside an acceptance callback.
Games with held input should clear that state when losing focus.

Check the queue again after acquiring both eye images, before writing
the shared frame constants. This samples one input state for both eyes.
Do not replace the lifecycle poll loop or issue separate mid-pair polls.
The extra input-only check may still encounter a Back or Mode event.
Complete the open stereo frame and perform shutdown in the outer
lifecycle loop. The stock client has no gameplay D-pad binding. The
probe's ceramic accent is a test-only action.

## Reproduction

Use the [gamepad RAM lab](SCENE-INPUT.md) with
`PRISM_INPUT_PATH=predispatch python3 -B probe-build.py /tmp/route.apk`.
Both paths include the post-acquisition poll. Four-key blocks alternate
between native glue pre-dispatch and directly accepted gamepad directions.
The first queue contact is logged by matching the original key-down
timestamp. The timing summaries are conditional on actual dispatch
matching the intended policy. The view timings measure the CPU interval
between the call to xrLocateViews and the final input sample. They cannot
measure sensor time or the compositor's final head pose.

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Werror test-gamepad.cpp -o /tmp/test-gamepad
/tmp/test-gamepad
python3 -B test_route.py
python3 -B route.py RUN_DIRECTORY ref --csv route-ref.csv
python3 -B route.py RUN_DIRECTORY boost --csv route-boost.csv
```

The baseline is a controlled simulation of the NDK input loop with
additional measurement timestamps. Timing belongs to the test image,
scene, gamepad source and scheduler configuration used for each window.
Never subtract these measurements from a radio delay, nor equate them
to a photodiode result.

## Android 14 Go result

Run 216 used the same client in two 72 Hz windows, with ordinary and
selectively delayed head sampling. Each figure is the median / p95 in
ms from the Linux write until the first layer present containing the
marked stereo pair. All 192 inputs matched a Linux write and both
native and SurfaceFlinger timing records.

| Head sample | Ordinary pre-dispatch | Owned directions |
| --- | ---: | ---: |
| Regular | 89.54 / 108.36 | 60.98 / 73.86 |
| Selectively delayed | 90.27 / 99.09 | 58.65 / 73.31 |

In the first window, first native contact to game callback p95 fell
from 29.252 ms to 0.004 ms. Callback to scene sample median fell from
25.725 ms to 0.049 ms. This is input for a game action, separate from
the head orientation sampled again by the warp worker.

Add `--require-window` to verify all 96 Linux inputs, alternating
policies and display joins in each window. If the second file starts
with frame history left over from the stopped app, add `--last-launch`.
It accepts exactly one launch marker and refuses to discard an earlier
input. In run 216 this excluded 548 lines before the second launch.
