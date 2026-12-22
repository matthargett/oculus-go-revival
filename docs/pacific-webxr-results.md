# Official VR samples on Pacific

These are individual observations from ChromePublic 162 on a Go RAM-booted into Android 14. Each link identifies the pinned source page. The [offline fixture](../browser/pacific/samples/README.md) localizes dependencies. The browser used an OpenXR runtime override, experimental features and a temporary loopback VR grant. The input trials used focused Android shell taps. The stereo video substitute is marked below.

The table lists the latest default observations after the packed-width correction. A benchmark repeat with a disabled button and no session in run 238 is excluded. See the [control results and limits](pacific-xr-bringup.md). Separate script fixes, projection adapters and media alternatives are excluded. Stereo counts viewer poses with two views. Complete counts callbacks that returned. Layers is the largest WebXR render-state list observed. The WebGL base layer can render with an empty list. None of these counts proves scanout, visual correctness, controller tracking or complete sample functionality.

| Official page | Boot | Observed outcome | Stereo | Complete / called | Layers | Select |
|---|---|---|---:|---:|---:|---:|
| [vr-barebones.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/vr-barebones.html) | 232 | Stereo callbacks | 22 | 22 / 22 | 0 | 0 |
| [immersive-vr-session.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/immersive-vr-session.html) | 235 | Stereo callbacks | 24 | 24 / 24 | 0 | 0 |
| [webgpu/vr-barebones.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/vr-barebones.html) | 232 | Stereo callbacks | 16 | 16 / 16 | 1 | 0 |
| [webgpu/immersive-vr-session.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/immersive-vr-session.html) | 235 | Stereo callbacks | 15 | 15 / 15 | 1 | 0 |
| [webgpu/input-selection-benchmark.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/input-selection-benchmark.html) | 239 | Below target | 489 | 489 / 489 | 1 | 0 |
| [layers-samples/input-selection-spacewarp.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/input-selection-spacewarp.html) | 235 | NotSupportedError | 0 | 0 / 0 | 0 | 0 |
| [webgpu/quad-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/quad-layer.html) | 232 | Missing browser method | 0 | 0 / 0 | 0 | 0 |
| [webgpu/cylinder-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/cylinder-layer.html) | 232 | Missing browser method | 0 | 0 / 0 | 0 | 0 |
| [webgpu/equirect-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/equirect-layer.html) | 232 | Missing browser method | 0 | 0 / 0 | 0 | 0 |
| [webgpu/cube-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/cube-layer.html) | 232 | Missing browser method | 0 | 0 / 0 | 0 | 0 |
| [webgpu/media-layer-sample.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/media-layer-sample.html) | 235 | Media blocked | – | – / – | – | – |
| [layers-samples/proj-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/proj-layer.html) | 234 | Stereo callbacks | 15 | 15 / 15 | 1 | 0 |
| [layers-samples/proj-multiview.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/proj-multiview.html) | 235 | Sample extension check | – | – / – | – | – |
| [layers-samples/quad-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/quad-layer.html) | 232 | Stereo callbacks | 16 | 16 / 16 | 2 | 0 |
| [layers-samples/quad-ab-test.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/quad-ab-test.html) | 234 | Stereo callbacks | 19 | 19 / 19 | 3 | 0 |
| [layers-samples/quad-select.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/quad-select.html) | 234 | Select received | 146 | 146 / 146 | 3 | 1 |
| [layers-samples/cyld-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/cyld-layer.html) | 234 | Callback errors | 17 | 16 / 17 | 2 | 0 |
| [layers-samples/eqrt-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/eqrt-layer.html) | 234 | Stereo callbacks | 20 | 21 / 21 | 2 | 0 |
| [layers-samples/cube-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/cube-layer.html) | 234 | Stereo callbacks | 15 | 15 / 15 | 2 | 0 |
| [layers-samples/destroy-layer.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/destroy-layer.html) | 232 | 4 of 8 checks passed | 254 | 254 / 254 | 2 | 0 |
| [layers-samples/eqrt-video.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/eqrt-video.html) | 234 | Callback errors (Bunny) | 60 | 0 / 60 | 2 | 0 |
| [layers-samples/media-layer-sample.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/media-layer-sample.html) | 235 | Media blocked | – | – / – | – | – |
| [webgpu/input-selection.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/input-selection.html) | 234 | Select received | 112 | 112 / 112 | 1 | 1 |
| [webgpu/immersive-hands.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/immersive-hands.html) | 235 | Stereo callbacks | 25 | 25 / 25 | 1 | 0 |
| [input-selection.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/input-selection.html) | 234 | Select received | 185 | 185 / 185 | 0 | 1 |
| [input-profiles.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/input-profiles.html) | 235 | Stereo callbacks | 16 | 16 / 16 | 0 | 0 |
| [input-tracking.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/input-tracking.html) | 235 | Stereo callbacks | 18 | 18 / 18 | 0 | 0 |
| [controller-state.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/controller-state.html) | 235 | Stereo callbacks | 20 | 20 / 20 | 0 | 0 |
| [immersive-hands.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/immersive-hands.html) | 235 | Stereo callbacks | 21 | 21 / 21 | 0 | 0 |
| [inline-session.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/inline-session.html) | 236 | Stereo callbacks | 15 | 15 / 15 | 0 | 0 |
| [inline-stereo.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/inline-stereo.html) | 236 | SecurityError | 0 | 0 / 0 | 0 | 0 |
| [360-photos.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/360-photos.html) | 236 | Stereo callbacks | 17 | 17 / 17 | 0 | 0 |
| [framebuffer-scaling.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/framebuffer-scaling.html) | 236 | Stereo callbacks | 27 | 27 / 27 | 0 | 0 |
| [positional-audio.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/positional-audio.html) | 236 | Page error | 22 | 22 / 22 | 0 | 0 |
| [reduced-bind-rendering.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/reduced-bind-rendering.html) | 236 | Stereo callbacks | 18 | 18 / 18 | 0 | 0 |
| [room-scale.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/room-scale.html) | 236 | Stereo callbacks | 23 | 23 / 23 | 0 | 0 |
| [spectator-mode.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/spectator-mode.html) | 236 | Stereo callbacks | 21 | 21 / 21 | 0 | 0 |
| [stereo-video.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/stereo-video.html) | 236 | Stereo callbacks | 18 | 18 / 18 | 0 | 0 |
| [teleportation.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/teleportation.html) | 236 | Stereo callbacks | 25 | 25 / 25 | 0 | 0 |
| [viewport-scaling.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/viewport-scaling.html) | 236 | Stereo callbacks | 21 | 21 / 21 | 0 | 0 |
| [tests/composed-views.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/composed-views.html) | 236 | Stereo callbacks | 23 | 23 / 23 | 0 | 0 |
| [tests/cube-sea.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/cube-sea.html) | 236 | Stereo callbacks | 24 | 24 / 24 | 0 | 0 |
| [tests/exit-button.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/exit-button.html) | 236 | Stereo callbacks | 25 | 25 / 25 | 0 | 0 |
| [tests/offscreen-canvas.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/offscreen-canvas.html) | 236 | Stereo callbacks | 20 | 20 / 20 | 0 | 0 |
| [tests/permission-request.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/permission-request.html) | 233 | Stereo callbacks | 15 | 15 / 15 | 0 | 0 |
| [tests/pointer-painter.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/pointer-painter.html) | 233 | Stereo callbacks | 24 | 24 / 24 | 0 | 0 |
| [tests/ref-space-invert.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/ref-space-invert.html) | 233 | Stereo callbacks | 22 | 22 / 22 | 0 | 0 |
| [tests/sparse-frames.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/sparse-frames.html) | 233 | Stereo callbacks | 15 | 89 / 89 | 0 | 0 |
| [tests/sponza.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/sponza.html) | 237 | Stereo callbacks | 19 | 19 / 19 | 0 | 0 |
| [tests/webgl2-multisample.html](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/tests/webgl2-multisample.html) | 234 | Stereo callbacks | 16 | 16 / 16 | 0 | 0 |
