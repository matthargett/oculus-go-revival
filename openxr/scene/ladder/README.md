# Prism effect ladder

Prism is one full-screen ray-cast shader followed by a screen-space
bounce and a resolve. Every pixel pays for every effect, so a single
frame time does not say which effect is expensive. The ladder builds
the same scene with a chosen number of effects. Each rung adds one
effect to the rung below.

| Rung | Name | Adds |
|---:|---|---|
| 0 | passes | Every pass runs. The scene pass writes a gradient. |
| 1 | primary | Primary rays, two unshadowed lights, sky and floor |
| 2 | shadows | Analytic soft shadows from both lights |
| 3 | mirror | The second ray traced from the two mirrored cubes |
| 4 | fog | Shadow volumes, in-scattering and extinction |
| 5 | bounce | The screen-space bounce. This is the complete scene. |

The passes, targets, draw calls and submissions are the same on every
rung. Only fragment shader work changes. The difference between two
rungs is the cost of that effect on that renderer; rung 0 is the cost
of the passes themselves. Below rung 5 the bounce pass still runs and
copies its input. Costs are cumulative, not independent: shadows are
also evaluated on the mirrored surface once the mirror is on.

The pinned GLSL and WGSL are not changed. [ladder.py](ladder.py) edits
scratch copies during a build, and each edit must match exactly once.
Rung 5 leaves the shaders byte-identical and only adds the log line.
A build with no rung set is the build that existed before the ladder.

## Building a rung

| Client | How | Output |
|---|---|---|
| Vulkan, [IPC guest](../ipc/README.md) | `PRISM_RUNG=3 bash ipc/build.sh "$PRIVATE"` | `native-r3.apk` |
| Native Dawn, [P3](../ipc/p3/README.md) | `PRISM_RUNG=3 bash ipc/p3/build.sh "$out"` | `p3-r3.apk` |
| Browser | `PACIFIC_PRISM_RUNG=3 PACIFIC_PRISM=768 node cdp.mjs webgpu/vr-barebones.html` | served page |

Each native APK keeps its package name, so install one rung at a time.
Both native clients log `PrismRung rung=3 effects=mirror` at start. The
browser reports `rung` in its result. Treat a run without that line or
field as a run of the full scene.

Rung 0 has no detail, disparity or motion, so the readback checks fail
on it by design. Launch it with `check 0`, and without
`PACIFIC_PRISM_CHECK`.

## Host check

```sh
python3 -B test.py /dir/with/glslc-and-spirv-val /dir/with/node_modules
```

The second argument is optional and needs `npm install webgpu`. The
test compiles all six rungs for Vulkan, draws one stereo frame of each
at inner 768 on the desktop Vulkan driver, and draws the same frame
from JavaScript through Dawn with the browser sample's own `renderer()`.
On Mesa llvmpipe the two agree within 3/255 on every pixel of rungs
1 to 5 and exactly on rung 0. This checks that the two shader versions
of a rung draw the same picture. It says nothing about cost on the
headset, which is what the ladder is for.
