# Separating sample errors from runtime errors

Run the [unmodified checks](AUTOMATION.md) first and keep separate logs.
These controls change source in the browser's response only. The
upstream archive, test UI, permission policy and XR provider are
unchanged. They isolate faults in the [pinned examples][samples].
No control is a pass of the original sample.

```sh
PACIFIC_SOURCE_CONTROL=1 node cdp.mjs layers-samples/cyld-layer.html layers-samples/proj-multiview.html
PACIFIC_SOURCE_CONTROL=1 PACIFIC_VIDEO_STATS=1 node cdp.mjs layers-samples/eqrt-video.html
PACIFIC_SOURCE_CONTROL=1 PACIFIC_MENU_CONTROL=1 PACIFIC_VIDEO_STATS=1 node cdp.mjs layers-samples/eqrt-video.html
PACIFIC_VIDEO_STATS=1 VARIANT=bunny node cdp.mjs webgpu/media-layer-sample.html layers-samples/media-layer-sample.html
python3 -B verify-corrections.py build/samples.zip
```

The video correction requires the labelled Bunny substitution from
`launch.sh --substitute`. The third invocation separately corrects the shared menu's assumption
that every gamepad has five buttons and a grip pose. It requires the video
page alone and verifies the exact Script response for
`js/render/nodes/menu-system.js` using the same paired digest checks.
Both hashes must match before activation.
The fourth invocation just measures the media
layer samples with the alternate movie. Playback statistics come from
the video element supplied to the native layer constructor or WebGL
upload. Elapsed time and decoded frames do not establish panel output.
The counter named `uploads` counts calls that returned normally.

In document-only mode, CDP intercepts only a GET document response
for the requested loopback URL. [The checker](fixes.mjs) reverses the
known video substitutions, verifies the original SHA-256, applies only
unique [edits](fixes.json), verifies the corrected digest, and reapplies
the original substitutions. The uploaded body retains the security
headers. A missing or unexpected response aborts the check. The driver
records both pairs of hashes and labels the report `control-only`,
excluding it from the default matrix.

* Cylinder creation runs in the image load handler. Guard the
  force-mono update until the layer exists and skip inputs with no
  gamepad.
* The multiview page gates entry on OCULUS_multiview even though
  the renderer also uses OVR_multiview2. Accept either native
  extension. Entry remains disabled when both are unavailable.
* The equirectangular video page omits the eye argument. Under the
  [WebXR Layers rules][subimage] a stereo layout requires an explicit
  eye. The packed layouts share one texture, so request the left eye
  and upload the full video frame once data is available.

The offline test validates the pinned ZIP, invokes the actual server's
localization, exercises the response replacement with a mock DevTools
endpoint and checks the affected callbacks with simulated inputs.
The sample fragments in `fixes.json` retain the upstream license below.

[samples]: https://github.com/immersive-web/webxr-samples/tree/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples
[subimage]: https://www.w3.org/TR/webxrlayers-1/#dom-xrwebglbinding-getsubimage

## Upstream license

Copyright 2018, 2020, 2021 The Immersive Web Community Group

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software, and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
