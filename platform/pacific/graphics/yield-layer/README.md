# VK_LAYER_GOREVIVAL_yield

On the Adreno 530 the Qualcomm Vulkan driver (512.384) lets a higher-priority
context take the GPU only where its command stream waits for the GPU to go
idle. It writes such a wait at every render-pass boundary and after
`vkCmdWriteTimestamp` inside a render pass, and nothing between plain draws
([off-device results](../driver-tests/offdevice/RESULTS.md)). A pass with one
long full-screen draw, or many draws, therefore holds the GPU until it ends,
and the compositor misses its slot.

This layer adds the waits to an unmodified application. It is one C++17 file
and one header, needs only the Vulkan headers, and is off unless a control is
set. **Nothing here has run on a headset yet.** The tests show that the
driver's command stream gets the waits and that images do not change. They do
not show that the compositor then preempts, or what the waits cost.

| File | Contents |
|---|---|
| `yield_layer.cpp` | the layer; with `-DGOYIELD_HAL`, the same code as a driver module wrapper |
| `yield_logic.h` | the decisions, without Vulkan calls, so they can be unit tested |
| `VkLayer_GOREVIVAL_yield.json` | manifest for the desktop loader (host tests) |
| `build.sh` | Android arm64 and armeabi-v7a, host and off-device rig builds |
| `test/run-tests.sh` | every check below, one PASS or FAIL line each |
| `test/chainvk.cpp` | a `libvulkan.so` for the rig that loads one layer as Android's loader does |
| `test/yieldtest.cpp`, `test/logic_test.cpp`, `test/dump.py` | test program, unit tests, command-stream reader |

## Controls

Read once per device, at `vkCreateDevice`.

| Android property | Environment | Meaning |
|---|---|---|
| `debug.go.yield.every` | `GO_YIELD_EVERY` | N: a timestamp after every Nth draw of a render pass (0 = off, max 65535) |
| `debug.go.yield.split` | `GO_YIELD_SPLIT` | K: cut a full-screen draw into K strips (0 or 1 = off, max 64) |
| `debug.go.yield.proc` | `GO_YIELD_PROC` | text: active only in a process whose name contains it |
| `debug.go.yield.notproc` | `GO_YIELD_NOTPROC` | text: not active in a process whose name contains it |
| `debug.go.yield.log` | `GO_YIELD_LOG` | 1: a summary line per 600 frames and at device destruction |

The environment variable wins when it is set and not empty.

The process name is the first string of `/proc/self/cmdline`, read again at
every `vkCreateDevice`. In an Android app process that is the process name
from the manifest, for example `org.chromium.chrome:privileged_process0` for
the browser's GPU process (read from the browser's manifest, not seen on a
headset). The test is a case-sensitive substring test. An empty value sets no
condition. With both set, a process has to pass both. If a condition is set
and the name cannot be read, the layer is inactive. A property value holds at
most 91 characters.

The layer is inactive for a device when N and K are off, when the process
conditions rule the process out, when the driver lacks a function the layer
needs, and when no queue family has timestamps. For an inactive device
`vkGetDeviceProcAddr` returns the next layer's own pointers for everything
except itself and `vkDestroyDevice`, so the application calls the driver
directly. On the rig the driver's command stream is then word for word the
one without the layer (measured with the controls off and with each of the
two process conditions).

Log lines have the logcat tag `GoYield` and start with the process name and
the pid. One line is written at every `vkCreateDevice`, whatever
`debug.go.yield.log` says:

```
org.example.app(4711): device created: active, every=0 split=8
org.example.app(4711): device created: inactive (controls off)
org.example.app(4711): device created: inactive (process filter: the process name does not contain debug.go.yield.proc "chrome"), every=0 split=8 were asked for
org.example.app(4711): device created: inactive (process filter: the process name contains debug.go.yield.notproc "example"), every=0 split=8 were asked for
org.example.app(4711): device created: inactive (the driver lacks vkCmdWriteTimestamp), every=0 split=8 were asked for
org.example.app(4711): device created: inactive (no queue family has timestamps), every=0 split=8 were asked for
```

With `debug.go.yield.log` set there is also the summary:

```
org.example.app(4711): running every=0 split=8 submits=600 presents=0 draws=599 stamps=4193 queries=4193 split_draws=599 strips=4792 unstamped: none uncut: none
```

`unstamped:` and `uncut:` count, by reason, the draws that needed a wait and
did not get one and the candidate draws that were not cut (`blend=4`,
`secondary=4`, `query=4`, `exhausted=35`, `budget=144`, ...). The reasons are
listed in `yield_logic.h`.

## Design

### Stamp mode

Draws are counted per subpass. When N draws have been recorded since the
last wait, the timestamp is written just before the next draw, so a pass
never ends with a stamp: the end of the pass drains the GPU anyway. Indexed
and indirect draws count like plain ones.

### Queries

Each primary command buffer gets one query pool of the layer's own.

- The pool is created at the first inline `vkCmdBeginRenderPass` of a
  recording, and the whole pool is reset with `vkCmdResetQueryPool` just
  before that render pass begins, which is outside any pass.
- Queries are handed out in order and never reused in a recording.
- Under multiview a timestamp consumes one query per view of the subpass, so
  the cursor advances by the number of bits in the subpass's view mask.
- When the pool runs out the layer stops stamping for that recording, counts
  `exhausted`, and the next recording of that command buffer takes a pool four
  times the size (64, 256, 1024, 4096).
- The device remembers the largest size any of its command buffers asked for,
  also when that command buffer is freed before it records again. A command
  buffer allocated later starts with that size, but with no more than 256
  queries. Before this, an application that allocates a command buffer per
  frame started at 64 in every frame (measured on lavapipe, 30 frames of 100
  draws, N=1: 1,050 draws without a stamp, now 35, all in the first frame).
- A pool goes back to a per-device idle list when its command buffer is
  freed or its command pool is destroyed or reset with release, and at most 64
  idle pools are kept. An application that allocates a command buffer per
  frame therefore does not create a pool per frame (measured on the rig: one
  pool for the 652 submits of a 3 s run).

A pool per command buffer needs no lock while recording, and no bookkeeping
of which submitted buffers still refer to a query. The first size is 64
because the driver spends 7 command words per query on a reset (measured:
1,792 words for 256 queries).

Results are never read. Each stamp still makes the driver copy a register to
memory after the pass (one more wait and copy per stamp, in a separate buffer).

### Split mode

A draw is a candidate when it is `vkCmdDraw` with 3 to 6 vertices and one
instance. It is cut only if all of these hold, otherwise it is drawn once and
counted:

- the pipeline has blending and logic ops off on every attachment, stencil
  test off, rasterizer discard off, one viewport and one scissor, only a
  vertex and a fragment stage, a legacy render pass, no pipeline-library or
  dynamic-rendering structures, and no dynamic state outside core 1.0;
- its vertex shader cannot write memory. The SPIR-V is scanned at
  `vkCreateShaderModule` for image writes, atomics, and storage-buffer
  variables. A module the layer did not see counts as writing. The fragment
  shader may write: every pixel still runs it once;
- no query is active, and the command buffer is a primary one recording the
  subpass inline;
- the scissor is known, and the strips are at least 16 rows high;
- the subpass still has strips left. A subpass gets at most 32 strips; the
  first cut of a subpass is made whatever K is. With K=8 the first four
  candidates of a subpass are cut, with K=32 or 64 the first one. The rest
  are counted as `budget`.

The budget exists because the vertex count does not tell a full-screen pass
from a small quad, and a user interface draws many small quads in one pass.
Measured on the rig with 40 full-screen `vkCmdDraw(3)` in one 1024x1024 pass
and K=8: without the budget the layer made 320 draws of them, and the driver
went from one run of 1,618 command words in 95 buffers to binning runs plus
tiled runs with 113,992 words in 2,508 buffers. With the budget the pass has
68 draws and 31 waits in one run, 3,966 words in 129 buffers.

Depth test and depth write are allowed. The K strips partition the scissor
and each pixel belongs to exactly one, so each pixel sees the same fragments
in the same order as before.

Scissor handling: when a candidate pipeline has a static scissor the layer
adds `VK_DYNAMIC_STATE_SCISSOR` at pipeline creation and remembers the static
rectangle. Before every draw it makes sure the driver holds the right
scissor, which is that rectangle for such a pipeline and the application's
last `vkCmdSetScissor` otherwise. After the strips it sets the whole scissor
again. Secondary command buffers are never stamped or cut, but they do get
the scissor of a pipeline the layer made dynamic.

Two things end what the layer believes the driver holds, so that the next
draw writes the scissor again: `vkCmdExecuteCommands`, and binding a pipeline
whose scissor is static in the driver. The second case is a pipeline the
layer left alone, for example a blended one. Its bind replaces the driver's
scissor, and without the rule a later uncut draw of a pipeline the layer had
made dynamic was clipped to the other pipeline's rectangle (cases `clobber`
and `clobbersec`). Binding a pipeline whose scissor the application declared
static also ends the application's own `vkCmdSetScissor`, as Vulkan defines
it, and the layer then writes no scissor for a dynamic pipeline until the
application sets one.

### Loader plumbing

The layer exports the six names Android's loader looks up in
`libVkLayer_*.so` (four enumerations and the two `ProcAddr` functions), plus
`vkNegotiateLoaderLayerInterfaceVersion` for the desktop loader. Instances and devices are found through the dispatch pointer
at the start of each handle, command buffers by handle. Three maps sit under
one shared lock, with a one-entry cache per thread. State is dropped on
`vkFreeCommandBuffers`, `vkDestroyCommandPool`, `vkResetCommandPool`
and `vkDestroyDevice`.

The lock and the maps are never destroyed. An application may tear Vulkan
down from an exit handler it registered before the layer was loaded, and that
handler runs after the layer's own static destructors. With ordinary globals
bionic aborted there (`pthread_mutex_lock called on a destroyed mutex`), with
the controls on or off.

The Android libraries link the C++ library statically and export only the
names above (`HMI` for the driver module). Every hook has the Vulkan calling
convention, which on 32-bit ARM differs from the compiler's default.

### Driver module wrapper

`-DGOYIELD_HAL` builds `vulkan.goyield.so`, an `hwvulkan` module that opens
the real module and puts the same code in front of it. Below the loader the
dispatch pointer cannot be the key, because the loader overwrites the first
word of each handle after the wrapper has seen it. Objects are keyed by
handle instead, and queues and physical devices are recorded when the driver
returns them. Presents are counted at `vkQueueSignalReleaseImageANDROID`.
The module and device structures follow `hardware/hardware.h` for both
pointer sizes: the reserved fields are 64-bit words in a 64-bit build and
32-bit words in a 32-bit one. Static assertions check the sizes (248 and 128
bytes for the module).

## Build and test

```sh
HOST=1 ANDROID_NDK_HOME=/abs/ndk RIG_OUT=/abs/offdevice/out ./build.sh
BLOB=/abs/driver-files ROOT=/abs/rig-root test/run-tests.sh
```

`BLOB` and `ROOT` are those of the [off-device rig](../driver-tests/offdevice/README.md).
Keep driver files outside the checkout. The host part needs `libvulkan-dev`,
Mesa lavapipe and the Khronos validation layers.

With an NDK the build writes `out/android/` (arm64-v8a: the layer, the driver
module and `yieldtest`) and `out/android32/` (armeabi-v7a: the layer and the
driver module, from the same source). An NDK copy without the 32-bit ARM
libraries gets a message and no `out/android32/`. The 32-bit files are built
and their exports are checked. They have not been run anywhere.

Last run: **88 passed, 0 failed** in 56 s, with NDK r28c and API 28: 35 host
checks, 49 rig checks and 4 checks of the Android libraries. Run against the
layer as it was before the review fixes, the same suite gives 55 passed and
31 failed.

### Host: real loader, lavapipe, validation layers below this layer

| Check | Result |
|---|---|
| unit tests of `yield_logic.h` | 199 checks, 0 failed |
| 16 cases x 5 settings (every/split 0/0, 4/0, 0/8, 1/8, 3/64) | image hash equal to the run without the layer, no validation message, clean teardown |
| split count, `one`, K=8, 4 frames | `stamps=28 queries=28 split_draws=4 strips=32` |
| multiview, two views | `stamps=28 queries=56` |
| blended pipeline after an opaque one | `split_draws=4 strips=32 unstamped: none uncut: blend=4` |
| four threads recording at once | `draws=2048 stamps=640 queries=640` |
| pool exhaustion | `unstamped: exhausted=878` |
| 40 candidate draws in one pass, K=8, 4 frames | `split_draws=16 strips=128 unstamped: none uncut: budget=144` |
| command buffer freed every frame, 30 frames of 100 draws, N=1 | `unstamped: exhausted=35` |
| the same with two views, one draw, K=64 | `split_draws=29 strips=1856 unstamped: none uncut: exhausted=1` |
| teardown from an exit handler, layer alone, K=8 | exit status 0, `device destroyed` logged, `teardown done` |
| `GO_YIELD_PROC` naming this process, `GO_YIELD_NOTPROC` naming another | `device created: active, every=0 split=8`, 4 draws cut |
| `GO_YIELD_PROC` naming another process, `GO_YIELD_NOTPROC` naming this one, both | `device created: inactive (process filter: ...`, nothing counted, same image |
| log lines | 172 lines, all start with the process name and pid |
| controls off | `device created: inactive (controls off)` |
| negative control: layer built without its query reset | 28 validation messages, so the validation layers do see the layer's calls |

The cases are one, strips, static, mixed, blended, multiview (two sizes),
secondary, indexed, twopass, reuse, query, threads, clobber, clobbersec and
many. The exit-handler check runs without the validation layers, because
they crash in that teardown by themselves (exit status 139 with only the
validation layer loaded). An AddressSanitizer+UBSan build of the layer and
the test program ran eleven runs with no report: clobber, clobbersec, many,
mixed, secondary, threads, reuse, strips and multiview with a command buffer
per frame, and the exit handler with the controls on and off. A
ThreadSanitizer build ran six of the cases before the review fixes, with no
report naming the layer and two races inside lavapipe, with or without the
layer. It was not repeated.

### Rig: the headset's driver under qemu, reading its command stream

Nothing is rendered on the rig. `test/dump.py waits` lists, per run of a
pass's draws, the draws after which the stream waits for idle, and
`test/dump.py scissors` the scissor rectangle the GPU holds at each draw.
The process name on the rig is the path of the test program. The rig cannot
set Android properties for the layer, so these checks use the environment
variables.

`test/dump.py same` accepts two streams that differ only in that every GPU
address is moved by the same number of pages, and says so in its line. On the
rig a GPU address is an address in the test process, and with the wrapper
module the two runs differed by one page for some lengths of the output
directory's path.

| Check | Result |
|---|---|
| controls off against no layer, `one` | 100 submissions, 67,156 command words, byte-identical |
| controls off against no layer, `strips` n=32 | 100 submissions, 100,915 command words, byte-identical |
| controls off | `device: 138 commands, 1 of them answered by the layer`, `device created: inactive (controls off)` |
| K=8, `GO_YIELD_PROC` naming another process | byte-identical to no layer, 1 of 138 commands answered by the layer, `device created: inactive (process filter` |
| K=8, `GO_YIELD_NOTPROC` naming this process | byte-identical to no layer |
| K=8, `GO_YIELD_PROC` naming this process | `draws=8 waits_after=[1,2,3,4,5,6,7]` |
| `one`, no layer | `draws=1 waits_after=[]` |
| `one`, K=8 | `draws=8 waits_after=[1,2,3,4,5,6,7]`, strips `0,0 1024x128` to `0,896 1024x128`, then `0,0 1024x1024` restored |
| `strips` n=32, no layer | `draws=32 waits_after=[]` |
| `strips` n=32, N=4 | `draws=32 waits_after=[4,8,12,16,20,24,28]` |
| multiview, K=8 | runs to the end, `stamps=28 queries=56`, queries 0, 2, 4, ... 12, `draws=8 waits_after=[1..7]` once per view |
| multiview n=32, N=4 | `draws=32 waits_after=[4,...,28]` once per view |
| blended, K=8 | `split_draws=4 strips=32 uncut: blend=4`: 9 draws per run, 8 strips and the blended draw whole |
| static scissor, K=8 | 2 of 4 pipelines dynamic without the layer, 4 with; `draws=8 waits_after=[1..7]` |
| secondary command buffer | `draws=1 waits_after=[]`, `unstamped: secondary=4 uncut: secondary=4`, scissor set before its draw |
| occlusion query around the draw | `uncut: query=4` |
| two subpasses n=16, N=4 | `draws=16 waits_after=[4,8,12]` twice |
| indexed n=16, N=4 | `draws=16 waits_after=[4,8,12]` |
| pool growth | pools of 64 then 256, `stamps=262`, `exhausted=35` |
| the same with the command buffer freed every frame | pools of 64 then 256, `stamps=262`, `exhausted=35` |
| static blended pipeline between two uncut draws of a static opaque one (`clobber`, `clobbersec`), K=8 | scissors `0,0 512x512; 0,256 512x256; 0,0 512x512` in every run, as without the layer |
| 40 candidate draws in one 1024x1024 pass, K=8 | `draws=68 waits_after=[1..31]`, one run, `split_draws=16 strips=128 uncut: budget=144` |
| teardown from an exit handler, controls off and K=8 | runs to `teardown done` |
| wrapper module, controls off | the same commands as the driver alone |
| wrapper module | `one` K=8, `strips` N=4, multiview, blended, reuse, clobber, the exit handler and the process filter give the same lines as the layer |

In steady state a frame with stamps costs one more GPU allocation, mapping
and free than without (4 of each per submission against 3). The number of
submissions does not change.

### What the driver showed along the way

- Under multiview the driver replays the pass's draws once per view, so the
  waits repeat per view.
- When a pass uses a blended pipeline the driver tiles it (2 bins at 512x512)
  and writes its own `CP_CONTEXT_SWITCH_YIELD` before each bin, with or without
  the layer. With 9 draws it also adds a binning run, which has no waits. The
  layer's waits repeat in each bin. The passes without blending were rendered
  in one run with no yield packet.
- The number of draws in a pass also makes the driver tile. Measured without
  the layer at 1024x1024 with full-screen opaque draws: 64, 72 and 80 draws
  gave one run, 96 and 128 draws gave a binning run and five tiled runs. The
  exact rule was not established.

## Limits

- No stamps or cuts in secondary command buffers, in subpasses whose
  contents are secondary command buffers, under dynamic rendering, or in a
  render pass the layer did not see created.
- In split-only mode a full-screen draw that cannot be cut gets no wait
  before it. That includes every candidate after a subpass has used its 32
  strips. Set N as well.
- The split candidate test is the vertex count. The layer cannot see how
  much of the target a draw covers, and it does not cut indexed, indirect or
  instanced draws.
- A command buffer allocated fresh for every frame starts with at most 256
  queries. A frame that needs more loses the stamps beyond that
  (`exhausted`). A command buffer that is recorded again grows to 4096.
- Once N or K is set, every recording with a render pass creates or reuses a
  64-query pool and resets it, also when no draw of it is stamped or cut. Use
  the process conditions to keep the layer inactive in processes where
  nothing qualifies.
- An application that draws with a dynamic-scissor pipeline after binding a
  static-scissor one, without calling `vkCmdSetScissor` again, is invalid.
  Driver 512.384 and lavapipe then both draw with the static pipeline's
  rectangle (measured). With K set the layer gave the same image on lavapipe
  in the two cases tried, where the static pipeline was drawn with before
  the dynamic one. If the static pipeline is one the layer made dynamic and
  nothing is drawn with it, the driver never gets its rectangle and the
  invalid draw can differ (inferred from the code, not measured).
- A fragment shader that writes memory with an order-dependent result across
  pixels (a counter, an append buffer) is not detected.
- `vkResetCommandBuffer` is not hooked. State is reset at
  `vkBeginCommandBuffer`.
- The process conditions are substring tests on one name and one excluded
  name. They were tested with the environment variables only; reading the
  two properties uses the same function as the other controls and was not
  exercised off-device.
- The wrapper module finds the instance of a physical device through
  `vkEnumeratePhysicalDevices`. With device groups it relies on the process
  having one instance.
- The wrapper module finds the device of a command buffer or queue it has no
  record of only when the process has one device. With two or more it
  dereferences a null pointer. Android 14's loader takes every device
  command from the module's `vkGetDeviceProcAddr`, so it does not get there
  (read in `driver.cpp`, not tried).
- `vkCreateDevice` fails with `VK_ERROR_INITIALIZATION_FAILED` if the loader
  gives the layer no device link. Android's loader does that to a layer whose
  instance and device layer properties differ (read in `api.cpp`). They are
  the same bytes here.
- `test/chainvk.cpp` gives every device the same dispatch key and passes
  global commands to the layer, which Android's loader does not. It cannot
  host a client with two devices, or Dawn, which then sees Vulkan 1.0.
- The 32-bit libraries are compiled and linked without warnings and export
  the right names. They were not run.
- Not tested: Android's own loader (the rig uses `test/chainvk.cpp`), any
  real application, and timing of any kind.

## Deployment on Android 14

What the loader does, from the Android 14 sources (`frameworks/native`
`vulkan/libvulkan/layers_extensions.cpp`, `api.cpp`, `driver.cpp`,
`libs/graphicsenv/GraphicsEnv.cpp`, and `GraphicsEnvironment.java`):

- Layers are files named `libVkLayer*.so`. The loader always searches the
  application's own native library directory. It also searches
  `/data/local/debug/vulkan` when the process is dumpable (a debuggable app)
  or the platform is a userdebug or eng build.
- A layer is activated by `ppEnabledLayerNames`, by the `debug.vulkan.layers`
  property (every process, cleared at reboot), or by the global settings
  `enable_gpu_debug_layers`, `gpu_debug_app`, `gpu_debug_layers` and
  `gpu_debug_layer_app`. The settings apply to one package, and only if it is
  debuggable, or declares `com.android.graphics.injectLayers.enable`, or the
  build is userdebug.
- A named layer that is not found fails `vkCreateInstance` with
  `VK_ERROR_LAYER_NOT_PRESENT`. That holds for a layer named by the settings
  or the property too.
- Discovery runs once per process, at its first call into the loader. The
  settings list is used when it is not empty, otherwise the property, which is
  read at every `vkCreateInstance`.
- `/data/local/debug` inherits the label `system_data_file`. Under AOSP's
  enforcing policy an app domain may search and `getattr` such a directory
  but not list it, and may `getattr read map` such a file but not `open` or
  `execute` it. So an app cannot discover a layer there at all: the loader
  logs a warning for the directory and goes on, and a process told to load
  the layer cannot create an instance. The route works after `setenforce 0`
  on a userdebug build, or with policy rules for those three permissions.
  Read from the policy sources of `android-14.0.0_r50`. Whether the LineageOS
  build on the headset changes this policy was not checked, and nothing was
  tried on a device.
- With `gpu_debug_layer_app` the loader also searches the native library
  directory and the APK of a second package, through the application's own
  linker namespace. Those files are labelled `apk_data_file`, which apps may
  read and execute. Read as working under the enforcing policy, not tried.
- The browser's GPU process is an ordinary process of the package
  `org.chromium.chrome`, named `org.chromium.chrome:privileged_process0`, so
  `gpu_debug_app org.chromium.chrome` covers it (read from the APK's manifest
  and the launcher source).
- The driver is `vulkan.<ro.hardware.vulkan>.so`, then
  `vulkan.<ro.board.platform>.so`, opened once per process.

| Option | Reaches | Needs |
|---|---|---|
| Layer in the APK, named in `ppEnabledLayerNames` | that app | `lib/arm64-v8a/libVkLayer_GOREVIVAL_yield.so` in the APK and one line of code |
| `/data/local/debug/vulkan` + settings | one named package, its child processes included | userdebug build, adb root, `setenforce 0` or policy rules |
| `/data/local/debug/vulkan` + `debug.vulkan.layers` | every process until reboot | the same; a process that cannot load the file cannot create an instance |
| settings + `gpu_debug_layer_app` naming a helper APK that holds `lib/arm64-v8a/libVkLayer_GOREVIVAL_yield.so` | one named package, its child processes included | userdebug build, adb; no policy change, no image change |
| OpenXR runtime adds the layer | apps that create their instance through `xrCreateVulkanInstanceKHR` | a runtime patch, and the layer findable in the app's process |
| `vulkan.goyield.so` in front of the driver | every process, the browser's GPU process included | a vendor image change and `ro.hardware.vulkan` |

On the OpenXR route: upstream Monado copies the application's
`VkInstanceCreateInfo` in `oxr_vk_create_vulkan_instance` and replaces only
the extension list, so adding a layer name is a few lines. The loader in the
application's process must still find the library, and the runtime's own APK
is not on its search path. It covers neither WebXR in a browser, whose GPU
process creates its own instance, nor apps on the older `XR_KHR_vulkan_enable`.

Recommended:

- **First headset test with our own APKs:** bundle the layer in the APK and
  name it at instance creation. It needs no root, no policy change and no
  settings, and the properties switch it per run:
  `adb shell setprop debug.go.yield.split 8; adb shell setprop debug.go.yield.log 1`.
- **First test with the browser or another unmodified app:** the
  [quick start](#headset-quick-start) below, on the userdebug build.
- **Product:** the wrapper module, stacked with the existing
  [format-list adapter](../format-lists/README.md), off by default. On a user
  build it is the only option here that reaches the browser's GPU process
  without patching the platform. Set `debug.go.yield.proc` or
  `debug.go.yield.notproc` with it so that the compositor stays out. Before it
  ships it needs a headset measurement that the waits help. A 32-bit process
  loads the 32-bit module if `/vendor/lib/hw` has one and the real driver
  otherwise (read in `driver.cpp`).

## Headset quick start

For the userdebug build. **None of these commands has been run on a
headset.** They follow from the loader and policy sources named above.

Install the file. `/data/local` belongs to root, so this needs `adb root`.
Push under another name and rename: `adb push` onto an existing file writes
into the file a running process has mapped. The loader ignores names that do
not end in `.so`.

```sh
adb root
adb shell mkdir -p /data/local/debug/vulkan
adb push out/android/libVkLayer_GOREVIVAL_yield.so /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell chmod 644 /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell mv /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so
adb shell chmod 755 /data/local/debug /data/local/debug/vulkan
adb shell setenforce 0
```

`setenforce 0` lasts until reboot. Without it, apps cannot see the file (see
above).

Set what the layer does. These are read at `vkCreateDevice`, so they can be
changed between runs of an application without touching anything else.

```sh
adb shell setprop debug.go.yield.split 8
adb shell setprop debug.go.yield.every 0
adb shell setprop debug.go.yield.log 1
```

Route A, one package. The settings are read when a process of the package
starts, and they survive a reboot.

```sh
adb shell settings put global enable_gpu_debug_layers 1
adb shell settings put global gpu_debug_app org.chromium.chrome
adb shell settings put global gpu_debug_layers VK_LAYER_GOREVIVAL_yield
adb shell am force-stop org.chromium.chrome
```

`gpu_debug_app` holds one package. The browser and the compositor cannot
both be named, which keeps the layer out of the compositor.

Route B, every process. First the file, then the property, then restart the
clients: a process that used Vulkan before the file was there has already
done its discovery, and its next `vkCreateInstance` fails. Name the process
the layer may act in before the layer is switched on. Everywhere else it is
loaded and inactive.

```sh
adb shell getprop debug.hwui.renderer
adb shell setprop debug.go.yield.proc org.chromium.chrome:privileged_process
adb shell setprop debug.vulkan.layers VK_LAYER_GOREVIVAL_yield
adb shell am force-stop org.chromium.chrome
```

To act in every process except the compositor, leave `debug.go.yield.proc`
unset and use `adb shell setprop debug.go.yield.notproc org.freedesktop.monado`.

If the first command answers `skiavk`, every app draws its windows with
Vulkan and loads the layer as well (inferred; which renderer this build uses
was not checked). With route B every 64-bit process that creates a Vulkan
instance must be able to load the file. A 32-bit process cannot load it and
fails to create its instance. To cover such processes, put
`out/android32/libVkLayer_GOREVIVAL_yield.so` into the same directory under
another name that starts with `libVkLayer` and ends in `.so`; each process
skips the file it cannot open (read in `layers_extensions.cpp`).
`debug.vulkan.layers` and the `debug.go.yield.*` properties are gone after a
reboot. If the settings of route A are present, the loader ignores
`debug.vulkan.layers` in that package.

Check that it loaded:

```sh
adb logcat -d -s GoYield
adb logcat -d -s vulkan | grep -e 'layer directory' -e 'searching for layers' -e GOREVIVAL
```

Every process that created a device through the layer has one line, with its
name and pid:

```
org.chromium.chrome:privileged_process0(4711): device created: active, every=0 split=8
org.freedesktop.monado.openxr_runtime(1234): device created: inactive (process filter: the process name does not contain debug.go.yield.proc "org.chromium.chrome:privileged_process"), every=0 split=8 were asked for
```

No line from a process means it did not load the layer or created no device.
The loader's own lines have the tag `vulkan` (texts read in
`layers_extensions.cpp`): `searching for layers in
'/data/local/debug/vulkan'` when it could list the directory, `failed to
open layer directory '/data/local/debug/vulkan': Permission denied` when the
policy stopped it, and `added global layer 'VK_LAYER_GOREVIVAL_yield' from
library '...'` when it took the layer from a file.

Turn everything off. Clear the names first and remove the file last, so that
no process is told to load a file that is gone.

```sh
adb shell settings delete global enable_gpu_debug_layers
adb shell settings delete global gpu_debug_app
adb shell settings delete global gpu_debug_layers
adb shell "setprop debug.vulkan.layers ''"
adb shell "setprop debug.go.yield.split ''; setprop debug.go.yield.every ''; setprop debug.go.yield.log ''"
adb shell "setprop debug.go.yield.proc ''; setprop debug.go.yield.notproc ''"
adb shell am force-stop org.chromium.chrome
adb shell rm /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so
adb shell setenforce 1
```

To switch only the layer's work off and leave it loaded, set
`debug.go.yield.split` and `debug.go.yield.every` to 0 and restart the
application. Its line then reads `device created: inactive (controls off)`.
