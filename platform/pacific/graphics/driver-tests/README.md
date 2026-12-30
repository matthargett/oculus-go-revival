# Driver tests

Headless Vulkan programs that record how the installed driver behaves. Each case runs in its
own process and prints one result line, so a crash or a hang is a result and not the end of
the run.

| File | Purpose |
|---|---|
| `bindseq.cpp` | Fourteen descriptor-set bind sequences that are valid Vulkan (checked with the Khronos validation layers) and that a driver must draw correctly. Prints the pixel produced against the pixel expected, or the fatal signal with the fault address and the program counter as module plus offset. |
| `bindfix.h` | A rebinding shim: it withholds the application's bind calls and, before each draw or dispatch, gives the driver binds that name the bound pipeline's own layout, with placeholder sets where the application's set does not belong to that layout. `bindseq --shim` runs every case through it. |
| `boundsprobe.cpp` | One out-of-range shader access per case, with no clamp in the shader: storage and uniform buffers (also with dynamic offsets and a 65,536-byte range), texel fetch, image load and store, and vertex fetch through an index buffer. Buffers hold patterns that name the word read, so each line says where the access landed. Runs with and without `robustBufferAccess`. |
| `vkcaps.cpp` | Prints the extensions, feature bits, limits and selected format support the driver reports, one `key=value` per line in a fixed order, for `diff`. |
| `ahbprobe.cpp` | Allocates hardware buffers with one and two layers and uses each from GLES (EGL image, array texture, per-layer clear, sampling, a two-view multiview draw) and from Vulkan (import, per-layer clear, read back). A WebXR page that renders both eyes in one pass needs the two-layer case to work. Android only, so it has no host build and has never been run. |
| `caps-matrix.sh` | Runs `vkcaps` once per optional line of the Qualcomm settings file (`qgl_config.txt`) and saves the difference from the baseline. Only the `vkcaps` process sees each line; the file is removed after every arm. |
| `gpu-preempt-trace.sh`, `gpu-preempt-report.py` | Record the kernel's KGSL scheduling events and the list of GPU contexts while a workload runs, then summarise: per context, the wait before a batch reaches its ringbuffer and the time to retirement; per ringbuffer pair, the time from preemption trigger to done; and the worst batches of the compositor's context. |
| `common.h` | Device set-up and the process-per-case harness. |
| `gpuchunk.cpp` | A steady off-screen GPU load whose shape can change without changing the work: one draw, N scissored draws (plain, with a timestamp query between them, or each inside an occlusion query), N render passes, N command buffers or N submits. Run it beside the compositor and trace with `gpu-preempt-trace.sh` to see how small a piece the GPU can switch at. `--calibrate MS` finds the loop count for a given cost. Not part of `run-on-device.sh`. |
| `shaderlen.cpp` | Draws once with a fragment shader read from a SPIR-V file. With the off-device dump it shows the program the driver compiled from it, so two front ends can be compared. |
| `shaders/` | GLSL sources and the SPIR-V headers built from them with `glslangValidator -V --vn`. |
| `build.sh` | Builds for the headset with the Android NDK, or for the host with `HOST=1`. |
| `run-on-device.sh` | Pushes the binaries over adb, runs every arm, and collects output, kernel log and logcat into one archive. |
| `offdevice/` | Runs the headset's driver on a PC under an emulator with a stand-in kernel, for these tests, the WebGPU conformance tests and WGSL files. Shows crashes, compiler refusals and kernel calls; draws nothing. See its README and `RESULTS.md`. |

`bindseq --model` adds, for each case, what a reading of Qualcomm driver 512.384 predicts:
the driver pairs each set still bound at an index with the table of the pipeline layout named
by the most recent bind or push call. The prediction is there to be compared with the device.

Host check, on Mesa lavapipe:

```bash
HOST=1 ./build.sh
```

```bash
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation out/bindseq-host --shim --model
```

`out/bindseq-negative-host --only X1` runs one deliberately invalid sequence; the validation
layers must report `VUID-vkCmdDrawIndexed-None-08600` for it, which shows they are active.
The four `dynwhole_*` cases of `boundsprobe` are outside the specification on purpose and the
layers report them.
