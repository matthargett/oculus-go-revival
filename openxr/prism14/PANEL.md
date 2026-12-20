# Match the Go panel orientation

Use `PACIFIC_PANEL_NATIVE=1` with `clients.sh` for the three fullscreen
Prism 14 clients and pair them with the [warp runtime](LENS.md).
This selects a portrait Activity. It changes no shaders. The existing
timewarp vertex stage rotates each eye while producing a 1440×2560
window. The eye textures remain independent 1280×1440 images.
A launcher or movie can request its own orientation.

Check the active layer in `dumpsys SurfaceFlinger`. On Pacific a
2560×1440 landscape buffer required ROT_90. A 1440×2560 portrait buffer
needed transform 0. With the donor SDM extension the latter reached
DEVICE composition. Portrait by itself still used CLIENT in the minimal
guest. Check composition on the actual run before attributing a gain.

Capture both eyes. The raw portrait pixel corresponding to landscape
(x, y) is (1439 − y, x). Verify orientation, stereo disparity and
the active window after returning from another app.
