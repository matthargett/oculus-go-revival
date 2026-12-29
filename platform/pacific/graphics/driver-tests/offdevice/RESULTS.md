# First results from the off-headset runs (28 December 2026)

Driver: Adreno Vulkan 512.384 (build 4a00b69), the build on the Oculus Go, with 512.415
(build 7331a27) as a second point where stated. Nothing below has been run on the headset.
`../../driver-study/reports/latent_bugs.md` carries the same findings as LB-15 to LB-18
with addresses.

## What ran

| Layer | Version |
|---|---|
| WebGPU conformance tests | gpuweb/cts `4bb3570b` (14 December 2026), the revision Dawn pins |
| JavaScript engine | V8 14.6 in Node 26.15 for Android arm64 (Termux package) |
| Dawn | `1c7391e2` (28 December 2026), Node binding, Vulkan backend, unsafe (draft) features on |
| WGSL corpus | wgpu `a0c9d51` (23 December 2026): `naga/tests/in/wgsl` and `tests/tests/**/*.wgsl`, 238 files |

What Dawn offers on this driver: a core (not compatibility-only) WebGPU adapter, no limit
below WebGPU's defaults, and the features clip-distances, depth-clip-control,
dual-source-blending, texture-component-swizzle, ASTC, ASTC sliced 3D and ETC2 compression,
texture-compression-unaligned and timestamp-query. Absent: shader-f16, subgroups,
float32-filterable, float32-blendable, indirect-first-instance, primitive-index,
depth32float-stencil8, bgra8unorm-storage, rg11b10ufloat-renderable, both texture format
tiers and BC compression.

## Findings

### 1. A hole in a pipeline's colour targets crashes the driver (LB-15)

`createRenderPipeline` with `targets: [null, {format}]` ends the process inside
`vkCreateGraphicsPipelines` at `vulkan.msm8996.so+0x998ac`. A trailing `null` is harmless.
512.415 adds the missing check and completes the same call. Found by
`webgpu:api,operation,render_pipeline,pipeline_output_targets:color,attachments:*`.
In a browser this is the GPU process, and the page content is valid WebGPU.

### 2. Compute shaders with a constant table over 128 bytes fail to compile (LB-16)

The driver's compiler reports "Collision found in constant buffer mapping data" when a
compute shader has both a push constant and a constant array larger than 128 bytes, the
driver's push constant limit. Dawn adds a push constant to every shader that has an `if`,
a loop or a switch (`guard_control_flow_conditions`, on by default for Qualcomm at the
browser's Dawn pin and later). So on this driver:

| Compute shader | Result |
|---|---|
| 16 x `vec2u` table (128 bytes), loop | builds |
| 17 x `vec2u` table (136 bytes), loop | fails |
| 17 x `u32` (68 bytes), loop | builds |
| 64 x `u32` (256 bytes), loop | fails |
| 17 x `vec2u`, no control flow | builds |
| 17 x `vec2u`, loop, workaround off | builds |
| 17 x `vec2u`, loop, workaround off, page's own `var<immediate>` | fails |
| the same table in a vertex or fragment shader with a loop | builds |

With `createComputePipeline` the page loses its device; with `createComputePipelineAsync`
the promise rejects. 512.415 behaves the same. Found by
`webgpu:shader,execution,expression,call,builtin,abs:u32:inputSource="const";vectorize=2`.
Per browser process, `--disable-dawn-features=guard_control_flow_conditions` avoids it;
what that workaround protects against on this compiler is not known yet.

### 3. A fragment shader that reads and writes the sample mask does not link (LB-18)

`vkCreateGraphicsPipelines` returns `VK_INCOMPLETE` and the driver logs "Failed to link
shaders." Reading alone or writing alone builds. 512.415 behaves the same. Found by
wgpu's `interface.wgsl`.

### 4. Shader compile time grows faster than a whole-array copy

`output = input` between storage buffers of `array<u32, N>`, emulator seconds:

| N | 64 | 128 | 256 | 512 | 1024 |
|---|---|---|---|---|---|
| whole-array copy | 1.3 | 2.5 | 6.5 | 19.9 | 69.6 |
| zero-initialised workgroup array, one element read | 0.7 | 1.0 | 0.8 | 0.8 | 0.8 |

The same 1,024-element copy written as a loop took 0.7 s, and Dawn's null backend took
0.07 s for the slowest corpus shader, so the time is in the driver's compiler. Found by
wgpu's `workgroup-var-init.wgsl` (15.8 s against a median of 0.67 s).

### 5. Every render pass costs kernel memory calls, every frame

Steady state, per frame, counted from the stand-in kernel's log:

| Frame | Kernel submissions | GPU allocations (each an ioctl and an mmap, freed after the submission) |
|---|---|---|
| Dawn, 1 render pass | 1 | 3 |
| Dawn, 2 render passes | 1 | 5 |
| Dawn, 6 render passes | 1 | 13 |
| `gpuchunk` one, or strips with 8 or 16 scissored draws | 1 | 3 |
| `gpuchunk` passes, N = 4, 8, 16 | 1 | 9, 17, 33 |
| `gpuchunk` cmdbufs or submits, N = 4, 8 | 4, 8 | 12, 24 |

So: 1 + 2 x (render passes) allocations per command buffer, and one kernel submission per
command buffer even inside one `vkQueueSubmit`. Dawn recycles its command pools and
`gpuchunk` does not, and the counts agree, so the allocations are the driver's own.

### 6. An out-of-memory answer during `vkCmdBeginRenderPass` is a crash (LB-17)

Only when the kernel refuses an allocation. Reproduce with `FAKE_KGSL_MAXMEM=8192` and
`webgpu:api,operation,rendering,3d_texture_slices:multiple_color_attachments,same_mip_level:format="r32float";sameTexture=false`,
which holds 14,612 allocations (262 MB) at its peak.

### 7. Dawn, not the driver: a long shader that samples a texture can lose the device

Dawn's Qualcomm workaround `vulkan_split_large_blocks` cuts long basic blocks with a
never-taken branch. The cut can land between an `OpSampledImage` and the instruction that
uses it, which SPIR-V forbids. Dawn's own validator rejects the shader ("All OpSampledImage
instructions must be in the same block in which their Result <id> are consumed"), the
render pipeline fails with an internal error and the device is lost. The page sees every
pending `mapAsync` reject with `AbortError`. The driver never sees the shader. Dawn at the
browser's pin and at its tip (28 December 2026) both do this; with the workaround off the
case passes. The fix and its test are in
[`browser/pacific/dawn-fixes`](../../../../../browser/pacific/dawn-fixes/README.md).
Reproduce with
`webgpu:shader,execution,expression,call,builtin,textureGather:sampled_array_2d_coords:stage="f";format="rgba32sint";filt="nearest";modeU="r";modeV="r";offset=true`.

## Counts

WGSL corpus, one pipeline per entry point: 238 files; 93 refused by Dawn before the driver
(79 use syntax or extensions only wgpu's compiler accepts, 14 need shader-f16 or
primitive-index); 207 entry points; 200 built, 6 stopped by Dawn's validation of the
pipeline my runner guessed, 1 driver failure (finding 3), no crash. Build time: median
0.67 s, 95th percentile 1.3 s, maximum 15.8 s (finding 4).

Conformance tests, `webgpu:api,operation,*`, every 20th case (537 of 10,731):

| Outcome | Cases |
|---|---|
| pass | 67 |
| skip (format or feature the adapter lacks) | 117 |
| fail only because the read-back is zero (nothing is drawn here) | 351 |
| driver crash | 1 (finding 1) |
| worker aborted | 1 |
| Vulkan error, timeout | 0 |

The aborted worker is `timestampQuery:many_query_sets:numQuerySets=65536;stage="render"`.
It ran out of memory mappings; whether the limit met first was the emulator host's or one
the headset shares was not separated.

Not run: `shader,validation` and most of `api,validation` stop in Dawn before the driver;
`web_platform` needs a browser. The compatibility-mode run was not started.

`shader,execution` (183,935 cases) runs at a few cases a minute here because its
JavaScript is heavy under emulation. An every-1000th sample was stopped after 65 of its
185 cases to free the machine:

| Outcome | Cases |
|---|---|
| pass | 12 |
| skip | 31 |
| fail only because the read-back is zero | 12 |
| fail in the test's own probe of sampling, before the test proper | 6 |
| lost device from Dawn's invalid SPIR-V (finding 7) | 3 |
| driver compile error (finding 2) | 1 |

The six probe failures are `textureSample*` cases. The test first samples a known texture
to learn how the GPU weights texels, reads zero here, and throws "top weight expected 1 but
was 0". They say nothing about Dawn or the driver.

## Chrome-toolchain builds on the rig

Dawn's `dawn_standalone_cts_runner`, built for Android by
[`openxr/scene/js/build.sh`](../../../../../openxr/scene/js/README.md) with Chrome's
compiler and flags, runs here too once the root is the Android 14 one
(`scripts/fetch_root34.sh`). On the Android 9 root V8 stops while it starts, because
Chrome's toolchain uses thread-local storage that arrived in Android 10. On the Android 14
root it reports the same adapter. Built from the bare pin it reproduces finding 7; built
with the fix it passes that case.

A profile-recording build of the runner ran 139 of the 157 query lines of
`openxr/scene/js/tools/profile-queries.txt` here in 56 minutes (the script's time cap
stopped it). One line ended in the driver at the address of finding 1:
`webgpu:api,validation,render_pipeline,multisample_state:alpha_to_coverage,first_target_required:*`.
So a second test, in the validation part of the suite, reaches the colour-target crash.

## Mistakes this run corrected

- The stand-in kernel held at most 8,192 allocations, accepted a 0-byte allocation, and
  walked a multi-entry submission with the wrong stride. All three are fixed; the first is
  now the `FAKE_KGSL_MAXMEM` setting.
- The WGSL runner at first read only error scopes. A driver failure in a synchronous
  pipeline creation is a lost device, so that first pass reported no driver failures. The
  counts above are from the corrected runner.

## Where the driver lets the GPU be taken away (29 December 2026)

Gate 13 measured on the headset, with `gpuchunk` at a fixed 8.6 ms of work per frame
beside the compositor: one draw, or 8 scissored draws in one pass, held the compositor
out for up to 8 to 12 ms; 32 scissored draws for up to 2.8 ms; 8 render passes, command
buffers or submits for up to 1.4 ms (the last had one 4.3 ms outlier).

The command streams of the same shapes, dumped here with `FAKE_KGSL_DUMP` and read with
`scripts/pm4.py`, show what the driver writes (MEASURED here; it does not show timing):

- The driver writes no yield packet of its own in any shape. Every render pass is its own
  called buffer, bracketed by render-mode packets, a local preemption enable and an idle
  wait. So a pass boundary is a place where the GPU has drained.
- Inside a pass, scissored draws follow each other with one state packet between them and
  no wait. That 8 draws did not help and 32 did fits a pipeline that holds roughly ten
  draws before the command processor has to stop and can be switched (INFERRED from the
  two headset numbers; not a measured depth).
- `vkCmdWriteTimestamp` between two draws makes the driver write an idle wait and a
  register read there. An occlusion query around a draw writes only an event, no wait.

`gpuchunk` now has the shapes `stamps` (timestamp between draws) and `counted`
(occlusion query per draw) so the headset can say whether an idle wait inside a pass is
enough for the compositor to get in. If it is, the split can be done under an unmodified
application, in our Vulkan wrapper, and it then also covers WebGPU pages, which cannot
restrict a render pass to a strip.

## Why Dawn's shaders cost more than the same GLSL (29 December 2026)

Gate 13 measured native Prism through Dawn at 30% more GPU time than native Vulkan, the
gap growing with shader work. `shaderlen` draws once with one fragment shader, and
`scripts/shlen.py` counts the instructions of the program the 512.384 driver compiled.
Prism's scene shader, the same equations from two front ends (MEASURED here):

| SPIR-V given to the driver | Fragment program |
|---|---|
| GLSL through `glslc -O` (native Prism) | 2,479 instructions |
| WGSL through Tint at the browser's pin, then `spirv-opt -O` | 3,107 |
| the same with NMin, NMax, NClamp renamed FMin, FMax, FClamp | 2,476 |
| the GLSL build with FMin, FMax, FClamp renamed NMin, NMax, NClamp | 3,059 |
| Tint with its robustness transform off, then `spirv-opt -O` | 3,107 |

Tint writes the NaN-aware `NMin`, `NMax` and `NClamp` for every WGSL `min`, `max` and
`clamp` on floats; glslang writes `FMin`, `FMax` and `FClamp`. This driver compiles each
NaN-aware one to about three more instructions (631 more for 211 uses here). That is
the whole difference: with the names swapped the two front ends give programs within three
instructions of each other, in both directions. Function calls, unoptimised code and the
robustness transform make no difference to the result once the driver has compiled it.
Tint chooses the NaN-aware forms unconditionally, at the pin and on Dawn main of
28 December 2026, so this applies to every WebGPU page, not to Prism alone.

Not measured: GPU time. Instruction count is a count, and 25% more instructions is
close to, not the same as, the 30% more time seen on the headset.
`openxr/scene/js/build.sh` with `PRISM_MINMAX=plain` builds the two Dawn clients with
the plain forms so the headset can measure it.

Tint's output straight from its command-line tool made the driver's shader compiler
fault during pipeline creation on the rig (`libllvm-glnext.so+0xaadf7c`, read of address
0x10). Reduced to one cause (MEASURED here, 24 small shaders): a function call whose
argument is a constant matrix. Scalars, vectors, structs, up to 64 parameters, matrices
built at run time and constant vectors all compile. This is the Qualcomm bug Dawn already
works around: its `vulkan_pass_matrix_by_pointer` toggle is on by default for Qualcomm
devices (crbug.com/tint/2045), and Tint's command-line tool does not apply it. So it is
not a risk for WebGPU pages. A native Vulkan application whose SPIR-V passes a constant
matrix by value would hit it; glslang passes parameters through pointers and does not.
