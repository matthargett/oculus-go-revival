# Ordered layer check

This ARM64 GLES NativeActivity exercises composition through the standard
Android OpenXR loader. Build and install the [broker and Pacific runtime](../runtime/)
and set up the [API 25 loader](../loader/). From the repository root, run

```sh
openxr/loader/build.sh
openxr/layer-test/build.sh
adb install -r openxr/layer-test/build/layers.apk
adb shell am force-stop org.gorevival.layers
adb shell am start -W -n org.gorevival.layers/android.app.NativeActivity
adb logcat -s LayerCheck:I PacificXR:I VrApi:I
```

Look for `reported=16 requested=16` and
`First ordered SubmitFrame2 accepted layers=16 images=3`.

* A dark opaque projection forms the background. Six quads draw the left
  pair of columns. A second projection darkens everything already drawn.
  Six more quads draw the brighter right pair.
* Both eyes show three rows of orange, cyan and pink tiles with pale top
  edges. Within each pair, the first column uses premultiplied alpha
  and the second uses straight alpha. The colors should look similar.
* Two yellow markers use opposite eye visibility. Each eye should see
  just one marker, left of center in the left eye and right of center
  in the right eye. These deliberate monocular cues are for a brief check.
* Press Back to exit. The atlas used by 14 quads is destroyed first.

The optional `debug.go.layers` property selects the first 1–16 layers on
a fresh launch. Setting it to 17 first checks for
`XR_ERROR_LAYER_LIMIT_EXCEEDED`, then retries with 16 in the same frame.
Restore the previous setting afterwards. For an initially unset property,

```sh
adb shell setprop debug.go.layers 17
adb shell am force-stop org.gorevival.layers
adb shell am start -W -n org.gorevival.layers/android.app.NativeActivity
adb shell 'setprop debug.go.layers ""'
```

Wait for `17 layers rejected=1 result=-24` before clearing the setting.

On a Go running Android 7.1.1, the ARM64 GLES client saw a limit of
16, rejected 17, and continued with 16. A stereo capture showed the
expected relative brightness, white edges, tile count and eye markers.
The test uses VIEW space, three 256×256 swapchains and one release per
swapchain. It does not exercise rapidly changing layer textures,
compositor release timing, optical comfort or Vulkan images.

### Testing a compositor without cube support

Build with `bash build.sh gles arcs` or `bash build.sh vulkan arcs` to
use two-layer static arrays, cylinders and equirect2 without requesting
XR_KHR_composition_layer_cube. The projection in slot zero stays in
place. The original `curved` mode still replaces it with a cube.

The automatic 17-layer rejection probe runs only when the runtime
advertises a limit of 16. Monado advertises 32. The atlas submits
its usual 16 distinct layers in that case and makes no inference
about the runtime's upper limit.

### Checking six cube faces on Pacific

Build with `LAYER_TEST_API=34 bash build.sh gles faces` or
`LAYER_TEST_API=34 bash build.sh vulkan faces`. Use a matching loader
and a cube-capable runtime. The diagnostic uses a single static
six-face swapchain and shows two differently oriented skies. The base
looks at one corner. An unpremultiplied layer with 25% opacity looks at
the opposite corner. All six source colors contribute to the same frame
in both eyes. The three visible sectors should have distinct colors.

With both 2560×1440 Android raw captures and the private optics file,
run this from the repository root.

```sh
python3 -B platform/pacific/monado/check_faces.py "$PACIFIC_MESH" \
    layers-faces.raw layers-vk-faces.raw
```

The checker probes 232 calibrated rays per eye away from face boundaries.
It checks face choice, layer rotation, opacity and sRGB output. Solid
faces cannot verify within-face UV orientation or edge filtering.
