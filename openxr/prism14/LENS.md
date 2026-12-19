# Rotational reprojection on Pacific

These switches are for the three Prism Activities in the short-lived Android 14 guest. The default runtime keeps its flat presentation path. Build from a **private** copy using the normal [host setup](README.md#host-build) and an IMU-enabled guest. Use the same owner's Go for both sensor and display calibration.

```sh
export USE_IMU=1 USE_VK=1 PACIFIC_WARP=1 XR_PERF=0
# Set PACIFIC_MESH to the owner's local v6 optical calibration.
# PACIFIC_OPTICS_DIR can point to the directory containing optics.py and check.py
# when using the Linux 4.4 components from another checkout.
./build.sh
./default-runtime.sh
c++ -std=c++17 -O2 test-loss.cpp -o build/test-loss
build/test-loss
```

Use the default-provider APK for a new guest. Install the normal Khronos loader clients and broker. The diagnostic display must be in its 72 Hz mode. For the scaled clients start with 576×648 scene and lighting targets, separate 1280×1440 eye outputs, one sample and the uniform resolve. Capture a quiet window before moving the headset. Test slow yaw in both directions, then pitch and roll, looking for a fixed horizon and consistent parallax. No application requests room boundaries or tracked translation.

## What runs on each thread

The app submits a stereo pair and its actual projection poses in stage coordinates. The runtime schedules a new scene every 27.78 ms and keeps the most recent pair in a single slot. A separate worker takes another IMU reading before each presentation, including repeated pairs. It rotates the lens rays into the coordinates of the rendered view. Both eyes use one sample. There is no translation estimate, depth reprojection, scanline prediction or motion extrapolation. Black slivers can appear when a turn takes a ray outside the submitted 90° view.

* GLES and Dawn use a second shared EGL context. Producer fences order the eye draws before sampling. Consumer fences protect images as the client reuses them. The worker releases its mutex before swapping buffers.
* Vulkan uses the same queue as Prism. Prism submits from a single application thread between eye acquisition and release. The worker defers queue access during that interval and waits for any preceding compositor read on image reuse. This contract is specific to these clients. Other Vulkan applications can submit work outside the interval and must not use this diagnostic build.
* Shutdown joins the worker before destroying the window or eye textures. The blocking teardown waits stay outside the frame loop. The timed synchronous runtime is a separate build.

A missing or stale sample clears orientation tracking. The runtime holds the last valid orientation. If the launch intent sets `org.gorevival.xr14.FADE_ON_LOSS`, 150 ms of continuous loss starts a 200 ms fade to black. Valid samples restore the image. No position tracking or STAGE bounds are advertised. The app never needs access to the sensor devices.

## What to measure

Use `XR_CLIENT` for successful app submissions. In `XR_WARP`, `posts` counts completed present calls, `repeated` counts reused pairs, `tracked` counts fresh late samples and `peak_deg` measures the largest render-to-late angular difference. Ignore the first window, which includes graphics initialization. A post does not guarantee a scanout. Sample the focused layer with `dumpsys SurfaceFlinger --latency`, discarding pending and zero timestamps. Compare the intervals between consecutive actual presentation timestamps against 13.89 ms. A static capture cannot establish head movement response, physical lens alignment or motion-to-photon latency.

## Pacific optical mapping

Use the headset owner's Pacific v6 calibration. The runtime embeds derived RGB tangents. Keep generated headers, test executables compiled with them, binaries, and APKs private.

```sh
python3 -B lens.py "$PACIFIC_MESH" build/lens.h
python3 -B warp.py build/warp.h
python3 -B test_lens.py
c++ -O2 -std=c++17 -Ibuild verify_lens.cpp -o build/verify_lens
build/verify_lens screencap.raw
```

Use the same REPO and SHADER_TOOLS as the runtime build. The existing platform/pacific/linux44/optics.py validates the panel, lens spacing, tangent origin, monotonicity and header. The mesh generator additionally rejects triangles that fold or collapse. The panel spans 120.96 × 68.04 mm with 63.5 mm between lenses. Upright optical centers are near (608.04, 720) and (1951.96, 720) in the full 2560 × 1440 output. Lens spacing and the user's IPD are independent quantities.

Each of the 33 rows contains 33 nodes per eye, left before right. The six floats per node are red, green and blue tangent pairs with positive Y downward. The header specifies 90° in both axes. Set both horizontal and vertical half-angles to π/4 independently of texture aspect. Never scale the projection by the rectangular texture aspect.

For each pair (x,y), rotate (x,−y,−1) by inverse(render orientation) × late orientation. Interpolate this rotated ray across the triangle before dividing by forward depth. The sampler maps positive Y upward for GLES, downward for Vulkan, then applies the provided subimage rectangle. Clip each color independently when depth is behind the viewer or the tangent lies outside the rendered field. The GPU rotates the output positions for a portrait native window while retaining the same logical rays.

Use an Android 14 raw RGBA/RGBX screencap of a lit Prism room while the headset is resting. The verifier checks expected RGB coverage, exterior leakage and the red fringe, and rejects identical eye images. It allows a narrow mask margin for small rotational deltas. Moving during capture can shift that mask. This test cannot establish physical lens fit, parallax of the virtual objects or tracking latency.

### Queue and eye waits

When the worker binds a rotating Vulkan fence to an eye it records the
submission number. Before reusing a compositor command slot the worker
waits for that slot's fence. After a full ring of new submissions the old
read has therefore completed. Its handle can now refer to an unrelated
read. Drop that stale association when the client asks for the eye again.
Keep the fence wait for all more recent reads.

`XR_QUEUE` reports the largest producer mutex delay and the largest
eye reacquisition duration in each reporting interval, in microseconds.
The eye duration includes the same-queue fence check. A waiting producer
gets an opportunity to enter before the worker starts another presentation.
Use these together with the display and client records. These maxima cannot
be added to find end-to-end latency.

```sh
c++ -std=c++17 -Wall -Werror test-retire.cpp -o build/test-retire
build/test-retire
```
