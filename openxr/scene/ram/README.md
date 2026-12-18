# Headless Prism GLES check

Exercise the app's EGL pbuffer, GL_OVR_multiview2 scene and bounce passes and
two per-eye resolves on an arm64 Android runtime. The probe replaces the final
OpenXR swapchain textures with private RGBA8 targets. It calls the same
`draw()` as the APK. The app still checks the runtime's graphics requirements
and obtains its own swapchain images. Those two calls drop out of the probe at
link time.

From the repository root, set these paths before building.

- `CC25` points at the NDK's `aarch64-linux-android25-clang`.
- `SHADER_TOOLS` points at a directory containing `glslc` and `spirv-val`.
- `HYPERXR` points at the same `native/openxr-runtime` checkout as the scene
  build. Only the OpenXR headers are used.

```sh
openxr/scene/ram/build.sh openxr/scene/build/ram-gles
```

Run `go-gles` with the Go's stock Bionic, EGL and GLESv3 libraries and their
driver dependencies available.

The fixed stereo poses have 63.5 mm eye separation and the scene uses default
quality. Each frame must have nonblack and fully opaque content across both
eyes, with more than 0.1% of pixels differing between eyes. The hashes should
change when the animation advances from t=0 to t=1 and return to their first
values when t=0 repeats. Success prints `gles end PASS` and exits zero.
The synchronous readbacks do not measure sustained frame pacing. The test
cannot confirm tracking, compositor operation or panel output.
