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
set. The values can be changed while an application runs
([Live control](#live-control)). **Nothing here has run on a headset yet.** The tests show that the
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

Read at `vkCreateDevice`. With `debug.go.yield.live` set, three of them are
read again while the device is in use ([Live control](#live-control)).

| Android property | Environment | Meaning |
|---|---|---|
| `debug.go.yield.every` | `GO_YIELD_EVERY` | N: a timestamp after every Nth draw of a render pass (0 = off, max 65535) |
| `debug.go.yield.split` | `GO_YIELD_SPLIT` | K: cut a full-screen draw into K strips (0 or 1 = off, max 64) |
| `debug.go.yield.budget` | `GO_YIELD_BUDGET` | strips one subpass may be given: 1 to 4096. Unset, 0 or not a number is the default: 32, or 2K when K is more than 16. More than 4096 is 4096 |
| `debug.go.yield.live` | `GO_YIELD_LIVE` | 1: the device is active whatever N and K are, and N, K and the budget are read again about twice a second |
| `debug.go.yield.proc` | `GO_YIELD_PROC` | text: active only in a process whose name contains it |
| `debug.go.yield.notproc` | `GO_YIELD_NOTPROC` | text: not active in a process whose name contains it |
| `debug.go.yield.log` | `GO_YIELD_LOG` | 1: a summary line per 120 frames and at device destruction |
| none | `GO_YIELD_LIVE_FILE` | with live set: path of a file that holds `every split` or `every split budget`. The file is read in place of the three controls |
| none | `GO_YIELD_LIVE_MS` | with live set: milliseconds between two readings, 1 to 60000, default 500. For the tests |

The environment variable wins when it is set and not empty. A value that an
environment variable gives cannot be changed from outside the process, so a
live sweep with properties needs `GO_YIELD_EVERY`, `GO_YIELD_SPLIT` and
`GO_YIELD_BUDGET` unset. The last two rows have no property: they exist for
the tests off the headset.

The process name is the first string of `/proc/self/cmdline`, read again at
every `vkCreateDevice`. In an Android app process that is the process name
from the manifest, for example `org.chromium.chrome:privileged_process0` for
the browser's GPU process (read from the browser's manifest, not seen on a
headset). The test is a case-sensitive substring test. An empty value sets no
condition. With both set, a process has to pass both. If a condition is set
and the name cannot be read, the layer is inactive. A property value holds at
most 91 characters.

The layer is inactive for a device when N, K and live are all off, when the
process conditions rule the process out, when the driver lacks a function the
layer needs, and when no queue family has timestamps. For an inactive device
`vkGetDeviceProcAddr` returns the next layer's own pointers for everything
except itself and `vkDestroyDevice`, so the application calls the driver
directly. On the rig the driver's command stream is then word for word the
one without the layer (measured with the controls off and with each of the
two process conditions). Whether a device is active is decided once. A device
created inactive stays inactive, also when `debug.go.yield.live` is set
afterwards.

### Log lines

Log lines have the logcat tag `GoYield` and start with the process name and
the pid. On a PC they go to stderr after `GoYield: `. There are four kinds.

One line at every `vkCreateDevice`, whatever `debug.go.yield.log` says:

```
<process>(<pid>): device created: active, every=<N> split=<K> budget=<B> live=<0 or 1> t=<ns>
<process>(<pid>): device created: inactive (controls off)
<process>(<pid>): device created: inactive (<reason>), every=<N> split=<K> were asked for
<process>(<pid>): device created: inactive (<reason>), every=<N> split=<K> live=1 were asked for
```

The reasons are `process filter: the process name does not contain
debug.go.yield.proc "<text>"`, `process filter: the process name contains
debug.go.yield.notproc "<text>"`, `process filter: the process name could not
be read`, `the driver lacks <function>`, `no queue family has timestamps` and
`the instance of this device is not known`.

One line at every change of a live device's values, whatever
`debug.go.yield.log` says, and with `debug.go.yield.log` set one line every
120 frames and one when the device is destroyed. A device the layer is
inactive for writes the last of these too, with every counter 0; with
`debug.go.yield.log` set in the every-process route each process writes one.
The three have the same fields:

```
<process>(<pid>): changed every=<N> split=<K> budget=<B> t=<ns> submits=<n> presents=<n> draws=<n> stamps=<n> queries=<n> split_draws=<n> strips=<n> unstamped:<reasons> uncut:<reasons>
<process>(<pid>): running every=<N> split=<K> budget=<B> t=<ns> submits=...
<process>(<pid>): device destroyed every=<N> split=<K> budget=<B> t=<ns> submits=...
```

- `every`, `split` and `budget` are the values in force when the line is
  written. On a `changed` line they are the new values. `budget` is the
  number of strips in force, also when it is the default for that `split`.
- `t` is `CLOCK_MONOTONIC` in nanoseconds (`clock_gettime`), read when the
  line is written. The `device created: inactive` lines have no `t`.
- The counters count from the creation of the device and only grow, so the
  difference of two lines is what happened between them. A frame is a present
  when the device presents and a queue submit otherwise.
- `unstamped:` and `uncut:` count, by reason, the draws that needed a wait and
  did not get one and the candidate draws that were not cut (`blend=4`,
  `secondary=4`, `query=4`, `exhausted=35`, `budget=128`, ...), or say `none`.
  The reasons are listed in `yield_logic.h`.

One line of each kind, from a run of `yieldtest --case one --frames 125` on
lavapipe with `GO_YIELD_LIVE=1`, `GO_YIELD_LOG=1` and a live file that went
from `0 0` to `0 8` before frame 2 and to `4 8 64` before frame 124:

```
GoYield: yieldtest(4975): device created: active, every=0 split=0 budget=32 live=1 t=16781031554266
GoYield: yieldtest(4975): changed every=0 split=8 budget=32 t=16781070987289 submits=4 presents=0 draws=2 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none
GoYield: yieldtest(4975): running every=0 split=8 budget=32 t=16781566036515 submits=120 presents=0 draws=118 stamps=812 queries=812 split_draws=116 strips=928 unstamped: none uncut: none
GoYield: yieldtest(4975): changed every=4 split=8 budget=64 t=16781626885185 submits=127 presents=0 draws=124 stamps=854 queries=854 split_draws=122 strips=976 unstamped: none uncut: none
GoYield: yieldtest(4975): device destroyed every=4 split=8 budget=64 t=16781636408690 submits=129 presents=0 draws=125 stamps=861 queries=861 split_draws=123 strips=984 unstamped: none uncut: none
```

The line of a device that is not live, the two lines of a device with the
controls off and `GO_YIELD_LOG=1`, and the lines of the two process
conditions:

```
GoYield: yieldtest(4999): device created: active, every=0 split=8 budget=32 live=0 t=16781672136210
GoYield: yieldtest(5011): device created: inactive (controls off)
GoYield: yieldtest(5011): device destroyed every=0 split=0 budget=32 t=16781791559074 submits=0 presents=0 draws=0 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none
GoYield: yieldtest(5023): device created: inactive (process filter: the process name does not contain debug.go.yield.proc "chrome"), every=0 split=8 were asked for
GoYield: yieldtest(5035): device created: inactive (process filter: the process name contains debug.go.yield.notproc "yieldtest"), every=0 split=0 live=1 were asked for
```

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
  before that render pass begins, which is outside any pass. A recording of a
  live device that began with N and K both 0 creates and resets nothing.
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
- the subpass still has strips left. A subpass gets at most as many strips as
  the budget says (`debug.go.yield.budget`); the first cut of a subpass is
  made whatever K and the budget are. When the control is not set the budget
  is 32 strips, or 2K strips when K is more than 16. Up to K=16 that cuts as
  many candidates of a subpass as fit into 32 strips (four at K=8, two at
  K=16), above K=16 the first two. The rest are counted as `budget`.

The budget exists because the vertex count does not tell a full-screen pass
from a small quad, and a user interface draws many small quads in one pass.
Measured on the rig with 40 full-screen `vkCmdDraw(3)` in one 1024x1024 pass
and K=8:

| Budget | Draws in the pass | What the driver wrote |
|---|---|---|
| no layer | 40 | one run, 1,618 command words in 95 buffers |
| 32, the default at K=8 | 68 (4 draws cut), 31 waits | one run, 3,966 words in 129 buffers |
| 64 | 96 (8 draws cut), 63 waits | a binning run without waits and five tiled runs with 63 waits each, 28,385 words in 919 buffers |
| none (before the budget existed) | 320 | binning runs and tiled runs, 113,992 words in 2,508 buffers |

So with a budget of 64 a pass of this shape crosses the draw count at which
the driver starts to tile (between 80 and 96 draws at this size, see below),
and the binning run has no waits. With 32 it does not. That is why the
default is 32 wherever 32 strips are at least two cuts. The version of this
layer before the control existed had a fixed budget of 32; up to K=16 the
default records the same commands as that version did. Measured on the rig
against the layer of commit `6ca07dd`, same test program and driver: eleven
runs with K up to 16 (`one`, `mixed`, `static`, `blended`, `clobber` and
`eyes` at K=8, `strips` with N=4 alone, `many` with 4 draws at K=8 and with
40 draws at K=4, 8 and 16) gave the same command stream, word for word. At
K=32 `one` is the same and `eyes` is not: 64 strips now, 32 then.

Above K=16 the default is 2K, because a stereo pass can have two full-screen
draws, one per eye, and with 32 strips only the first would be cut. Measured
on the rig with case `eyes` (two draws, the left half and the right half of
a 1024x1024 target) and K=32: with the default budget, which is 64 at this
K, both are cut, 64 draws with 63 waits in one run, 5,146 words in 85
buffers; with `GO_YIELD_BUDGET=32` the second is refused, 33 draws with 31
waits, 3,233 words in 53 buffers; without the layer 2 draws, 876 words in 20
buffers.

The price of that is paid by a pass with many full-screen candidates at K
above 16. Measured on the rig, 40 candidates at K=32: with the default two
are cut, the pass has 102 draws and the driver tiles it, a binning run
without waits and tiled runs with 63 waits each, 28,559 words; with
`GO_YIELD_BUDGET=32`, which is what the layer of commit `6ca07dd` did, one is
cut, 71 draws with 31 waits in one run, 3,981 words. For such content set
`debug.go.yield.budget 32`.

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

### Live control

With `debug.go.yield.live` set to 1 at `vkCreateDevice`, the values N, K and
budget can be changed while the application runs, so one launch covers a
sweep.

- The device is active even when N and K are both 0. It has every hook that
  split mode has (on the rig 27 of the driver's 138 device commands, the same
  as with K=8), and pipelines and shader modules are prepared as in split
  mode: a candidate pipeline with a static scissor gets
  `VK_DYNAMIC_STATE_SCISSOR` at creation. A pipeline created while K was 0 is
  therefore cut once K is set.
- The three values live in one atomic word (for the budget, what the control
  says, so that a budget that was never set goes on following K). A
  recording takes them when it begins (`vkBeginCommandBuffer`) and keeps
  them to its end. A change applies
  to command buffers begun after it. A command buffer recorded before a change
  and submitted after it is submitted as it was recorded, and no render pass
  is recorded under two settings.
- The values are read again only in the hooks of `vkQueueSubmit` and
  `vkQueuePresentKHR` (and `vkQueueSignalReleaseImageANDROID` in the driver
  module). The hook compares `CLOCK_MONOTONIC` with the time of the last
  reading and returns unless 500 ms have passed. Then one thread reads the
  three properties, or the file; a thread that finds another one reading goes
  on without waiting. The thread that reads tests the interval a second time
  after it has taken the flag, so two threads that submit on two queues at
  the same moment make one reading, not two (`LivePoll` in `yield_logic.h`).
  No lock is taken for this. Nothing on a recording path reads a property, a
  file or the clock: the code that records only loads the values its
  recording took at its start.
- A reading that finds other values stores them and writes one `changed`
  line with the new values, the time and the counters so far. Setting the
  budget to the number the default already gives is stored and writes no
  line: nothing that is recorded changes. The queue submit
  or present that did the reading is already counted on that line. Draws are
  counted when their recording ends, so the draws of a recording that was
  open at the change are counted after the line.
- The query pool of a command buffer is created when a recording that has N
  or K set first begins a render pass, and it is reset in such recordings
  only. A recording with both at 0 creates and resets nothing. When K grows
  from 0 the first cut may need more queries than the first pool has; that
  draw is left whole and counted as `exhausted`, and the next recording has a
  larger pool, as in the [Queries](#queries) rules.
- The live file holds two or three decimal numbers separated by blanks, tabs
  or line ends: `every split` or `every split budget`. A budget that is left
  out leaves the budget control as it is: set to its number, or not set and
  following K. A budget of 0 unsets it. A file that cannot be read, is empty,
  or holds anything else changes nothing. Write the
  new text to another name and rename it over the file, so that it is never
  read half written.

What a live device costs while N and K are both 0, measured on the rig
against a run without the layer:

- `gpuchunk --shape one`, which sets its own scissor: 100 submissions, 67,156
  command words in both runs, word for word the same. The driver module
  wrapper gives the same result.
- `yieldtest --case static`, whose pipeline has a static scissor: 5
  submissions of 177 to 850 words, 3,577 command words in both runs. The
  words differ in that the scissor arrives as dynamic state: 4 of the 5
  pipelines are created with a dynamic scissor (2 without the layer) and the
  layer records one `vkCmdSetScissor` before the draw. No query pool, no
  reset and no timestamp is recorded, and the pass has no wait.

So the idle cost in the command stream is zero words per submission in both
programs. What remains is on the CPU: the layer's hooks run on those 27
commands. That was not timed.

How often the controls are read, measured on the rig with a stand-in for
`__system_property_get` that logs every call (`gpuchunk --shape one`, 4 s at
60 frames per second, `debug.go.yield.live` given as a property): ten calls
at `vkCreateDevice` (the seven controls, then the three values again), then
one reading of the three values 573, 1,089, 1,590, 2,106, 2,606, 3,123,
3,623 and 4,139 ms later, 34 calls in all over 242 submissions. In the same run the stand-in's values went from
0/0 to K=8, back, and to N=4 with a budget of 16. That gave three `changed`
lines, the last with `budget=16`, and the waits the file gives: one draw
without waits per submission before, eight draws with seven waits while K
was 8, one draw without waits after. The stand-in is not Android's property
service.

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

`out/android/yieldtest` is the program of the
[picture-hash test](#picture-hash): an arm64 position-independent executable
for `/system/bin/linker64` that needs `libvulkan.so`, `libc.so`, `libm.so`
and `libdl.so` and has the C++ library linked in. The suite checks that with
`readelf`. The program was not run on Android.

Last run: **160 passed, 0 failed** in 155 s, with NDK r28c and API 28: 84
host checks, 71 rig checks and 5 checks of the Android files.

Without the rig the suite has the 84 host checks and the checks of the
Android files. That is what the workflow
`.github/workflows/yield-layer.yml` runs. The workflow has not run on GitHub.
Its build, check and collect steps were run here by hand on a copy of the
repository: with an NDK copy without the 32-bit ARM libraries **87 passed,
0 failed** in about 50 s, and with one that has them **89 passed, 0 failed**
in about 70 s. The NDK copies used here have no `source.properties`, so the `ndk`
line of `yield-layer-build.txt` was empty in these runs.

`yieldtest` ends with exit status 0 when its run finished, 1 when it failed
and 2 when its arguments were wrong. `yieldtest --help` prints the usage.

### Host: real loader, lavapipe, validation layers below this layer

| Check | Result |
|---|---|
| unit tests of `yield_logic.h` | 624 checks, 0 failed. Among them: four threads ask `LivePoll` for 300 ms at an interval of 2 ms; never two read at once, every reading is at least an interval after the one before, and a caller whose clock reading is older than the last reading does not read |
| 17 cases x 5 settings (every/split 0/0, 4/0, 0/8, 1/8, 3/64) | image hash equal to the run without the layer, no validation message, clean teardown |
| split count, `one`, K=8, 4 frames | `stamps=28 queries=28 split_draws=4 strips=32` |
| multiview, two views | `stamps=28 queries=56` |
| blended pipeline after an opaque one | `split_draws=4 strips=32 unstamped: none uncut: blend=4` |
| four threads recording at once | `draws=2048 stamps=640 queries=640` |
| pool exhaustion | `unstamped: exhausted=878` |
| 40 candidate draws in one pass, K=8, 4 frames | `split_draws=16 strips=128 unstamped: none uncut: budget=144` |
| the same with `GO_YIELD_BUDGET=64` | same image, `split_draws=32 strips=256 unstamped: none uncut: budget=128` |
| two full-screen draws in one pass (`eyes`), K=32, 4 frames | same image, `split_draws=8 strips=256 unstamped: none uncut: none`: both cut |
| the same with `GO_YIELD_BUDGET=32` | same image, `split_draws=4 strips=128 unstamped: none uncut: budget=4`: the second refused |
| `eyes` at 512x2048, K=64, 4 frames | `budget=128`, same image, `split_draws=7 strips=448 unstamped: none uncut: exhausted=1`: both cut in every frame but the first, where the query pool is still 64 |
| the same with `GO_YIELD_BUDGET=64` | same image, `split_draws=4 strips=256 unstamped: none uncut: budget=4`: the second refused |
| `GO_YIELD_BUDGET` 1, 32, 4096, 0, 99999, `many` at K=8 | `budget=` 1, 32, 4096, 32, 4096, 32 on the device line |
| no budget set, K = 2, 8, 16, 17, 32, 64 | `budget=` 32, 32, 32, 34, 64, 128 on the device line |
| command buffer freed every frame, 30 frames of 100 draws, N=1 | `unstamped: exhausted=35` |
| the same with two views, one draw, K=64 | `split_draws=29 strips=1856 unstamped: none uncut: exhausted=1` |
| teardown from an exit handler, layer alone, K=8 | exit status 0, `device destroyed` logged, `teardown done` |
| `GO_YIELD_PROC` naming this process, `GO_YIELD_NOTPROC` naming another | `device created: active, every=0 split=8 budget=32 live=0`, 4 draws cut |
| `GO_YIELD_PROC` naming another process, `GO_YIELD_NOTPROC` naming this one, both | `device created: inactive (process filter: ...`, nothing counted, same image |
| 250 frames with the log on | `running` lines at `submits=120` and `submits=240` |
| log lines | every line the layer logged in these checks (1,115 in the last run) starts with the process name and pid |
| controls off | `device created: inactive (controls off)` |
| controls off, `GO_YIELD_LOG=1` | that line and `device destroyed every=0 split=0 budget=32 ... submits=0 presents=0 draws=0 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none` |
| `yieldtest --help`; an unknown argument; an unknown case; `--case` without a value; a run without a Vulkan driver; a good run | exit status 0, 2, 2, 2, 1, 0; the usage text four times, an `error` line four times |
| negative control: layer built without its query reset | 28 validation messages, so the validation layers do see the layer's calls |

A live layer, its values changed through `GO_YIELD_LIVE_FILE` while the
program draws, read again every millisecond (`GO_YIELD_LIVE_MS=1`):

| Check | Result |
|---|---|
| live, N and K 0, all 17 cases | `device created: active, every=0 split=0 budget=32 live=1`, image as without the layer, `stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none`, no validation message |
| 16 cases (all but `threads`), 8 frames, a change before each of frames 1 to 7: 0/8, 0/0, 4/0, 1/8, 3/64 with budget 128, 0/0, 0/32 with budget 32 | the image read back after every frame equals that frame of the run without the layer; 7 `changed` lines; no validation message |
| `one`, 6 frames: 0/0, K=8 before frame 2, 0/0 before frame 4, N=4 before frame 5 | `changed` lines at `submits=4 draws=2` (nothing stamped), `submits=7 draws=4 stamps=14 split_draws=2 strips=16`, `submits=9 draws=5`; `device destroyed every=4 split=0 ... submits=11 draws=6 stamps=14` |
| the same run | the five lines carry rising `t` values |
| the same run with `GO_YIELD_LOG=0` | 3 `changed` lines, no `running` or `device destroyed` line |
| K 0 to 8 before frame 2 is recorded, 4 frames | `split_draws=2 strips=16`: frames 2 and 3 cut |
| the same, frame 2 recorded first, then the change, then its submit (`--late`) | `split_draws=1 strips=8`: frame 2 stays as recorded, same image |
| pipelines created while K was 0, K=8 from frame 2: `static`, `mixed` | `split_draws=2 strips=16` and `split_draws=8 strips=64`, same image |
| K 0 to 64 under two views (first cut needs 126 queries, the pool has 64) | `stamps=189 queries=378 split_draws=3 strips=192 unstamped: none uncut: exhausted=1`, same image |
| `eyes`, 7 frames, live file `0 8`, `0 32`, `0 32 32`, `0 8`, `0 32`, `0 32 0` before frames 1 to 6 | `changed` lines with split and budget 8 and 32, 32 and 64, 32 and 32, 8 and 32, 32 and 32, 32 and 64: a budget that was never set follows K, a third number sets it, two numbers leave it set, a third number of 0 unsets it. Same image, `split_draws=10 strips=224 unstamped: none uncut: budget=2` |
| `eyes`, 4 frames, live file `0 8`, `0 8 32`, `0 32` | two `changed` lines, `split=8 budget=32` and `split=32 budget=32`: setting the budget to what the default gives writes no line and is kept. `split_draws=5 strips=64 unstamped: none uncut: budget=1` |
| live file unreadable, then `junk`, then `8`, then `0 0`; K=8 from the control | no change until `0 0`: one `changed` line, `split_draws=3 strips=24` before it |
| live file `no numbers here`, `junk`, `8`, `0 0 7 7`, then `0 0`; budget 16 from the control | one `changed` line, `budget=16` kept, `split_draws=4 strips=32` before it |
| `GO_YIELD_LIVE=0` with a live file that says `0 8` | `device created: inactive (controls off)` |
| live with `GO_YIELD_PROC` naming another process | `device created: inactive (process filter: ...), every=0 split=0 live=1 were asked for`, no `changed` line |
| four threads record while a fifth rewrites the file every 2 ms, 3 runs | image as without the layer, no validation message, 652 changes read in the last run. The four threads record at once and submit one at a time (the test program locks its queue), so this run does not put two threads into the reading at once; the unit test of `LivePoll` above does |
| interval left at its default, a change 20 ms and 600 ms after the device was created | the second is read; no reading sooner than 500 ms |

`yieldtest --all`, as the [picture-hash test](#picture-hash) on the headset
runs it:

| Check | Result |
|---|---|
| four runs: no layer; `--layer` at every/split 0/8, 4/0, 1/8 | 17 lines each, all `ok`, exit status 0, the same hash per case in all four, the layer's counters on every line of the three `--layer` runs |
| one line of the 0/8 run | `case=eyes hash=cb64a3f3 every=0 split=8 budget=32 submits=6 presents=0 draws=8 stamps=60 queries=60 split_draws=8 strips=64 unstamped: none uncut: none ok` |
| `--layer` with `GO_YIELD_PROC` naming another process; with no control set | `layer inactive (process filter: ...) ok` on 17 lines; `case=one hash=b336900b layer inactive (controls off) ok` |
| `--layer` where the loader has no such layer | 17 lines `FAILED the loader does not list VK_LAYER_GOREVIVAL_yield ...`, exit status 1 |
| the six lines of the [picture-hash block](#picture-hash), taken from this file, with `adb shell "..."` run as `sh -c "..."` and the program's path replaced | with a driver: `17 of 17 lines ok` four times and `same pictures` three times; without a Vulkan driver: `0 of 17 lines ok` four times and no `same pictures` line |

The cases are one, strips, static, mixed, blended, multiview (two sizes),
secondary, indexed, twopass, reuse, query, threads, clobber, clobbersec, many
and eyes. The exit-handler check runs without the validation layers, because
they crash in that teardown by themselves (exit status 139 with only the
validation layer loaded).

Sanitizer builds of the layer, the test program and the unit tests, run by
hand on lavapipe with the source as it is now, not part of the suite:

- AddressSanitizer+UBSan: the unit tests; the 8-frame sweep above for one,
  static, mixed, multiview, secondary, clobber, many, eyes and reuse; the
  pool growth from K=0; the `--late` run; the two budget runs above; two runs
  of four threads with the file rewritten every 2 ms; and `--all --layer` at
  K=32 and at N=1 with K=64. No report.
- ThreadSanitizer: the unit tests, no report. Three runs of four threads
  recording while the file is rewritten every 2 ms (445 to 474 changes read
  per run): two warnings per run, both inside lavapipe and also there
  without the layer; none names the layer.

Before the live control, an AddressSanitizer+UBSan build ran eleven runs
with no report: clobber, clobbersec, many, mixed, secondary, threads, reuse,
strips and multiview with a command buffer per frame, and the exit handler
with the controls on and off. That was not repeated.

### Rig: the headset's driver under qemu, reading its command stream

Nothing is rendered on the rig. `test/dump.py waits` lists, per run of a
pass's draws, the draws after which the stream waits for idle, and
`test/dump.py scissors` the scissor rectangle the GPU holds at each draw.
The process name on the rig is the path of the test program. The rig cannot
set Android properties for the layer, so these checks use the environment
variables, and the live checks the live file. `test/dump.py words` counts the
command words per submission. The rig's `libvulkan.so` (`test/chainvk.cpp`)
puts the layer in every chain (`CHAIN_LAYER`), or, for the checks of
`yieldtest --layer`, lists it and loads it only when the program names it
(`CHAIN_FIND`), failing `vkCreateInstance` with `VK_ERROR_LAYER_NOT_PRESENT`
for a name it does not have, as Android's loader does.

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
| 40 candidate draws in one 1024x1024 pass, K=8 | `draws=68 waits_after=[1..31]`, one run, `split_draws=16 strips=128 uncut: budget=144`, 3,966 words in 129 buffers |
| the same with `GO_YIELD_BUDGET=64` | a binning run of 96 draws without waits, then five tiled runs with `waits_after=[1..63]`, `split_draws=32 strips=256 uncut: budget=128`, 28,385 words in 919 buffers (1,618 in 95 without the layer) |
| 40 candidate draws at K=32: default budget (64); `GO_YIELD_BUDGET=32` | a binning run of 102 draws without waits and tiled runs, `split_draws=8 strips=256 uncut: budget=152`, 28,559 words; `draws=71 waits_after=[1..31]`, one run, `split_draws=4 strips=128 uncut: budget=156`, 3,981 words |
| two full-screen draws in one 1024x1024 pass (`eyes`), K=32, default budget (64) | `draws=64 waits_after=[1..63]`, one run, `split_draws=8 strips=256 uncut: none`, 5,146 words in 85 buffers (876 in 20 without the layer) |
| the same with `GO_YIELD_BUDGET=32` | `draws=33 waits_after=[1..31]`, `split_draws=4 strips=128 uncut: budget=4`, 3,233 words in 53 buffers |
| log, `one`, K=8 | `running` lines at `submits=120`, 240, 360, 480, 600 |
| live, N and K 0, against no layer, `one` | 100 submissions, 67,156 command words, byte-identical; `device: 138 commands, 27 of them answered by the layer`, as with K=8 |
| live, N and K 0, static scissor | 3,577 command words in 5 submissions, as without the layer; 4 of 5 pipelines dynamic; no query pool, reset or timestamp; `draws=1 waits_after=[]` |
| live, `one`, 6 frames: 0/0, K=8 before frame 2, 0/0 before frame 4, N=4 before frame 5 | per submission `draws=1` no waits, the same, `draws=8 waits_after=[1..7]` twice, `draws=1` no waits twice; the same `changed` lines as on the host |
| the same run | the query pool is created after 3 submits, one pool, reset in 3 recordings (frames 2, 3 and 5) |
| live, `strips` n=16: 0/0, N=4, N=1, 0/0 | `waits_after=[]`, `[4,8,12]`, `[1..15]`, `[]`, `[]` |
| live, frame 2 recorded before the change to K=8 and submitted after it | frames 0 to 2 `draws=1` no waits, frame 3 `draws=8 waits_after=[1..7]` |
| live, static-scissor pipeline created while K was 0, K=8 from frame 2 | frames 2 and 3 `draws=8 waits_after=[1..7]` |
| `yieldtest --all` and `--all --layer` (K=8) through the stand-in loader | 17 lines each, all `ok`, the layer loaded because the program named it, active in every case, its counters on each line |
| `--all --layer` with no layer for the loader to find | 17 lines `FAILED the loader does not list ...`, exit status 1 |
| teardown from an exit handler, controls off and K=8 | runs to `teardown done` |
| wrapper module, controls off | the same commands as the driver alone |
| wrapper module | `one` K=8, `strips` N=4, multiview, blended, reuse, clobber, the exit handler and the process filter give the same lines as the layer |
| wrapper module, live, N and K 0, `one` | the same commands as the driver alone |
| wrapper module, live, K 0 to 8 before frame 2 | frames 2 and 3 `draws=8 waits_after=[1..7]`, one `changed` line |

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
  before it. That includes every candidate after a subpass has used its
  budget of strips. Set N as well.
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
- The live control was exercised through the live file and the environment.
  Reading the properties again uses the same function as the first reading.
  It was tried by hand on the rig with a stand-in for
  `__system_property_get` (see [Live control](#live-control)) and never on
  Android.
- No test has two threads submit to one device at the same moment. That two
  such threads make one reading is tested on `LivePoll` alone, with four
  threads that ask as fast as they can.
- A live device with N and K at 0 still has the layer's hooks on 27 device
  commands and gives static-scissor candidate pipelines a dynamic scissor.
  The command stream had the same number of words in the two programs
  measured; the CPU time of the hooks was not measured.
- Whether a device is live is fixed when it is created. Setting
  `debug.go.yield.live` afterwards does nothing until the application creates
  a new device.
- A change reaches a device at its next queue submit or present after the
  interval. An application that stops submitting keeps its old values, and a
  command buffer that is recorded once and submitted many times keeps the
  values it was recorded with.
- The counters on a `changed` line are those of recordings that had ended by
  then. Draws of a recording that was open at the change are counted on the
  next line, although they were recorded with the old values.
- The budget is counted in strips, not in draws of the pass, so a larger
  budget, or the default above K=16, can take a pass with many full-screen
  candidates over the draw count at which the driver starts to tile. Measured
  on the rig: 40 candidates, K=8, a budget of 64: 96 draws, a binning run
  without waits and five tiled runs, 28,385 command words against 3,966 with
  the default of 32. The same 40 candidates at K=32 with the default, 64
  there: 102 draws, tiled, 28,559 words against 3,981 with
  `debug.go.yield.budget 32`.
- With the default budget and K up to 16 only as many candidates of a
  subpass are cut as fit into 32 strips, and at K above 16 the first two. A
  stereo pass with one full-screen draw per eye is cut whole at every K; a
  pass with more full-screen layers is not. `uncut: budget=` counts what was
  left.
- `out/android/yieldtest` was built and its ELF header and needed libraries
  were checked. It was not run on Android. The rig runs the same binary under
  qemu with stand-in libraries, and its hashes there are of memory nothing
  was drawn into.
- On Android `yieldtest --all` reads the layer's counters by taking over the
  process's log output (`__android_log_set_logger`, Android 11 and later).
  That path was run on the rig against a stand-in `liblog` with that
  function, not against Android's.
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
  host a client with two devices, or Dawn, which then sees Vulkan 1.0. Its
  way of finding a layer the program names (`CHAIN_FIND`) follows what was
  read in Android's loader; it is not that loader.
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
- A program that is not an app, such as `yieldtest` started from `adb shell`,
  gets the layer by naming it in `ppEnabledLayerNames`. Read in the same
  sources: the loader searches `/data/local/debug/vulkan` when
  `GraphicsEnv::isDebuggable()` holds (`layers_extensions.cpp` lines 479 to
  486), which is true in every process of a userdebug or eng build
  (`GraphicsEnv.cpp` lines 156 to 171, `ANDROID_DEBUGGABLE` from
  `libs/graphicsenv/Android.bp` lines 53 to 58) and otherwise in a dumpable
  process. A process without an application linker namespace opens the file
  with plain `dlopen` (`layers_extensions.cpp` lines 128 to 160). A name that
  was not found fails `vkCreateInstance` with `VK_ERROR_LAYER_NOT_PRESENT`
  (`api.cpp` lines 669 to 674). The global settings do not apply to such a
  program: they are read in `GraphicsEnvironment.java` when an app process
  starts. After `adb root` a shell runs in the domain `su`
  (`packages/modules/adb/apex/adbd.rc` line 1), which the policy of a
  userdebug build makes permissive (`system/sepolicy/private/su.te` line 27),
  so such a program can read the directory also while the device enforces.
  Executables in `/data/local/tmp` get the linker's unrestricted default
  namespace (`system/linkerconfig/contents/configuration/baseconfig.cc` line
  85). Not tried on a device.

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
  `adb shell /system/bin/toolbox setprop debug.go.yield.split 8` and
  `adb shell /system/bin/toolbox setprop debug.go.yield.log 1`.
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
headset.** They follow from the loader, policy and tool sources named in this
file.

Every command is typed on the PC, in a POSIX shell. With more than one device
attached, name the headset first, for example
`export ANDROID_SERIAL=PACIFICRAM` for the lab's RAM image.

How the programs on the headset are called:

- The file tools are called as `/system/bin/toybox <name>` and `setprop` as
  `/system/bin/toolbox setprop`. The lab's Android 14 guest keeps only named
  entries of `/system/bin`. `toybox`, `toolbox`, `sh`, `cmd`, `getprop`,
  `logcat`, `settings` and `am` are among them; `setprop`, `mkdir`, `chmod`,
  `mv`, `rm`, `ls`, `id`, `grep`, `getenforce` and `setenforce` are not (read
  in `platform/pacific/linux44/stage_framework.py` lines 25 to 31 and 91).
  The lab's `grep: inaccessible or not found` is the shell's message for an
  entry that is not there; a full path to it fails the same way (inferred).
- In Android 14 `setprop` and `getprop` are tools of `toolbox`, and `mkdir`,
  `chmod`, `mv`, `rm`, `ls`, `id`, `getenforce` and `setenforce` are tools of
  `toybox` (read in `system/core/toolbox/Android.bp` lines 58 to 65 and
  `external/toybox/Android.bp` lines 142 to 148 and 248 to 381 of
  `android-14.0.0_r50`). `toybox` has no `setprop`. So the long spelling
  also works on a full image, where the links exist.
- `/system/bin/settings` and `/system/bin/am` are shell scripts that run
  `cmd settings "$@"` and `cmd activity "$@"` and find `cmd` through `PATH`
  (read in `frameworks/base/cmds/settings/settings.sh` line 2 and
  `cmds/am/am.sh` line 4), so the blocks call `/system/bin/cmd settings` and
  `/system/bin/cmd activity` themselves.
- Nothing is piped into `grep` on the headset. Where output is filtered, the
  filter runs on the PC.

On the lab's RAM image `adb shell` is the shell of the recovery environment
that started the guest, not a shell of the guest. That environment has `sh`,
`toolbox` and `toybox` and neither `cmd` nor `logcat`
(`platform/pacific/linux44/lineage_lab.py` lines 34 and 299 to 309), and its
Binder is not the guest's (`platform/pacific/linux44/ACTIVITIES.md` lines 67
to 71). The two share `/data` (`framework-loop.c` line 300) and the property
area (`app/APP-PROCESS.md` lines 32 to 33). From this it is inferred, not
tried, that there the lines with `adb push`, `toybox` and `toolbox setprop`
work as written, and that the lines that call `/system/bin/cmd`,
`/system/bin/logcat` or `yieldtest-arm64` have to run inside the guest: put
the part after `adb shell` into the script the lab's launcher runs
(`/data/local/tmp/apptest/run`, started by `launch-N`, output in `log-N`:
`framework-loop.c` lines 365 to 390).

The recommended route is the first one below: the file in
`/data/local/debug/vulkan` and three global settings that name one package.
Only processes of that package load the layer. The compositor is another
package and stays without it.

### Files

The workflow `.github/workflows/yield-layer.yml` builds the files, runs the
host checks and uploads the files to the pre-release with the tag
`prism-dawn-1` of this repository. The workflow has not run on GitHub yet;
its steps were run by hand (see [Build and test](#build-and-test)).

| File on the release | Contents |
|---|---|
| `libVkLayer_GOREVIVAL_yield.so` | the layer for arm64-v8a (`out/android/libVkLayer_GOREVIVAL_yield.so` of a build) |
| `libVkLayer_GOREVIVAL_yield-armv7.so` | the layer for armeabi-v7a (`out/android32/libVkLayer_GOREVIVAL_yield.so`); only when the runner's NDK has the 32-bit libraries |
| `yieldtest-arm64` | the program of the [picture-hash test](#picture-hash) (`out/android/yieldtest`) |
| `yield-layer-build.txt` | the commit, the NDK version, the run, and the output of the host checks |
| `SHA256SUMS-layer` | the SHA-256 of each file above |

Download them into one empty directory and check them there. The first
command is run in a checkout of this repository, the others in the
directory:

```sh
gh release download prism-dawn-1 --dir /abs/yield-files --pattern 'libVkLayer_GOREVIVAL_yield*.so' --pattern yieldtest-arm64 --pattern yield-layer-build.txt --pattern SHA256SUMS-layer
cd /abs/yield-files
sha256sum -c SHA256SUMS-layer
tail -n 1 yield-layer-build.txt
```

Every line of the third command must end in `OK` (on macOS:
`shasum -a 256 -c SHA256SUMS-layer`). The last command prints the result of
the host checks of that build and must say `0 failed`. All blocks below are
run in that directory.

### PREFLIGHT

Nothing here changes the headset, except that `adb root` restarts the adb
daemon.

```sh
adb shell /system/bin/getprop ro.build.type
adb shell /system/bin/getprop ro.debuggable
adb root
adb wait-for-device
adb shell /system/bin/toybox id -u
adb shell /system/bin/toybox getenforce
```

The answers must be `userdebug` (or `eng`), `1`, `0`, and `Permissive` or
`Enforcing`. Write the last answer down the first time after a boot: INSTALL
and REMOVE ask for it. Once INSTALL's `setenforce 0` has run it reads
`Permissive` whatever it was before.

- Another build type, or `ro.debuggable` not `1`: stop. On a user build the
  loader does not search `/data/local/debug/vulkan` for an app that is not
  debuggable (`GraphicsEnv.cpp` lines 156 to 171), and the three settings are
  ignored unless the app is debuggable or declares
  `com.android.graphics.injectLayers.enable` (`GraphicsEnvironment.java`
  lines 299 to 305). The package then starts without the layer: no `GoYield`
  line and no error. Use the layer-in-the-APK route of
  [Deployment](#deployment-on-android-14).
- `adb root` is refused, or the fifth command answers `2000`: stop. This
  shell cannot create `/data/local/debug`, because `/data/local` belongs to
  root with mode 0751 (`system/core/rootdir/init.rc` line 823; on the lab's
  RAM image `platform/pacific/linux44/lineage.rc` line 19). The lab saw
  uid 2000 in `adb shell` (`platform/pacific/linux44/LINEAGE.md` line 50),
  and whether `adb root` works on that image is not known. If it
  does not, the directory has to be made by the lab's root side before
  INSTALL.
- `Enforcing`: INSTALL and REMOVE have one more block each. The lab's RAM
  image boots permissive (`platform/pacific/linux44/lineage_lab.py` line
  240).

### INSTALL

```sh
adb root
adb wait-for-device
adb shell /system/bin/toybox mkdir -p /data/local/debug/vulkan
adb push ./libVkLayer_GOREVIVAL_yield.so /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell /system/bin/toybox chmod 644 /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell /system/bin/toybox mv /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so
adb shell /system/bin/toybox chmod 755 /data/local/debug /data/local/debug/vulkan
adb shell /system/bin/toybox ls -l /data/local/debug/vulkan
```

The last command must list `libVkLayer_GOREVIVAL_yield.so` with
`-rw-r--r--` and the size the file has on the PC, and no `.new` file.

Only if PREFLIGHT's last answer was `Enforcing`:

```sh
adb shell /system/bin/toybox setenforce 0
adb shell /system/bin/toybox getenforce
```

The last command must answer `Permissive`. Do not run this block on a build
that was already permissive: REMOVE's counterpart would then switch
enforcement on in a system that has never run with it.

- `/data/local` belongs to root, so this needs `adb root`.
- The file is pushed under another name and renamed: `adb push` onto an
  existing file writes into the file a running process has mapped. The
  loader ignores names that do not end in `.so`.
- Under AOSP's enforcing policy an app cannot list that directory or open a
  file in it (see [Deployment](#deployment-on-android-14)), hence
  `setenforce 0`. It lasts until the next reboot.
- A process that already has the old file mapped keeps the old code until it
  is restarted.

### NAME A PACKAGE

Set `PKG` to the one package that is to load the layer. For the browser,
whose GPU process is a process of the same package:

```sh
PKG=org.chromium.chrome
adb shell /system/bin/toolbox setprop debug.go.yield.split 8
adb shell /system/bin/toolbox setprop debug.go.yield.every 0
adb shell /system/bin/toolbox setprop debug.go.yield.log 1
adb shell /system/bin/cmd settings put global enable_gpu_debug_layers 1
adb shell /system/bin/cmd settings put global gpu_debug_app "$PKG"
adb shell /system/bin/cmd settings put global gpu_debug_layers VK_LAYER_GOREVIVAL_yield
adb shell /system/bin/cmd activity force-stop "$PKG"
adb shell /system/bin/cmd settings get global gpu_debug_app
```

The last command must answer the package name. Then start the application.

- `gpu_debug_app` holds one package. The browser and the compositor cannot
  both be named.
- The settings are read when a process of the package starts, so only the
  processes of `$PKG` have to be restarted, and `force-stop` stops all of
  them. The compositor (`org.freedesktop.monado.openxr_runtime`) is not
  affected by these settings and need not be restarted, unless it is the
  package named.
- The `debug.go.yield.*` properties are read at `vkCreateDevice`. To try
  other values, set them and run the `force-stop` line again, or use the
  [live sweep](#live-sweep).
- The budget is left at its default here, 32 strips at K=8. A pass with more
  than four full-screen candidates then has only its first four cut; the
  `uncut:` field counts the rest as `budget`.
- **After a reboot of a build with a persistent `/data`** the three settings
  and the file are still there, `setenforce 0` is not, and the
  `debug.go.yield.*` properties are gone. On a build that enforces, the
  loader of every process of `$PKG` is then told to load a layer it cannot
  find, and `vkCreateInstance` fails there with
  `VK_ERROR_LAYER_NOT_PRESENT`: the package has no Vulkan until this is put
  right. After every reboot, before the package is started, run PREFLIGHT,
  the `setenforce` block of INSTALL if it applies, and the three `setprop`
  lines again, or run REMOVE before the reboot. (The failure is read in
  `api.cpp`; that the headset's policy blocks the file like AOSP's does was
  not checked.)
- **After a reboot of the lab's RAM image** everything is gone: its `/data`
  is a tmpfs (`platform/pacific/linux44/lineage.rc` line 18), so the layer
  file, `yieldtest-arm64`, the settings and the properties have to be put
  back from PREFLIGHT on. Nothing is left that could break the package.

Check that it loaded. The filter runs on the PC:

```sh
adb shell /system/bin/logcat -d -s GoYield
adb shell /system/bin/logcat -d -s vulkan | grep -e 'layer directory' -e 'searching for layers' -e GOREVIVAL
```

Every process that created a device through the layer has one line, with its
name and pid, for example:

```
org.chromium.chrome:privileged_process0(4711): device created: active, every=0 split=8 budget=32 live=0 t=81234567890123
```

No line from a process means it did not load the layer or created no device.
The loader's own lines have the tag `vulkan` (texts read in
`layers_extensions.cpp`): `searching for layers in
'/data/local/debug/vulkan'` when it could list the directory, `failed to
open layer directory '/data/local/debug/vulkan': Permission denied` when the
policy stopped it, and `added global layer 'VK_LAYER_GOREVIVAL_yield' from
library '...'` when it took the layer from a file.

### REMOVE

Clear the names first and remove the file last, so that no process is told to
load a file that is gone. Set `PKG` as above.

```sh
PKG=org.chromium.chrome
adb root
adb wait-for-device
adb shell /system/bin/cmd settings delete global enable_gpu_debug_layers
adb shell /system/bin/cmd settings delete global gpu_debug_app
adb shell /system/bin/cmd settings delete global gpu_debug_layers
adb shell "/system/bin/toolbox setprop debug.vulkan.layers ''"
adb shell "/system/bin/toolbox setprop debug.go.yield.split ''"
adb shell "/system/bin/toolbox setprop debug.go.yield.every ''"
adb shell "/system/bin/toolbox setprop debug.go.yield.budget ''"
adb shell "/system/bin/toolbox setprop debug.go.yield.live ''"
adb shell "/system/bin/toolbox setprop debug.go.yield.log ''"
adb shell "/system/bin/toolbox setprop debug.go.yield.proc ''"
adb shell "/system/bin/toolbox setprop debug.go.yield.notproc ''"
adb shell /system/bin/cmd activity force-stop "$PKG"
adb shell /system/bin/toybox rm -f /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so
adb shell /system/bin/toybox rm -f /data/local/tmp/yieldtest-arm64
adb shell /system/bin/toybox ls -a /data/local/debug/vulkan
```

The last command must list nothing but `.` and `..`.

Only if PREFLIGHT's last answer was `Enforcing` before INSTALL, that is, only
if INSTALL's `setenforce 0` block was run:

```sh
adb shell /system/bin/toybox setenforce 1
adb shell /system/bin/toybox getenforce
```

The last command must answer `Enforcing`. On a build that was permissive from
its start, the lab's RAM image among them, leave this block out.

To switch only the layer's work off and leave it loaded, set
`debug.go.yield.split` and `debug.go.yield.every` to 0 and restart the
application. Its line then reads `device created: inactive (controls off)`.

### Live sweep

One launch, several settings. `debug.go.yield.live` must be 1 before the
application creates its device, so set it and restart the package first.
INSTALL and NAME A PACKAGE come before this.

```sh
PKG=org.chromium.chrome
adb shell /system/bin/toolbox setprop debug.go.yield.live 1
adb shell /system/bin/toolbox setprop debug.go.yield.every 0
adb shell /system/bin/toolbox setprop debug.go.yield.split 0
adb shell /system/bin/toolbox setprop debug.go.yield.budget 0
adb shell /system/bin/toolbox setprop debug.go.yield.log 1
adb shell /system/bin/cmd activity force-stop "$PKG"
adb shell /system/bin/logcat -c
```

Start the application and bring it to the scene to be measured. Then change
the values while it runs, leaving each setting on for as long as the
measurement needs (20 s here):

```sh
adb shell /system/bin/toolbox setprop debug.go.yield.split 8;  sleep 20
adb shell /system/bin/toolbox setprop debug.go.yield.split 32; sleep 20
adb shell /system/bin/toolbox setprop debug.go.yield.every 4;  sleep 20
adb shell /system/bin/toolbox setprop debug.go.yield.split 0;  sleep 20
adb shell /system/bin/toolbox setprop debug.go.yield.every 0;  sleep 20
adb shell /system/bin/logcat -d -s GoYield | grep -e 'device created' -e ' changed ' -e ' running '
```

What to read:

- The device's first line must say `device created: active, every=0 split=0
  budget=32 live=1`. If it says `live=0` or `inactive`, the property was set
  after the device was created: run the first block again.
- Each `setprop` gives one `changed` line per live device within about half
  a second, at that device's next queue submit or present. A device that
  submits nothing reads nothing. The line carries the new values and `t`, the
  `CLOCK_MONOTONIC` time in nanoseconds at which the layer took them. Command
  buffers begun after that time are recorded with the new values.
- The budget property is 0 in this sweep, which is "not set": the budget
  follows K, and the `changed` lines read `split=8 budget=32` and `split=32
  budget=64`. To hold the budget at one number, set `debug.go.yield.budget`
  to it. With 64 strips a pass with many full-screen draws can be tiled by
  the driver (see [Split mode](#split-mode)); the `uncut:` field of the next
  line shows `budget=` when candidates were refused.
- A setting lasts from its `changed` line to the next one. The counters on
  two lines subtract to what was done in between: `split_draws` and `strips`
  for the cuts, `stamps` for the waits written, `uncut:` and `unstamped:` for
  what was refused and why. With `debug.go.yield.log` 1 there is also a
  `running` line every 120 frames.
- With both values 0 the layer records nothing of its own. The last line of
  the sweep above returns to that state, so the end of the run is a baseline
  taken in the same launch.
- Two properties changed one after the other may be read in one reading or
  in two. To change two values at a known time, change them more than a
  second apart, or accept an intermediate `changed` line.

### Picture hash

`yieldtest-arm64` is the test program of this directory built for the
headset. It draws 17 cases off screen and prints a hash of each final image.
It needs INSTALL, and nothing of NAME A PACKAGE: with `--layer` it asks for
the layer by name at `vkCreateInstance`, and the loader finds the file in
`/data/local/debug/vulkan` for any process on a userdebug build (see
[Deployment](#deployment-on-android-14)).

```sh
adb root
adb wait-for-device
adb push ./yieldtest-arm64 /data/local/tmp/yieldtest-arm64
adb shell /system/bin/toybox chmod 755 /data/local/tmp/yieldtest-arm64
E="GO_YIELD_LIVE=0 GO_YIELD_BUDGET=0 GO_YIELD_PROC=yieldtest GO_YIELD_NOTPROC=no-such-process"
adb shell "$E GO_YIELD_EVERY=0 GO_YIELD_SPLIT=0 /data/local/tmp/yieldtest-arm64 --all" | tr -d '\r' | tee hash-none.txt
adb shell "$E GO_YIELD_EVERY=0 GO_YIELD_SPLIT=8 /data/local/tmp/yieldtest-arm64 --all --layer" | tr -d '\r' | tee hash-0-8.txt
adb shell "$E GO_YIELD_EVERY=4 GO_YIELD_SPLIT=0 /data/local/tmp/yieldtest-arm64 --all --layer" | tr -d '\r' | tee hash-4-0.txt
adb shell "$E GO_YIELD_EVERY=1 GO_YIELD_SPLIT=8 /data/local/tmp/yieldtest-arm64 --all --layer" | tr -d '\r' | tee hash-1-8.txt
for f in hash-none.txt hash-0-8.txt hash-4-0.txt hash-1-8.txt; do echo "$f: $(grep -c ' ok$' "$f") of 17 lines ok"; cut -d' ' -f1,2 "$f" > "$f.cut"; done
for f in hash-0-8.txt hash-4-0.txt hash-1-8.txt; do [ "$(grep -c ' ok$' hash-none.txt)" = 17 ] && [ "$(grep -c ' ok$' "$f")" = 17 ] && diff hash-none.txt.cut "$f.cut" && echo "$f: same pictures"; done
```

Each run prints one line per case:

```
case=one hash=b336900b ok
case=one hash=b336900b every=0 split=8 budget=32 submits=6 presents=0 draws=4 stamps=28 queries=28 split_draws=4 strips=32 unstamped: none uncut: none ok
case=one hash=-------- FAILED the loader does not list VK_LAYER_GOREVIVAL_yield among its 0 layers
```

The first is a line of the run without the layer, the second of a run with
it, the third what a run with `--layer` prints when the file is not
installed. The hash values here are lavapipe's. The headset's may differ from
them; they are compared with each other, not with this file.

What must hold:

- The first `for` line prints `17 of 17 lines ok` for each of the four
  files. A file with fewer has `FAILED` lines that say why, and nothing below
  means anything until all four say 17. (The exit status of a run does not
  reach the PC through the pipe. When four runs fail the same way their hash
  columns are equal too, which is why the second `for` line counts first.)
- The second `for` line prints `same pictures` three times: for each case the
  `hash=` value is the same in all four runs. Where a hash differs it prints
  the differing lines and no verdict, and the layer changed a pixel in that
  case at that setting.
- Every line of the three runs with `--layer` carries the layer's counters,
  and they start with the values of that run (`every=0 split=8 budget=32`,
  `every=4 split=0 budget=32`, `every=1 split=8 budget=32`). In the `0 8` run
  the line of case `one` must read `split_draws=4 strips=32`, as above. A
  line that reads `layer inactive (...)` in place of the counters means the
  layer was loaded and did nothing. A line with a hash and neither counters
  nor `layer inactive` means the layer's log could not be read back; the
  hash comparison still holds.

The environment variables win over the properties, and the four lines set
every control that changes what the layer does: live, N, K, the budget (0 is
its default) and the two process conditions (`GO_YIELD_PROC=yieldtest` is
part of this program's process name, `GO_YIELD_NOTPROC=no-such-process` is
not). Properties left from a sweep or from the second route therefore do not
change these runs. The first run sets N and K to 0 so that it draws without
the layer's work even if `debug.vulkan.layers` makes the loader load the
layer; its lines then read `layer inactive (controls off)`.

Run by hand, `yieldtest-arm64 --case NAME` ends with exit status 0 when the
run finished, 1 when it failed (a line `error ...` says why) and 2 for wrong
arguments; `--help` prints the usage.

### Every process (second route)

`debug.vulkan.layers` makes every process load the layer, the compositor
included. Use it only when the settings route cannot name the process. First
INSTALL, then name the process the layer may act in, then set the property,
then restart every client of Vulkan that is already running: a process that
used Vulkan before the file was there has done its discovery (once per
process), and its next `vkCreateInstance` fails. That includes the
compositor.

```sh
adb shell /system/bin/getprop debug.hwui.renderer
adb shell /system/bin/getprop ro.hwui.use_vulkan
adb shell /system/bin/toolbox setprop debug.go.yield.proc org.chromium.chrome:privileged_process
adb shell /system/bin/toolbox setprop debug.go.yield.split 8
adb shell /system/bin/toolbox setprop debug.go.yield.log 1
adb shell /system/bin/toolbox setprop debug.vulkan.layers VK_LAYER_GOREVIVAL_yield
adb shell /system/bin/cmd activity force-stop org.chromium.chrome
adb shell /system/bin/cmd activity force-stop org.freedesktop.monado.openxr_runtime
```

- If the first command answers `skiavk`, or answers nothing while the second
  answers `true`, every app draws its windows with Vulkan and loads the layer
  as well (read in `libs/hwui/Properties.cpp` lines 233 to 236: the renderer
  is `debug.hwui.renderer`, and when that is empty it is Vulkan exactly when
  `ro.hwui.use_vulkan` is true). Those apps keep running with the instance
  they have; one that creates a new instance without having been restarted
  fails as described above. Which renderer this build uses was not checked.
- The compositor is bound by its clients and starts again when the next
  OpenXR client connects (read in `platform/pacific/monado/service/README.md`,
  not tried). Its line then reads `device created: inactive (process filter:
  ...)`.
- To act in every process except the compositor, leave `debug.go.yield.proc`
  unset and use
  `adb shell /system/bin/toolbox setprop debug.go.yield.notproc org.freedesktop.monado`.
- Every 64-bit process that creates a Vulkan instance must be able to load
  the file. A 32-bit process cannot load it and fails to create its instance.
  To cover such processes, put `libVkLayer_GOREVIVAL_yield-armv7.so` of the
  [release](#files) (`out/android32/libVkLayer_GOREVIVAL_yield.so` of a
  build) into the same directory under a name that starts with `libVkLayer` and ends in
  `.so`; each process skips the file it cannot open (read in
  `layers_extensions.cpp`).
- `debug.vulkan.layers` and the `debug.go.yield.*` properties are gone after
  a reboot. If the settings of the first route are present, the loader
  ignores `debug.vulkan.layers` in that package.
- REMOVE clears this route as well. Stop the compositor after it too:
  `adb shell /system/bin/cmd activity force-stop org.freedesktop.monado.openxr_runtime`.
