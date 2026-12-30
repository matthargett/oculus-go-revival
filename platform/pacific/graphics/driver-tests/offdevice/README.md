# Driver tests without the headset

Runs the headset's own Vulkan driver on a Linux x86-64 machine, far enough to see how it
answers each call: which calls crash, which shaders its compiler refuses, how long a
pipeline takes to build, and which kernel calls a frame costs. Nothing is drawn. The GPU is
replaced by a small library that answers the driver's kernel calls and runs no commands.

Use it to find a failure and to try a workaround before spending headset time. A result
here is a prediction; the headset confirms it.

## How it works

| Part | What it is |
|---|---|
| `qemu-aarch64` (user mode) | Runs the arm64 Android programs and libraries. |
| `root/` | The C library and dynamic linker from Google's public Android 9 emulator image. `scripts/fetch_root.sh` downloads and unpacks them. `scripts/fetch_root34.sh` makes the same from the Android 14 image, for programs built for Android 10 or later. |
| `BLOB` | The driver files from your own headset: `vulkan.msm8996.so`, `libgsl.so`, `libllvm-glnext.so`, `libadreno_utils.so` and the others it loads. They are not in this repository and must not be added to it. |
| `src/fakekgsl.c` | A preloaded library that takes the place of the kernel's GPU interface (`/dev/kgsl-3d0`). It hands out memory, numbers submissions and reports every submission as finished at once. Its log names every call the driver makes. |
| `src/vkshim.cpp` | A stand-in for Android's Vulkan loader: it opens the driver the way the loader does and forwards every Vulkan call. `--shim` and `--shim-rebind-only` add the rebinding shim of `../bindfix.h`. |
| `src/stubs/` | Stand-ins for the Android libraries the driver links against and barely uses. |

Because no command runs, a test that reads back what it drew reads zeros and reports a
failure. Those failures say nothing about the driver. What does carry over to the headset:

- a crash inside the driver, with its address;
- a refusal by the driver's shader compiler, with the compiler's own message;
- an error code from a Vulkan call;
- the time a pipeline takes to build, relative to other pipelines in the same run;
- the kernel calls the driver makes for a given sequence of Vulkan calls.

## Run the repository's tests

```bash
export BLOB=/abs/driver-files ANDROID_NDK_HOME=/abs/android-ndk-r28c KGSL_UAPI=/abs/kernel/include/uapi/linux
```

```bash
./rerun_all.sh
```

`rerun_all.sh` builds everything, runs `bindseq` three ways (direct, full shim,
rebind-only shim), repeats it with the same-stage cases of `bindseq-samestage.patch`,
repeats those against a copy of the driver carrying the 24-byte patch of the driver study,
and prints the tables. `run.sh PROGRAM [args]` runs one program; its header lists the
environment variables.

| Variable | Effect |
|---|---|
| `KLOG` | File for the log of kernel calls. |
| `FAKE_KGSL_BACKTRACE=1` | Log registers and the frame chain when the program faults. |
| `FAKE_KGSL_MAXMEM=N` | Allow at most N live GPU allocations, then refuse with "out of memory". Shows how the driver takes a refusal. |
| `FAKE_KGSL_DATA=DIR` | Keep the files the driver reads and writes under `/data/vendor/gpu` in DIR. The shader compiler writes its error text there (`glsl_shader_*.log`). |
| `BLOB_OVERRIDE=DIR` | Look for driver files in DIR first, for a patched copy. |

## Run the WebGPU test suite and WGSL files

`cts/setup.sh` prepares, under a work directory, an Android arm64 Node (V8), Dawn's Node
binding built for Android with the NDK, the WebGPU conformance tests, and Dawn's `run-cts`
tool. The page-facing half of the stack is then real: test JavaScript in V8, Dawn's
JavaScript binding, Dawn, the driver.
`setup.sh` gathers the commands that were used; as one script it has not been rerun from
an empty directory.

```bash
WORK=/abs/work ROOT=$PWD/root bash cts/setup.sh
```

```bash
WORK=/abs/work OUT=$PWD/out cts/cts.sh sample 2 -shard-count 20 -shard-index 0 'webgpu:api,operation,*'
```

```bash
python3 -I cts/classify.py /abs/work/res/sample.log --areas
```

| File | Purpose |
|---|---|
| `cts/node.sh` | The Node wrapper `run-cts` starts for each worker. Lists test cases with the host's Node, which needs no GPU and is much quicker. |
| `cts/cts.sh` | One `run-cts` run with Dawn's unsafe (draft) features on. |
| `cts/classify.py` | Sorts the results: passes, failures that are only a zero read-back, driver errors, exceptions, crashes, timeouts. |
| `cts/crashlog.c` | A preload that prints the fault address as `module+offset` when a worker dies. Node replaces signal handlers at start, so it also keeps its own in place. |
| `cts/wgsl-run.cjs`, `cts/wgsl-corpus.sh` | Build one pipeline per entry point of each WGSL file and record the build time and any error. A driver failure in a synchronous pipeline creation reaches the page as a lost device, so the runner watches for that. |
| `cts/wgsl-host.cjs`, `cts/wgsl-sum.py` | The same corpus on the host's software Vulkan driver, and the comparison. |
| `cts/probe.cjs` | Prints the adapter, its features and limits, and builds two trivial pipelines. |
| `scripts/pm4.py` | Reads a command-stream dump (`FAKE_KGSL_DUMP=file` makes the fake kernel layer write every submitted buffer and the buffers it calls) and lists draws, calls, render-mode changes and idle waits in order. The dump also holds constants loaded from memory (`ST` lines) and the compiled vertex and fragment programs (`SH` lines). |
| `scripts/shlen.py` | Counts the instructions, by category, of the programs in a dump. |
| `cts/frames.cjs`, `cts/kcalls.py` | Draw frames of N render passes through Dawn, then count the driver's kernel calls per frame from the log. `kcalls.py` reads a `gpuchunk` log as well. |
| `cts/sparse.cjs` | One render pipeline with a given colour target list, for the hole that crashes 512.384. |
| `cts/cases/` | The reduced shaders behind `RESULTS.md`. Run one with `cts/node.sh cts/wgsl-run.cjs WORK/dawn/cts.cjs FILE`. |

The emulator is slow: about 30 test cases a minute with three workers on four cores. The
suite has about 290,000 cases, so take evenly spaced samples with `-shard-count` and
`-shard-index`, or name the area you care about.

## Where this differs from the headset

- Android 9 C library, not the headset's Android 14. The driver was built for Android 9.
- V8 is the one in the Termux Node package, not the browser's.
- Timing is the emulator's. Compare times within a run; do not read them as headset times.
- The fake kernel never refuses for lack of memory unless told to, and never loses the GPU.
- A crash address is an offset into the driver file and matches the headset's for the same
  driver build.

`RESULTS.md` holds what the first runs found.
