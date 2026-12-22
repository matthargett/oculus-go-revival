# Why one Prism eye froze on the Go

See [guarded single-draw replay and missed presentations](pacific-replay.md)
for the startup check, Dawn Vulkan measurements and the MSAA comparison.

These tests cover a Go RAM guest running Linux 4.4.302, Android 14 and the
Pixel Vulkan 1.1.87 driver (Adreno 530, driver 0x80180000). Keep ordinary
one-draw multiview with **fresh commands** as the default. Never cache the
original mask-3 recording on this combination. See the
[replay options](../openxr/prism14/cache/SCENE.md) for build switches.

## What changes during submission

Prism first shades a scene and a reflection pass into separate layered
images. It then resolves two eye images and reprojects them into the
window. A marker sampled from **both** earlier images advanced from
01/01 to 12/12 on the first two frames, then read 12/23 and 12/34 on the
first replays. Left stopped while right advanced. The failure predates
the resolves, pose sampling, warp and Android presentation.

The driver generated two calls to the same draw buffer with a
`CP_MEM_WRITE` between them. It replaces 35 words of active draw state
(group 19) with the second layer's target. In the fenced
[diagnostic](../openxr/prism14/cache/MRT.md), both the color and flag
bases advanced by **1,855,488 bytes**, one programmed layer pitch
(28,992 × 64). The entire updated state of each pass matched its
corresponding write payload. Both records were still changed **before**
submissions two and three. The first draw reuses a target left on the
second layer. This diagnosis is specific to the observed driver path.
No command memory or driver binary was patched.

A fresh recording with the same uniform updates was healthy. Secondary
command buffers, removing view correlation, moving the view index to
the fragment shader alone, and four samples did not repair replay. The
bad control still delivered 896 presents with just three missing periods
and no unseen source IDs. Static stereo, a fence or even a perfect source
history cannot screen this failure. Check **changes inside each eye**
over time with the headset stationary and an animated scene.

## What the GPU measured

Use the [32-event tile profile](../platform/pacific/linux44/TILE-COUNTERS.md).
The test guest alone ran with perf hardening off, paranoid −1 and KGSL
counters enabled. Slots were retained over GPU startup, forward and
reverse acquisition orders tested, and suspect aliases excluded. Counts
are device-wide rates from eight stable intervals per launch. Two
individual local-memory channel selectors mirrored each other in some
runs. The aggregate load and conflict selectors used here passed the
checks. A zero is a measured delta with working positive controls.

All comparisons use 640 × 720 shading per eye, separate 1280 × 1440
resolves, the detailed floor, lighting and reflections, a 37 Hz producer
target and 72 Hz warp. Actual layer presentation is measured separately.
Use the [app capture](../openxr/prism14/packets/README.md),
[packet analysis](../platform/pacific/linux44/TILE-PACKETS.md) and
[shader analysis](../platform/pacific/linux44/SHADER-ISA.md) in separate
diagnostic builds. Captures require a fence or a finish. Exclude capture
pauses from comparisons. Do not publish raw allocations, binaries or
private geometry.

| Run and change | LM loads, million/s | Bank conflicts, million/s | SP busy events, million/s |
| --- | ---: | ---: | ---: |
| 185, ordinary recording and cached warp | 370.277 | 58.905 | 2396 |
| 186, same client with warp uniform | 17.049 | 0.424 | 2012 |
| 188, two fixed subpasses | 17.049 | 0.425 | 2012 |
| 188, subpasses and fragment view index, fenced test | 0 | 0 | 2014 |
| 187, GLES | 17.060 | 0.416 | 2022 |
| 187, Dawn over GLES | 51.148 | 0.958 | 2177 |

The Vulkan warp received crop and gain as five flat components. These
compiled to five local varying loads (`LDLV`). Supplying them directly
in the same per-eye uniform buffer removed all five. The warp fragment
program dropped from 131 to 111 instruction slots, its full register
field from 6 to 5. The main vertex program dropped from 127 to 101 slots,
its full field from 8 to 7. The other nine program hashes were unchanged.
The 99.28% conflict reduction did not improve the matched 12-second
layer windows (70.02 and 70.01 Hz, 24 missed periods each).

The remaining scene and reflection passes each passed the eye as a flat
varying. One load per four-fragment quad predicts
640 × 720 × 2 eyes × 2 passes × 37 / 4 = 17,049,600 loads/s. Reading
`gl_ViewIndex` directly in the fragment shader removed that traffic.
The shared eye geometry and the per-eye resolve sizes are unchanged.

Dawn uses [OpenGLES](../openxr/scene/dawn/renderer.cpp) here. The live
client created an EGL context and imported four EGLImages. It shares
the GLES warp program, whose binary has zero local varying loads. Vulkan
render bundles cannot explain the difference. Dawn's full-size resolve
added one more eye varying, accounting for 34,099,200 loads/s.

## Register spills and on-chip storage

* In each ordinary Vulkan, GLES and Dawn capture, 12 bounded program
  objects contained **zero private load or store sites**. The Vulkan
  private allocation fields were zero. GL omitted those fields, so
  their size is unknown. These are checks of compiled bodies, not a
  dynamic count of traffic in other processes.
* Run 188 deliberately kept 281 scalar results live in the resolve
  vertex shader. The two variants issued 24 private store instructions
  and 94 or 96 reloads, covering 376 or 384 bytes each way. They were
  configured for 512 bytes per item. The paired fragment programs
  inherited nonzero sizes with no change to their code. An indexed
  array in other test vertices yielded one load and store site inside
  loops. A private allocation alone cannot identify a register spill.
* The Vulkan scene, reflection and resolve draws used direct system
  memory. A dormant tile template was also present. The warp had 80
  decoded store references across five templates, no reloads, and no
  missing indirect buffers in the matched snapshots. Its single RGBA8
  color tile used 384 × 640 × 4 = **983,040 of 1,048,576 bytes**.
  That gives 65,536 bytes of headroom, zero programmed excess. Decoded
  GL color layouts also fit. Some GL packets were unmatched.
* In the post-fence Vulkan snapshot all 16 visibility streams had a
  final nonzero word ending at byte 24–36 of 262,144. GLES and Dawn
  used 4,096 bytes of capacity each with the same observed extent.
  All final 64-byte regions and all 15 gaps per capture were zero.
  This checks for visible saturation. No transient hardware high-water
  measurement is available for every SRAM bank.
* The tested four-sample variant still froze the left eye, and raised
  color-cache wait events from 38.23 to 1,433.15 million/s. Keep the
  single-sample path. Neither the required final color store nor the
  GMEM read/write counters by themselves diagnose overflow.

## Controlled changes and replay choices

In the 190 stress test, recomputing a 120-value prefix shortened the
longest live sequence from 281 to 161. The host SPIR-V evaluator matched
the FP32 depth bits for all three vertices. GPU depth was not read back.

| Resolve vertex measure | Stress | Shorter live range |
| --- | ---: | ---: |
| Full register field | 48 | 42 |
| Private stores, static sites | 24 | 0 |
| Private loads, static sites | 94 or 96 | 0 |
| Configured bytes per item | 512 | 0 |
| Instruction slots | 1,911 or 1,915 | 2,060 |
| Add / floor / MAD operations | 561 / 561 / 564 | 681 / 681 / 684 |

The two program variants both eliminated private traffic at the cost of
360 additional arithmetic operations. Ten other program hashes matched,
including the indexed controls. Both renders passed stereo motion checks.
This is a deliberately overloaded vertex program. It would be wrong to
apply that recomputation cost to the normal shaders, which showed no
such spills.

In Dawn's detail resolve, using the existing eye uniform cut local
loads to 17.045 million/s and conflicts to 0.409 million/s in 189. The
fragment binary lost its varying load but grew by three instruction
slots. Two-eye motion passed. Presentation was 69.93 Hz with five unseen
source pairs, compared with 70.33 Hz previously. No speedup established.

The preferred low-memory multiview workaround uses two fixed subpasses
with view masks 1 and 2. For one draw per intermediate, use mask 7,
clip the unused view 0 in the vertex shader, and limit sampling to
layers 1 and 2. A clamped subtraction for the fragment index failed to
compile twice on this driver. A right shift by one compiled, mapped the
visible IDs correctly and removed the eye varying. A separate variant
discarding view 0 in the fragment shader also passed motion checks.

| Trial | Changed left / right center pixels | Layer Hz | Missed periods / intervals | Unseen pairs | App thread cycles, millions |
| --- | ---: | ---: | ---: | ---: | ---: |
| 188, bad mask 3 | 0 / 91,462 | 71.68 | 3 / 895 | 0 | 112.30 |
| 189, two separate passes | 115,411 / 107,792 | 71.68 | 3 / 902 | 0 | 111.92 |
| 189, two multiview subpasses | 97,433 / 92,969 | 71.52 | 5 / 891 | 0 | 109.96 |
| 190, one draw with vertex eye varying | 144,968 / 136,312 | 71.44 | 6 / 895 | 0 | 113.74 |
| 190, one draw with shifted fragment ID | 144,611 / 139,329 | 71.29 | 8 / 894 | 2 | 111.27 |
| 190, one draw with fragment discard | 140,480 / 128,885 | 70.97 | 12 / 895 | 0 | 112.32 |

Each producer thread above recorded zero minor faults in its eight-second
profile. The center test counts green changes over eight levels within
460,800 pixels per eye. The shifted version had 14 and 15 px median
disparity in the two static samples. It delivered 37.00 source pairs/s
and 71.97 warp submissions/s. Fifteen matched poses were over three
display periods old at layer presentation. The measured layer windows
lasted about 12.5 seconds each. No sustained ranking, through-lens test
or motion-to-photon latency follows from those short samples.

The shifted single-draw build and the two-subpass build each measured
zero aggregate LM loads, stores and conflicts in all eight stable ticks.
Mask 7 increased the two image allocations from 7,421,952 to 11,132,928
bytes. Spend the extra 3.54 MiB only for a client that needs single-draw
replay. No measured gain offsets it here.

To reproduce the optimized modes, build from the integrated tree with
the [private warp setup](../openxr/prism14/cache/README.md) and set
`PACIFIC_VK_REPLAY=1 PACIFIC_WARP_UNIFORMS=1`. Select exactly one of
`PACIFIC_VK_SUBPASS_REPLAY=1` and `PACIFIC_VK_SPARE_REPLAY=1`. Leave
split replay, target capture and packet probes disabled. Rebuild both
the client and the runtime and repeat the stereo tests on any new driver.
