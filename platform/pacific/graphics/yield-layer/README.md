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
| `build.sh` | Android arm64 and armeabi-v7a, host and off-device rig builds, and the helper APK |
| `helper/AndroidManifest.xml` | manifest of the helper APK, a package without code that carries the layer |
| `test/run-tests.sh` | every check below, one PASS or FAIL line each |
| `test/chainvk.cpp` | a `libvulkan.so` for the rig that loads one layer as Android's loader does |
| `test/yieldtest.cpp`, `test/logic_test.cpp`, `test/dump.py` | test program, unit tests, command-stream reader |
| `test/propshim.c` | for the rig: a stand-in for Android's property reads that logs every call |

## Controls

Read at `vkCreateDevice`. With live set, three of them are read again while
the device is in use ([Live control](#live-control)).

| Control | Environment | Key in the control file | Android property | Meaning |
|---|---|---|---|---|
| every | `GO_YIELD_EVERY` | `every=` | `debug.go.yield.every` | N: a timestamp after every Nth draw of a render pass (0 = off, max 65535) |
| split | `GO_YIELD_SPLIT` | `split=` | `debug.go.yield.split` | K: cut a full-screen draw into K strips (0 or 1 = off, max 64) |
| budget | `GO_YIELD_BUDGET` | `budget=` | `debug.go.yield.budget` | strips one subpass may be given: 1 to 4096. Unset or 0 is the default: 32, or 2K when K is more than 16. More than 4096 is 4096 |
| live | `GO_YIELD_LIVE` | `live=` | `debug.go.yield.live` | 1: the device is active whatever N and K are, and N, K and the budget are read again about twice a second |
| log | `GO_YIELD_LOG` | `log=` | `debug.go.yield.log` | 1: a summary line per 120 frames and at device destruction |
| proc | `GO_YIELD_PROC` | `proc=` | `debug.go.yield.proc` | text: active only in a process whose name contains it |
| notproc | `GO_YIELD_NOTPROC` | `notproc=` | `debug.go.yield.notproc` | text: not active in a process whose name contains it |

There are three sources. For each control by itself the first source that
has it wins:

1. the environment variable, when it is set and not empty;
2. the control file, when it holds the key;
3. the Android property, when it is not empty.

A control no source has is 0, or empty. A source that has a control is not
followed by a look at the next one: a key the file gives costs no property
read. A value that an environment variable gives cannot be changed from
outside the process, so a live sweep needs `GO_YIELD_EVERY`,
`GO_YIELD_SPLIT` and `GO_YIELD_BUDGET` unset.

Two more variables have no key and no property:

| Environment | Meaning |
|---|---|
| `GO_YIELD_CONF` | path of the control file. On Android it replaces the fixed path. Elsewhere there is no control file without it |
| `GO_YIELD_LIVE_MS` | with live set: milliseconds between two readings, 1 to 60000, default 500. For the tests |

### Control file

On Android the control file is `/data/local/tmp/goyield.conf`. It exists for
systems where a shell cannot set properties, or where it is not known
whether the application sees them: a file in `/data/local/tmp` can be written
from `adb shell` with the shell's own tools. A layer built with
`-DGOYIELD_CONF='""'` looks for no file unless `GO_YIELD_CONF` names one.

- The file holds `key=value` tokens separated by blanks or tabs, all on one
  line. The keys are those of the table. A `#` starts a comment that runs to
  the end of the line, and the other lines of the file may hold comments or
  nothing. A key the layer does not know is skipped, so a file written for a
  later version still works. When a key comes twice the last one counts.
- The values of `every`, `split`, `budget`, `live` and `log` are decimal
  numbers, limited as the controls are. The values of `proc` and `notproc`
  are text of at most 127 characters without blanks; an empty value sets no
  condition.
- The layer opens the file with `open(O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW)`,
  looks at what it has opened (`fstat`), reads once, at most 513 bytes, and
  closes it. It uses no stdio and takes no lock. A symbolic link at that
  name is not followed. What is there is read only when it is a plain file:
  a pipe is not waited for and keeps what it holds, and a device or a
  directory is not read.
- A file is taken whole or not at all. It is ignored when it is empty, longer
  than 512 bytes, does not end with a line end, holds a token that is not
  `key=value`, holds tokens on more than one line, holds a byte outside a
  comment that is not printable ASCII, gives a number that is not decimal
  digits, gives a text that is too long, sets none of the seven keys, is a
  symbolic link, is not a plain file, or cannot be opened or read. At
  `vkCreateDevice` the layer then writes one line with the reason
  ([Log lines](#log-lines)) and goes on as if there were no file: the
  properties rule.
- A file that is not there is the normal case and is not logged. It costs one
  `open` that fails for each `vkCreateDevice`, and nothing after that unless
  the device is live.
- A live device reads the file again at every reading, for `every`, `split`
  and `budget`. `live`, `log`, `proc` and `notproc` are fixed when the device
  is created. A live device also looks for a file that was not there when it
  was created.
- A file that goes missing or is broken while a live device runs changes
  nothing: the device keeps the values it has, and does not fall back to the
  properties for that moment. The first reading that does not take the file
  writes one line with the reason and the values the device keeps
  ([Log lines](#log-lines)). The readings after it write nothing until a
  file has been taken again. To hand a control back to the properties in a
  running device, write a file without that key.
- Write the file as one line and put it in place with a rename
  (`echo ... > goyield.conf.new`, then `mv`), so that it is never read half
  written. Two rules protect a file that is rewritten in place all the same.
  The start of a line never ends with a line end, so a file caught inside
  its line is ignored. A file with tokens on more than one line is ignored,
  because a reading between the writes of two lines would take the first
  line alone and the keys of the later lines from the properties. So every
  proper start of a file that is taken is either ignored or sets what the
  whole file sets.
- The file must be readable by the application: mode 644. `/data/local/tmp`
  lets every user reach a file whose name it knows (mode 0771). Under AOSP's
  enforcing policy an ordinary app may read files there and an isolated
  process may not (`system/sepolicy/private/untrusted_app_all.te` lines 55
  and 56 and `isolated_app_all.te` line 33 of `android-14.0.0_r50`); a
  process that may not gets the line `ignored: it cannot be opened
  (Permission denied)` and uses the properties. That was read, not tried.
- Whoever can write `/data/local/tmp` can steer the layer in every process
  that has loaded it. That is the `adb shell` user, who can also set the
  `debug.` properties.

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
one without the layer (measured with the controls off, with no control file
and with a control file that sets only `log` and `budget`, and with each of
the two process conditions). Whether a device is active is decided once. A
device created inactive stays inactive, also when live is set afterwards.

### Log lines

Log lines have the logcat tag `GoYield` and start with the process name and
the pid. On a PC they go to stderr after `GoYield: `. There are five kinds.

One line at every `vkCreateDevice`, whatever the log control says:

```
<process>(<pid>): device created: active, every=<N> split=<K> budget=<B> live=<0 or 1> t=<ns>
<process>(<pid>): device created: inactive (controls off)
<process>(<pid>): device created: inactive (<reason>), every=<N> split=<K> were asked for
<process>(<pid>): device created: inactive (<reason>), every=<N> split=<K> live=1 were asked for
```

When the control file gave at least one control, each of these lines ends
with where every control came from, in the order in which the sources win:

```
 controls: environment (<keys>), file <path> (<keys>), property (<keys>)
```

A source that gave nothing is left out, and so is a control no source has.
A line without `controls:` therefore means that the file gave nothing: the
values are from the environment and the properties.

The reasons are `process filter: the process name does not contain
debug.go.yield.proc "<text>"`, `process filter: the process name contains
debug.go.yield.notproc "<text>"`, `process filter: the process name could not
be read`, `the driver lacks <function>`, `no queue family has timestamps` and
`the instance of this device is not known`.

One line when a control file was found and not taken, whatever the log
control says. At `vkCreateDevice` it comes before the `device created` line.
A live device writes it at the first later reading that does not take the
file, and then not again until a reading has taken a file. When the device
had taken a file before, the line also says which values the device keeps:

```
<process>(<pid>): control file <path> ignored: <reason>
<process>(<pid>): control file <path> ignored: <reason>; this device keeps every=<N> split=<K> budget=<B>
```

The reasons are `it is empty`, `it is longer than 512 bytes`, `its last line
has no line end`, `it holds a token that is not key=value`, `it holds
key=value on more than one line`, `it holds a byte that is not printable
text`, `the value of <key> is not a decimal number`, `the value of <key> is
longer than 127 characters`, `it sets none of every, split, budget, live,
log, proc, notproc`, `it is a symbolic link`, `it is not a plain file`, `it
cannot be opened (<error>)` and `it cannot be read (<error>)`. The second
form also has `it is not there any more`, for a file the device had taken
and that was removed.

A path of more than 200 characters is shown as `...` and its last 197
characters, in this line and after `controls: file`. The fixed path on
Android has 28.

One line at every change of a live device's values, whatever the log control
says, and with the log control set one line every 120 frames and one when the
device is destroyed. A device the layer is inactive for writes the last of
these too, with every counter 0. The three have the same fields, and the
`changed` line also says where the three values came from:

```
<process>(<pid>): changed every=<N> split=<K> budget=<B> from=<sources> t=<ns> submits=<n> presents=<n> draws=<n> stamps=<n> queries=<n> split_draws=<n> strips=<n> unstamped:<reasons> uncut:<reasons>
<process>(<pid>): running every=<N> split=<K> budget=<B> t=<ns> submits=...
<process>(<pid>): device destroyed every=<N> split=<K> budget=<B> t=<ns> submits=...
```

- `every`, `split` and `budget` are the values in force when the line is
  written. On a `changed` line they are the new values. `budget` is the
  number of strips in force, also when it is the default for that `split`.
- `from` names the sources of the three values after the change: `file`,
  `property`, `environment`, two or three of them joined with `+` in that
  order of winning (`file+property`, `environment+file`), or `default` when
  no source has any of the three.
- `t` is `CLOCK_MONOTONIC` in nanoseconds (`clock_gettime`), read when the
  line is written. The `device created: inactive` lines have no `t`.
- The counters count from the creation of the device and only grow, so the
  difference of two lines is what happened between them. A frame is a present
  when the device presents and a queue submit otherwise.
- `unstamped:` and `uncut:` count, by reason, the draws that needed a wait and
  did not get one and the candidate draws that were not cut (`blend=4`,
  `secondary=4`, `query=4`, `exhausted=35`, `budget=128`, ...), or say `none`.
  The reasons are listed in `yield_logic.h`.

The examples below are lines the arm64 Android build of the layer wrote on
the rig, under the headset's driver, with the control file at its fixed path
in a copy of the rig's root and the properties from the stand-in. The rig's
prefix `[alog 4 GoYield] ` is left out. They are not from a headset.

A run of `yieldtest --case one --frames 125`, read again every millisecond.
The operator had written the file and the properties, as
[STEER](#steer) says, and the file won. The file went from `every=0 split=0
budget=0 live=1 log=1` to `split=8` before frame 2 and to `every=4 split=8
budget=64` before frame 124:

```
yieldtest(3386): device created: active, every=0 split=0 budget=32 live=1 t=27000564733561 controls: file /data/local/tmp/goyield.conf (every split budget live log)
yieldtest(3386): changed every=0 split=8 budget=32 from=file t=27001499789374 submits=4 presents=0 draws=2 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none
yieldtest(3386): running every=0 split=8 budget=32 t=27001586236003 submits=120 presents=0 draws=118 stamps=812 queries=812 split_draws=116 strips=928 unstamped: none uncut: none
yieldtest(3386): changed every=4 split=8 budget=64 from=file t=27001611444619 submits=127 presents=0 draws=124 stamps=854 queries=854 split_draws=122 strips=976 unstamped: none uncut: none
yieldtest(3386): device destroyed every=4 split=8 budget=64 t=27001625310694 submits=129 presents=0 draws=125 stamps=861 queries=861 split_draws=123 strips=984 unstamped: none uncut: none
```

The same change with no control file, steered by the properties; then a file
that holds only `split=`, with the other controls from the properties:

```
yieldtest(3444): device created: active, every=0 split=0 budget=32 live=1 t=27001824735659
yieldtest(3444): changed every=0 split=8 budget=32 from=property t=27002884121356 submits=4 presents=0 draws=2 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none
yieldtest(3503): device created: active, every=4 split=0 budget=64 live=1 t=27003094837299 controls: file /data/local/tmp/goyield.conf (split), property (every budget live log)
yieldtest(3503): changed every=4 split=8 budget=64 from=file+property t=27003938143549 submits=4 presents=0 draws=2 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none
```

A control file written without its line end, so that the properties rule; a
pipe at the file's name; a device that is not live; a process condition from
the environment over a file; and the two lines of a device with the controls
off whose file sets only `log=1`:

```
yieldtest(3624): control file /data/local/tmp/goyield.conf ignored: its last line has no line end
yieldtest(3624): device created: active, every=0 split=8 budget=32 live=0 t=27004184673097
yieldtest(4234): control file /data/local/tmp/goyield.conf ignored: it is not a plain file
yieldtest(4234): device created: inactive (controls off)
yieldtest(3717): device created: active, every=0 split=8 budget=32 live=0 t=27005257437114 controls: file /data/local/tmp/goyield.conf (every split budget live log)
yieldtest(3838): device created: inactive (process filter: the process name does not contain debug.go.yield.proc "chrome"), every=0 split=8 were asked for controls: environment (proc), file /data/local/tmp/goyield.conf (every split budget live log)
yieldtest(3959): device created: inactive (controls off) controls: file /data/local/tmp/goyield.conf (log)
yieldtest(3959): device destroyed every=0 split=0 budget=32 t=27007968271448 submits=0 presents=0 draws=0 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none
```

A live device whose file is removed before frame 2, as CLEAR does, and
written again with `every=4 split=0` before frame 4; and one whose file is
written with `every=4` and `split=8` on two lines before frame 2 and as one
line before frame 4. Each device goes on with `split=8` in between and says
so once:

```
yieldtest(3996): device created: active, every=0 split=8 budget=32 live=1 t=27008152995814 controls: file /data/local/tmp/goyield.conf (every split budget live log)
yieldtest(3996): control file /data/local/tmp/goyield.conf ignored: it is not there any more; this device keeps every=0 split=8 budget=32
yieldtest(3996): changed every=4 split=0 budget=32 from=file t=27009057060727 submits=7 presents=0 draws=4 stamps=28 queries=28 split_draws=4 strips=32 unstamped: none uncut: none
yieldtest(4027): device created: active, every=0 split=8 budget=32 live=1 t=27009278471436 controls: file /data/local/tmp/goyield.conf (every split budget live log)
yieldtest(4027): control file /data/local/tmp/goyield.conf ignored: it holds key=value on more than one line; this device keeps every=0 split=8 budget=32
yieldtest(4027): changed every=4 split=8 budget=32 from=file t=27010162558399 submits=7 presents=0 draws=4 stamps=28 queries=28 split_draws=4 strips=32 unstamped: none uncut: none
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

With live set to 1 at `vkCreateDevice`, the values N, K and budget can be
changed while the application runs, so one launch covers a sweep. They are
changed by rewriting the [control file](#control-file), by setting the
properties, or both; for each of the three the file wins when it holds the
key.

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
  reading and returns unless 500 ms have passed. Then one thread opens and
  reads the control file, if a path for it is known, and reads the property
  of each of the three values the file and the environment do not give; a
  thread that finds another one reading goes on without waiting. The thread that reads tests the interval a second time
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
- A budget that no source gives, or that is 0, follows K. A file that leaves
  `budget=` out therefore does not keep an earlier file's budget: the key
  falls to the property, and without one to the default.
- A control file that is missing, empty, half written or otherwise not taken
  at a reading leaves the values as they are, once the device has read a
  file. Before that, a device without a file reads the properties. The
  first reading that does not take a file that is there, or that misses a
  file the device had taken, writes one line ([Log lines](#log-lines)).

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

How often the sources are read, measured on the rig with the stand-in for
`__system_property_get` that logs every call (`test/propshim.c`) and qemu's
system call trace:

- A device created with every control unset and no control file: one `open`
  of `/data/local/tmp/goyield.conf` that fails, and one property read each
  for every, split, log, budget and live. The process conditions are read
  only when one of N, K and live is on. Nothing is read after that.
- A live device whose file gives every and split, with live and log from the
  environment: at creation one `open` and three property reads (budget, proc,
  notproc); at each later reading one `open` and one property read (the
  budget). The run had 4 opens for 3 readings.
- A live device steered by the properties alone, with no file: seven
  property reads and one failed `open` at creation, then three property
  reads and one failed `open` at each reading. The last run had 10
  readings: 37 property reads and 11 opens.

No source is read on a recording path. The stand-in is not Android's
property service.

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
libraries gets a message and no `out/android32/`: a directory of that name
that an earlier build left in the same output directory is removed, so that
an old 32-bit layer is neither packed into the APK nor published. The 32-bit
files are built and their exports are checked. They have not been run
anywhere.

With `BUILD_TOOLS` naming a directory that has `aapt2`, `zipalign` and
`apksigner`, `ANDROID_JAR` naming an `android.jar`, and `keytool` and `zip`
on the path, the build also writes `out/android/yield-layer-helper.apk` for
the [helper route](#route-2-the-helper-apk). It is the package
`org.gorevival.yieldlayer` with no code (`android:hasCode="false"`),
`android:extractNativeLibs="true"` and `android:multiArch="true"`
(`helper/AndroidManifest.xml`). It holds the layer as
`lib/arm64-v8a/libVkLayer_GOREVIVAL_yield.so`, and as `lib/armeabi-v7a/` too
when the 32-bit layer was built, stored without compression and aligned to a
page. Without the tools the build prints `helper APK not built: missing ...`
and goes on; with `HELPER_APK=1` that is an error. Give the same
`BUILD_TOOLS` to `test/run-tests.sh` for its checks of the APK.

The APK is signed with a key that `keytool` makes for that one build, in a
work directory inside the output directory. The build script removes the
work directory when it ends, also when one of its steps fails, and puts the
APK in place only after `apksigner verify` has accepted it. The key is
never kept and never committed. Two builds therefore do not share a
signature: uninstall a helper before installing the one of another build.

The APK was built and checked here with the real tools of two SDK versions:
`aapt2` 2.19, `zipalign` and `apksigner` 0.9 of build-tools 34.0.0 with the
`android.jar` of platform 34, and `aapt2` 2.20, `zipalign` and `apksigner`
0.9 of build-tools 37.0.0 with the `android.jar` of platform 37.2. All were
downloaded from Google's SDK repository into a scratch directory and
compared with the repository's checksums. The two `aapt2` versions print
the manifest's summary with different field names (`sdkVersion:` and
`minSdkVersion:`), so the suite reads the lowest Android version from
`aapt2 dump xmltree`, which both print alike. The APK was not installed on
any Android system.

`out/android/yieldtest` is the program of the
[picture-hash test](#picture-hash): an arm64 position-independent executable
for `/system/bin/linker64` that needs `libvulkan.so`, `libc.so`, `libm.so`
and `libdl.so` and has the C++ library linked in. The suite checks that with
`readelf`. The program was not run on Android.

Last run: **196 passed, 0 failed** in 198 s, with NDK r28c, API 28
and build-tools 34.0.0: 100 host checks, 85 rig checks and 11
checks of the Android files and the build script. Of those 11, five look at
the built libraries and `yieldtest`, four at the APK, and two run
`build.sh` itself with stand-in compilers and SDK tools: a build with an NDK
that has no 32-bit libraries over an output directory that holds an old
`android32/` leaves no `android32/` and packs one library, and a build
whose APK does not verify leaves no key, no work directory and no APK.

Without the rig the suite has the 100 host checks and the checks of the
Android files. That is what the workflow
`.github/workflows/yield-layer.yml` runs. It takes `aapt2`, `zipalign`,
`apksigner` and `android.jar` from build-tools 34.0.0 and platform
`android-34` of the runner's `$ANDROID_HOME` when they are there, and from
the newest build-tools and platform directories otherwise, builds with
`HELPER_APK=1`, fails when the APK is missing or one of the checks of the
APK and of the build script did not run, and publishes the APK with the
other files. When a run has built no 32-bit layer, the publish step removes
`libVkLayer_GOREVIVAL_yield-armv7.so` of an earlier run from the release,
so that no file stays there that `SHA256SUMS-layer` does not list.

The workflow ran on GitHub on 2026-12-29 for the commit that added the
control file: its build and publish jobs succeeded and the files below
are on the release. Before that its SDK, build, check and collect steps
were run here by hand, taken from the workflow file as it is and run with
`bash -e`, with `$ANDROID_HOME` pointing at a scratch SDK and `$RUNNER_TEMP`
at a scratch directory, on the tracked files of the last commit with this
directory and the workflow file as they are now:

| NDK | SDK directory holds | Taken | Result |
|---|---|---|---|
| r30 (30.0.16248370, the one `ANDROID_NDK_LATEST_HOME` names on the runner image) | 34.0.0 and 37.0.0, `android-34` and `android-37.2` | 34.0.0, `android-34` | **111 passed, 0 failed**, no compiler warning, `ndk 30.0.16248370` in `yield-layer-build.txt`, five files with the 32-bit layer |
| r28c without the 32-bit ARM libraries | the same | 34.0.0, `android-34` | **109 passed, 0 failed**, four files, no 32-bit layer |
| r28c with the 32-bit ARM libraries | 37.0.0 and `android-37.2` only | 37.0.0, `android-37.2` | **111 passed, 0 failed**, five files |

The four steps took 79 to 156 s in six runs, two of each row, on a machine
that was busy with other work. The r28c copies used here have no
`source.properties`, so the `ndk` line of `yield-layer-build.txt` was empty
in their runs. The publish step was run with a stand-in for `gh` that
records its arguments: after a build without the 32-bit layer it asks once
to delete the old 32-bit file, also when that request fails, and after a
build with it not at all. The real `gh` and the release were not touched.
The versions the runner image holds were read in the image's published
list of software (build-tools 34.0.0 to 37.0.0, platforms `android-34` to
`android-37.2`, NDK 27.3.13750724 as the default and 30.0.16248370 as the
latest); the image itself was not run.

`yieldtest` ends with exit status 0 when its run finished, 1 when it failed
and 2 when its arguments were wrong. `yieldtest --help` prints the usage.

### Host: real loader, lavapipe, validation layers below this layer

| Check | Result |
|---|---|
| unit tests of `yield_logic.h` | 715 checks, 0 failed. Among them: the control file's text (every reason for which a file is ignored, the 512-byte bound, tokens on two lines refused, and for five good texts every proper start either refused or setting exactly what the whole text sets: 196 starts refused, 4 equal); four threads ask `LivePoll` for 300 ms at an interval of 2 ms; never two read at once, every reading is at least an interval after the one before, and a caller whose clock reading is older than the last reading does not read |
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
| log lines | every line the layer logged in these checks (1,575 in the last run) starts with the process name and pid |
| controls off | `device created: inactive (controls off)` |
| controls off, `GO_YIELD_LOG=1` | that line and `device destroyed every=0 split=0 budget=32 ... submits=0 presents=0 draws=0 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none` |
| `yieldtest --help`; an unknown argument; an unknown case; `--case` without a value; a run without a Vulkan driver; a good run | exit status 0, 2, 2, 2, 1, 0; the usage text four times, an `error` line four times |
| negative control: layer built without its query reset | 28 validation messages, so the validation layers do see the layer's calls |

The control file, named with `GO_YIELD_CONF`, and a device that is not live:

| Check | Result |
|---|---|
| a file `every=0 split=8 log=1` and no variable | `device created: active, every=0 split=8 budget=32 live=0 ... controls: file <path> (every split log)`, 4 draws cut, same image |
| a file that sets all seven controls; then each of the seven variables set as well, one at a time | the variable wins for its control, the file gives the other six, and the line names both, for example `controls: environment (split), file <path> (every budget live log proc notproc)`. `GO_YIELD_LOG=0` over `log=1`: no `device destroyed` line. `GO_YIELD_PROC=other` over `proc=yieldtest`: inactive. A variable that is set and empty does not count. Same image in all nine runs |
| 14 files that cannot be taken: a word; the keys on two lines; a word in the first line; `every=x4`; `live=`; no line end; a control character; 513 bytes; empty; only a comment; a directory; a pipe; a pipe that holds a good line and has a writer; a symbolic link to a good file | each: one `control file <path> ignored: <reason>` line with the reason of [Log lines](#log-lines), then `device created: inactive (controls off)`, no other line, same image. Nothing of such a file is used, although ten of them ask for `split=8` and `log=1` outside a comment. The directory and the two pipes give `it is not a plain file`, and the line in the pipe is still there after the run |
| `GO_YIELD_CONF=/dev/zero` | `control file /dev/zero ignored: it is not a plain file`, inactive: the device is not read |
| a control file whose path has more than 800 characters, good and then without its line end | the path is shown as `...` and its last 197 characters; the `device created` line still ends with `(split log)`, and the `ignored` line with its reason |
| a file of exactly 512 bytes | taken: `active, every=0 split=8 ... controls: file <path> (split log)` |
| a symbolic link to a good file, then that file under the same name | the link: `ignored: it is a symbolic link`, inactive. The file: taken |
| `GO_YIELD_CONF` naming no file, K=8 from the environment | no line about the file, `active, every=0 split=8 budget=32 live=0`, 4 draws cut |
| the file with live off, rewritten to 0/0 before frame 2 | read once: `live=0 ... controls: environment (log), file <path> (every split)`, no `changed` line, all 4 draws cut |
| opens of the file, counted with `strace` | no file: 1 open, which fails. A file, not live: 1. Live, two readings 600 ms after two rewrites: 3, and 2 `changed` lines. No variable naming a file: 0 |

Four of the control file's rules were taken out, one at a time, in scratch
copies of this directory, and the host checks run on each copy. Each time
checks failed: without `O_NOFOLLOW` the two symbolic-link checks and the
check of the open flags; with a missing line end accepted, the unit tests,
the broken-file check and the run with the file rewritten in place; with
the file put before the environment, the precedence check and the
picture-hash block; with a missing or broken file falling through to the
properties in a running device, the broken-mid-run, removed-file and
rewritten-in-place checks.

The checks that were added with the rules about lines, plain files, the
refusal line of a live device and long paths were run against the layer's
source as it was before those rules. Seven host checks failed there: the
unit tests, the 14 files, `/dev/zero`, the long path, and the three checks
of the refusal line. With the rig, `rig-conf-broken` and the run with the
file removed under the properties failed too, nine in all.

A file of two lines, `every=E` and then `split=K`, was written again in
place with one write per line for 12 s while a live device with four
recording threads read it every millisecond, by hand, in three runs. The
source before the rule about lines took 207 changes, 5 of them with
`split=0`, which nobody wrote, and wrote no line about it. The source as it
is now took 11 changes, every one the first line alone (`split=0`), and
after each the line that says the finished file is refused and which
values the device keeps. With the same two tokens on one line, still in two
writes, it took 229 changes and none with a value that was not written.
[Limits](#limits) says what this leaves open.

A live layer, its values changed by rewriting the control file while the
program draws, read again every millisecond (`GO_YIELD_LIVE_MS=1`). Live and
log come from the environment here, so the device line ends with
`controls: environment (live log), file <path> (every split)` and the
`changed` lines say `from=file`:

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
| `eyes`, 7 frames, the file `every=0 split=8`, `split=32`, `split=32 budget=32`, `split=8`, `split=32`, `split=32 budget=0` before frames 1 to 6 | `changed` lines with split and budget 8 and 32, 32 and 64, 32 and 32, 8 and 32, 32 and 64: a budget the file does not give follows K, `budget=32` sets it, a file without the key gives the default again, and `budget=0` is the default too (no sixth line). Same image, `split_draws=11 strips=256 unstamped: none uncut: budget=1` |
| `eyes`, 4 frames, the file `split=8`, `split=8 budget=32`, `split=32 budget=32` | two `changed` lines, `split=8 budget=32` and `split=32 budget=32`: setting the budget to what the default gives writes no line. `split_draws=5 strips=64 unstamped: none uncut: budget=1` |
| K=8 from the file, then the file broken in six ways before frames 1 to 6 (`junk`; a text without its line end; empty; removed; `split=x`; the keys on two lines), then `every=0 split=0` | no change until the last. One line at the first of the six, `control file <path> ignored: it holds a token that is not key=value; this device keeps every=0 split=8 budget=32`, and none for the other five. Then one `changed` line, `split_draws=7 strips=56` before it, same image |
| K=8 from the file; the file removed before frame 1; K=16 written before frame 2; the keys on two lines before frame 3; emptied before frame 4; N=4 written before frame 5 | `ignored: it is not there any more; this device keeps every=0 split=8 budget=32` once, a `changed` line, `ignored: it holds key=value on more than one line; this device keeps every=0 split=16 budget=32` once and no line for the empty file, a `changed` line: one refusal line per stretch without a file that is taken. Same image |
| no file when the device is created; `junk` written before frame 1; emptied before frame 2; removed before frame 3; K=8 written before frame 4 | `control file <path> ignored: it holds a token that is not key=value` once, without `this device keeps`, then one `changed` line. Same image |
| K=8 from the file, the file removed before frame 2, written again with N=4 before frame 4 | frames 2 and 3 are cut like 0 and 1 (`split_draws=4 strips=32`), then one `changed every=4 split=0` line |
| no file when the device is created, `every=0 split=8` written before frame 2 | `device created: active, every=0 split=0 budget=32 live=1` without `controls:`, one `changed ... from=file` line, frames 2 and 3 cut |
| four threads record while a fifth rewrites the file in place every 2 ms: it empties the file, waits 0.15 ms, writes half of the next text, waits, writes the rest. 2 runs, under `strace` | every value the layer took is one of the four sets that were written whole: no part of a number, no 0 from the empty file. Same image, no validation message. In the last run the layer read the file empty 92 times, half written 66 times and whole 356 times, took 288 changes, and wrote 108 lines of the kind `control file <path> ignored: ...; this device keeps ...`: one each time a reading that did not take the file followed one that did |
| live with `GO_YIELD_PROC` naming another process | `device created: inactive (process filter: ...), every=0 split=0 live=1 were asked for`, no `changed` line |
| four threads record while a fifth replaces the file by rename every 2 ms, 3 runs | image as without the layer, no validation message, 629 changes read in the last run. The four threads record at once and submit one at a time (the test program locks its queue), so this run does not put two threads into the reading at once; the unit test of `LivePoll` above does |
| interval left at its default, a change 20 ms and 600 ms after the device was created | the second is read; no reading sooner than 500 ms |

`yieldtest --all`, as the [picture-hash test](#picture-hash) on the headset
runs it:

| Check | Result |
|---|---|
| four runs: no layer; `--layer` at every/split 0/8, 4/0, 1/8 | 17 lines each, all `ok`, exit status 0, the same hash per case in all four, the layer's counters on every line of the three `--layer` runs |
| one line of the 0/8 run | `case=eyes hash=cb64a3f3 every=0 split=8 budget=32 submits=6 presents=0 draws=8 stamps=60 queries=60 split_draws=8 strips=64 unstamped: none uncut: none ok` |
| `--layer` with `GO_YIELD_PROC` naming another process; with no control set | `layer inactive (process filter: ...) ok` on 17 lines; `case=one hash=b336900b layer inactive (controls off) ok` |
| `--layer` where the loader has no such layer | 17 lines `FAILED the loader does not list VK_LAYER_GOREVIVAL_yield ...`, exit status 1 |
| the launcher script of [PICTURE-HASH](#picture-hash) and its two comparison lines, taken from this file, the script run by `sh` with the program's path and the output directory replaced, and a control file with other values for all seven controls in place | with a driver: `17 of 17 lines ok` four times and `same pictures` three times; without a Vulkan driver: `0 of 17 lines ok` four times and no `same pictures` line |
| every fenced block of the [quick start](#headset-quick-start) (`test/readme_blocks.py`) | 21 blocks, each with a first line that says where it runs; every command for the headset is a full path to `toybox` with one of ten tools, to `toolbox setprop` or `getprop`, to `cmd` or `logcat`, or `yieldtest-arm64`, on the side that has it; no outer-shell line is another command when it is run as `adb shell '<line>'`. Four copies of this file with one of the earlier rules broken each were reported, by hand; the last rule reported the ten lines that held `''` before they were rewritten |
| every line of CLEAR, of PROVE's outer-shell block and of REMOVE's, taken from this file and run as `adb shell '<line>'`, with `adb` a function that hands its arguments, joined by blanks, to `sh -c`, a stand-in `toolbox` that records its arguments, and the machine's own `rm`, `grep` and `ls` | CLEAR: 7 of 7 `setprop` lines arrive with a name and an empty value, and no control file is left. PROVE: from a log of 10 lines the 8 of its table, each starting with its tag, 4 of them the loader's. REMOVE: 2 of 2 `setprop` lines |
| STEER's line that writes the control file and CLEAR's line that removes it, taken from this file, with the machine's own `chmod`, `mv` and `rm` | the file has mode 644 and the text written; the layer takes it (`controls: file <path> (every split budget live log)`); nothing is left beside it; CLEAR leaves no file |

The cases are one, strips, static, mixed, blended, multiview (two sizes),
secondary, indexed, twopass, reuse, query, threads, clobber, clobbersec, many
and eyes. The exit-handler check runs without the validation layers, because
they crash in that teardown by themselves (exit status 139 with only the
validation layer loaded).

Sanitizer builds of the layer, the test program and the unit tests, run by
hand on lavapipe, not part of the suite. Each entry says which state of the
source it ran on:

- AddressSanitizer+UBSan: the unit tests; the 8-frame sweep above for one,
  static, mixed, multiview, secondary, clobber, many, eyes and reuse; the
  pool growth from K=0; the `--late` run; the two budget runs above; two runs
  of four threads with the file rewritten every 2 ms; and `--all --layer` at
  K=32 and at N=1 with K=64. No report. That was before the control file.
- AddressSanitizer+UBSan with the source as it is now: the unit tests and
  23 runs. A file with all seven keys under a variable; eight files that
  are ignored or at a limit (a word, the keys on two lines, no line end,
  empty, a control character, a text of 128 characters, a number of 23
  digits, 513 bytes); a file of 512 bytes; texts of 127 characters in `proc`
  and `notproc`; a pipe that holds a line; a directory; `/dev/zero`; a path
  of more than 800 characters with a good file, with a broken one, and with
  the file removed under a live device; the three runs of the refusal line
  above (broken in six ways, removed and written on two lines, a bad file
  that appears); four threads with the file rewritten in place; the 8-frame
  sweep of `eyes`; and `--all --layer` at K=32. No report.
- AddressSanitizer+UBSan with the control file, before the rules about
  lines and plain files and before the refusal line of a live device: the
  unit tests; a file with
  all seven keys under a variable; seven files that are ignored or at a
  limit (a word, no line end, empty, a control character, a text of 128
  characters, a number of 23 digits, 513 bytes); a file of 512 bytes; texts
  of 127 characters in `proc` and `notproc`; the run with the file broken in
  five ways; four threads with the file rewritten in place; the 8-frame
  sweep of `eyes`; and `--all --layer` at K=32. No report.
- ThreadSanitizer, before the control file: the unit tests, no report. Three runs of four threads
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
The process name on the rig is the path of the test program. The rig has no
property service. Most checks use the environment variables, and the live
checks the control file, named with `GO_YIELD_CONF`. The checks of the three
sources preload `test/propshim.c`, which answers `__system_property_get` for
`debug.go.yield.*` from a file and logs every call, and read qemu's system
call trace for the opens of the control file. `test/dump.py words` counts the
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
| the layer and the test program in `out/rig` | the same bytes as those in `out/android`: the rig runs the files the headset gets, not those of an earlier build |

The three sources on the Android build, with the property stand-in:

| Check | Result |
|---|---|
| every control unset, the log control too, no file, against a run with no layer in the chain (the layer's file mapped and unused, so that the addresses agree), `one` | 100 submissions, 67,156 command words, word for word the same, no address moved |
| the same run, two device creations | 2 opens of `/data/local/tmp/goyield.conf`, both fail with no such file, and no other system call names the file; one property read each for every, split, budget, live and log per device, none for proc and notproc |
| a file `log=1 budget=64`, against the same run | word for word the same; `inactive (controls off) controls: file <path> (budget log)`; the budget and log properties are not read |
| `/data/local/tmp/goyield.conf` with `every=0 split=8 log=1` in a copy of the rig's root, no variable | `active, every=0 split=8 budget=32 live=0 ... controls: file /data/local/tmp/goyield.conf (every split log)`, `draws=8 waits_after=[1..7]`, 1 open |
| the same root with `GO_YIELD_CONF` naming another file | that file is taken, and the fixed path is not opened |
| properties set all seven controls; the file sets one at a time, to another value | the file wins for its control and that property is not read; the properties give the other six; the line names both, for example `controls: file <path> (split), property (every budget live log proc notproc)`. With no file the line has no `controls:` |
| `GO_YIELD_EVERY=1`, a file `split=16 proc=yieldtest`, properties for all seven | `active, every=1 split=16 budget=64 live=1 ... controls: environment (every), file <path> (split proc), property (budget live log notproc)`; no property read for every, split and proc |
| a file with `every=x`; a symbolic link to a good file; the keys on two lines; a pipe that holds `split=16 log=0` and has a writer; properties set | `ignored: the value of every is not a decimal number`, `ignored: it is a symbolic link`, `ignored: it holds key=value on more than one line` and `ignored: it is not a plain file`; the properties rule all four times (`active, every=4 split=8 budget=64 live=1`), and the line is still in the pipe |
| live: the file gives every and split, the environment live and log, the properties budget and proc; two rewrites, each read 600 ms later at the default interval | 3 property reads at creation (budget, proc, notproc); 1 open at creation; then 1 open and 1 property read (budget) per reading; `changed ... from=file+property` twice |
| live sweep by the properties alone, `one`, 6 frames, no file | the waits of the sweep above; `changed ... from=property` three times; the device line has no `controls:` |
| live, properties say K=16 throughout, the file steers: 0/0, K=8 before frame 2, removed before frame 4, a file with only `budget=64` before frame 5 | frames 0 and 1 one draw, 2 and 3 eight strips, 4 still eight strips (the file's last values, not the properties' 16), 5 sixteen strips; `changed ... split=8 budget=32 from=file`, then `control file <path> ignored: it is not there any more; this device keeps every=0 split=8 budget=32`, then `split=16 budget=64 from=file+property` |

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
- The control file and the properties were exercised on the host and on the
  rig, where a stand-in answers `__system_property_get`
  (`test/propshim.c`). Nothing was read through Android's property service,
  and the fixed path was read in a copy of the rig's root, not on Android.
- A device that has read the control file keeps its values when the file
  goes away. Removing the file does not hand a running live device back to
  the properties, and does not switch it off: write a file with
  `every=0 split=0` for that.
- A control file with tokens on more than one line is not taken. Written in
  place line by line, it can still be read while only its first line is
  there, and that line is a whole file of its own: the device takes its
  keys, takes the others from the properties, and keeps those values when
  the next reading refuses the finished file. The line that reports the
  refusal shows them. A one-line file, or a rename, has no such moment.
- A live device reports a control file it does not take once, at the first
  reading that refuses it, and not again until a file has been taken. A file
  rewritten in place that a reading catches empty or half written gives
  that line too, and the next reading takes the file. A rename never does.
- The layer opens what is at the control file's name before it knows what it
  is. A pipe or a device there is opened without waiting and closed unread;
  a device whose open has an effect of its own is not protected from that.
- `/data/local/tmp/goyield.conf` is read by every process that has loaded
  the layer and may open the file. Anyone who can write that directory
  steers them all.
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
  name. They were tested from the environment, from the control file and
  from the property stand-in, not on Android.
- The helper APK was built, signed and inspected. It was not installed: that
  Android's package manager unpacks its library and that the loader then
  finds the layer was read in the sources, not tried.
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
- With `gpu_debug_layer_app` the loader also searches a second package, the
  helper. Read in `android-14.0.0_r50`:
  - The four settings are among the settings every app process gets when it
    starts (`CoreSettingsObserver.java` lines 103 to 107).
  - The helper is looked at only in a process of the package that
    `gpu_debug_app` names (`LoadedApk.java` lines 941 to 965), only when
    `enable_gpu_debug_layers` is not 0, and only when the process is
    debuggable or the app declares
    `com.android.graphics.injectLayers.enable` (`GraphicsEnvironment.java`
    lines 299 to 319). Debuggable means a dumpable process, which a
    debuggable app is, or any process of a userdebug or eng build
    (`GraphicsEnv.cpp` lines 156 to 171). The helper itself needs no flag.
  - The helper is looked up for the user the application runs as
    (`getApplicationInfo(name, MATCH_ALL, UserHandle.myUserId())`, lines 273
    to 284). A helper that is not installed for that user gives the log line
    `Debug layer app '<name>' not installed` and no search path, and the
    layer named in `gpu_debug_layers` is then not found.
  - The lookup is made by the application itself, so Android's package
    visibility applies to it. An application that targets Android 11 or
    later and does not request `QUERY_ALL_PACKAGES` is told that a package
    it may not see does not exist (`ComputerEngine.java` lines 1018 and
    1019, `AppsFilterBase.java` lines 456 to 463 and 480 to 484 and
    `AppsFilterUtils.java` lines 51 to 56), and the helper has no component
    such an application could name in a `<queries>` entry. The log line is
    the same `not installed`. A package installed with `cmd package install
    --force-queryable` by the shell user or root is visible to every
    application (`PackageManagerShellCommand.java` lines 3748 and 3749,
    `PackageInstallerService.java` lines 1005 to 1010,
    `InstallPackageHelper.java` lines 319 and 320, `AppsFilterImpl.java`
    lines 597 to 610, `AppsFilterBase.java` lines 517 to 522). The quick
    start installs the helper that way. The browser's manifest requests
    `QUERY_ALL_PACKAGES`, so it would see the helper without the option
    (read from Chromium's manifest template; whether the lab's build keeps
    the line was not checked).
  - Two places are added to the search path: the helper's
    `nativeLibraryDir` and `<its APK>!/lib/<abi>` (lines 286 to 292). The
    ABI is the helper's primary one when its instruction set is that of the
    running process, else its secondary one (lines 871 to 882); its
    directory name in the APK is `arm64-v8a` or `armeabi-v7a`.
  - `nativeLibraryDir` is `<install directory>/lib/arm64` for an installed
    package (`PackageAbiHelperImpl.java` lines 207 to 212). The package
    manager copies the libraries there only when the manifest asks for
    `extractNativeLibs` (lines 363, 405 to 409, 429 to 433 and 541 to 550).
    Without it the directory is empty and only the APK path can serve.
  - In the APK the loader takes only entries that are stored without
    compression and start on a page boundary (`layers_extensions.cpp` lines
    406 to 411). The helper has both: unpacked libraries and stored, aligned
    entries.
  - With `multiArch` a package that has libraries for both ABIs gets a
    primary and a secondary ABI (`PackageAbiHelperImpl.java` lines 386 to
    467); a 32-bit application then finds the 32-bit layer in the APK,
    after the loader has failed to open the 64-bit file in the directory
    and skipped it (`layers_extensions.cpp` lines 343 to 357 and 429 to
    456). On a system with no 32-bit ABI the 32-bit library is ignored.
  - The files of an installed package are labelled `apk_data_file`, which
    apps may read and execute, and the loader opens them through the
    application's own linker namespace (`layers_extensions.cpp` lines 138
    to 147). Read as working under the enforcing policy, not tried.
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
| settings + `gpu_debug_layer_app` naming the helper APK `yield-layer-helper.apk` (`org.gorevival.yieldlayer`) | one named package, its child processes included | userdebug build (or a debuggable app), a package install; no root, no policy change, no image change. Not a program started from a shell |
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

Written for the lab's RAM image. **None of these commands has been run on a
headset.** They follow from the loader, tool and lab sources named in this
file. A [variant for a plain Android device](#plain-android-device-with-adb-root)
comes last.

The lab image has two sides (read in `platform/pacific/linux44`):

- **Outer adb shell.** `adb shell` is a shell of the recovery-like system
  that starts the guest. It runs as uid 2000 and has `sh`, `toolbox` and
  `toybox` (`lineage_lab.py` line 34, `LINEAGE.md` line 50). It has no `cmd`,
  no `logcat` and no Vulkan.
- **Guest.** The Android 14 guest runs beside it. A program runs in the
  guest only through the launcher. For each request the launcher waits for
  the file `/data/local/tmp/launch-N` (N = 1, 2, ...), then runs
  `/system/bin/sh /data/local/tmp/apptest/run` as uid 2000 and writes the
  output to `/data/local/tmp/log-N`, which ends with the line
  `finished exit=<status> signal=<number>` (`framework-loop.c` lines 356 to
  404). One boot has 8 requests, 18 on an image built for activities.
- **The launcher does not wait for ever.** It waits 90 s for each request
  (160 s on an image built for activities), counted from the end of the
  request before, and for the first one from the launcher's own start.
  When none comes it ends for the rest of the boot. A request file that is
  already there is taken at once. A script may run as long as it needs: the
  launcher waits for it.
- **A boot has a hard deadline.** The image returns after the number of
  seconds it was built with (`--hold`: at most 180, or 300 with
  `--activities`; `lineage_lab.py` lines 659 and 740), and Android may take
  over 100 s of that to start (`ACTIVITIES.md` lines 62 to 65). Download the
  files and save the scripts on the PC before the boot. PREFLIGHT, the
  pushes and STEER use the outer shell only and can be done as soon as
  `adb shell` answers. The answers of PREFLIGHT depend on the image, not on
  the boot: ask once for each image.
- The two sides share `/data` (`framework-loop.c` line 303). `/data` is a
  tmpfs (`lineage.rc` line 18): files, settings and installed packages are
  gone after a reboot.
- The guest uses the outer system's property area and property socket
  (`framework-allocator.h` lines 57 and 72 to 73). From this it is inferred,
  not tried, that a property set in the outer shell is seen by the guest's
  processes. The control file does not depend on it.
- The guest runs no log daemon. Its log goes to the file
  `/data/local/tmp/fw-start`, one line per message, `<tag> <text>`, for
  priority info and above, until 6 MiB are written (`framework-zygote.h`
  lines 179 to 199). The outer shell can read that file.

Every fenced block below starts with a comment that says where it runs:

| First line | Where the block runs | Programs it uses |
|---|---|---|
| `# on the PC` | a POSIX shell on the PC, in the directory with the downloaded files, after `export ANDROID_SERIAL=PACIFICRAM` | `adb`, and the PC's own tools |
| `# outer adb shell` | the prompt that `adb shell` gives; or each line by itself as `adb shell '<line>'` | `/system/bin/toybox <tool>`, `/system/bin/toolbox setprop` and `getprop`, the shell's own `echo` |
| `# guest launcher script` | the whole block is the text of `/data/local/tmp/apptest/run` for one launcher request | `/system/bin/cmd`, `/system/bin/logcat`, `yieldtest-arm64`, the shell's own `echo` and `exit` |

No line of an `# outer adb shell` block holds a single quote, so that the
form `adb shell '<line>'` hands the headset exactly that line
(`test/readme_blocks.py` checks it). An empty value is written `""`.

Every program on the headset is named by its full path. `mkdir`, `touch`,
`rm`, `chmod`, `mv`, `ls`, `cat`, `grep` and `id` are tools of Android 14's
`toybox`, and `setprop` and `getprop` are tools of `toolbox`
(`external/toybox/android/device/generated/config.h` lines 67, 77, 235, 281,
349, 369, 407, 489 and 595, and `system/core/toolbox/tools.h`, of
`android-14.0.0_r50`). The guest's `/system/bin` has `cmd`, `logcat`, `sh`,
`toolbox` and `toybox` and no `setprop`, `chmod`, `mv`, `rm`, `mkdir` or
`ls` (`stage_framework.py` lines 25 to 31).

To make one launcher request, save the script block as the file `yield.run`
on the PC, set N to the number of the next request of this boot (1 for the
first; one more than the highest `log-N` in `/data/local/tmp`), and run:

```sh
# on the PC
N=1
adb shell /system/bin/toybox mkdir -p /data/local/tmp/apptest
adb push ./yield.run /data/local/tmp/apptest/run
adb shell /system/bin/toybox touch /data/local/tmp/launch-$N
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do adb shell /system/bin/toybox grep -q '^finished' /data/local/tmp/log-$N && break; sleep 3; done
adb shell /system/bin/toybox cat /data/local/tmp/log-$N
```

- The loop waits up to a minute for the script to end. The last command
  prints the script's output and then `finished exit=0 signal=0`. If that
  line is not there yet, the script is still running: run the last command
  again.
- `cmd: Can't find service: settings` (or `package`, or `activity`) in
  `log-N`: the script ran before the guest's services were up. Wait until
  the lab's own sign that Android has started, then make the same request
  again with the next N. This rule comes before every other rule about a
  `log-N` in this file.
- `No such file or directory` for `log-N`: the launcher has not taken the
  request. List the directory with
  `adb shell /system/bin/toybox ls /data/local/tmp`. If `launch-N` is there
  and a `log-` file with the number N minus 1 is not, N was too high: use
  the number after the highest `log-` file. If the guest is still starting,
  wait. Otherwise the launcher has ended and this boot takes no more
  requests: reboot, and make the request sooner.

Launcher requests are scarce: a boot has 8, or 18 on an image built for
activities, and the lab's own work needs some of them. This procedure costs:

| Step | Launcher requests |
|---|---|
| PREFLIGHT, STEER, PROVE | 0 |
| PLACE THE LAYER, with the lab's own start lines for the package at the end of the same script | 1 |
| RESTART, each time a table says so | 1 |
| PICTURE-HASH (route 1 only) | 1 |
| REMOVE | 1, or 0 with a reboot |

The order for one boot:

1. PREFLIGHT, once for each image.
2. The pushes of PLACE THE LAYER.
3. STEER: SET. The package then starts with the controls in place, and
   with `live=1` every later setting is one more SET and no request.
4. The launcher request of PLACE THE LAYER, with the lab's start lines for
   the package at the end of its script.
5. PROVE.
6. Measure. For another setting run SET again.
7. On route 1 only: PICTURE-HASH.
8. REMOVE, or a reboot.

The outer-shell blocks of PREFLIGHT, STEER, PROVE and REMOVE were run on a
PC, each line in the form `adb shell '<line>'` with a stand-in for `adb`
that hands its arguments, joined by blanks, to `sh -c`, with toybox 0.8.9
at the place of `/system/bin/toybox` and a stand-in for `toolbox` that
records its arguments, in a directory tree with the owners and modes
`lineage.rc` gives `/data/local` and `/data/local/tmp`, as uid 2000. There
line 1 of PREFLIGHT said `bad uid 2000`, because the PC has no user of that
number (Android's C library has one, `shell`; that it answers `2000` there
is inferred); line 2 said `Permission denied`, and `ROUTE-1` once the two
directories of the image builder's lines existed; SET left one file of mode
644 that another uid could read by its name and could not list; every
`setprop` line arrived with a name and a value, the empty values too; PROVE
printed the lines of its table from a file that held them among others,
each starting with its tag; CLEAR and REMOVE left none of their files. The
host checks repeat the `adb shell '<line>'`
form for CLEAR, PROVE and REMOVE with the PC's own tools. The real
`toolbox`, every real `adb` line and every launcher script were not run
anywhere, except the script of PICTURE-HASH, which the host checks run with
the program's path replaced.

### Files

The workflow `.github/workflows/yield-layer.yml` builds the files, runs the
host checks and uploads the files to the pre-release with the tag
`prism-dawn-1` of this repository. It ran there on 2026-12-29 and the
files are on the release; before that its steps were run by hand (see
[Build and test](#build-and-test)).

| File on the release | Contents |
|---|---|
| `libVkLayer_GOREVIVAL_yield.so` | the layer for arm64-v8a (`out/android/libVkLayer_GOREVIVAL_yield.so` of a build) |
| `libVkLayer_GOREVIVAL_yield-armv7.so` | the layer for armeabi-v7a (`out/android32/libVkLayer_GOREVIVAL_yield.so`); only when the runner's NDK has the 32-bit libraries |
| `yield-layer-helper.apk` | the helper package `org.gorevival.yieldlayer`: no code, the same layer file as `lib/arm64-v8a/libVkLayer_GOREVIVAL_yield.so`, and the armeabi-v7a one when it was built. Signed with a key made in that build and thrown away |
| `yieldtest-arm64` | the program of [PICTURE-HASH](#picture-hash) (`out/android/yieldtest`) |
| `yield-layer-build.txt` | the commit, the NDK and SDK versions, the run, and the output of the host checks |
| `SHA256SUMS-layer` | the SHA-256 of each file above |

Download them into one empty directory and check them there. The first
command is run in a checkout of this repository, the others in the
directory:

```sh
# on the PC
gh release download prism-dawn-1 --dir /abs/yield-files --pattern 'libVkLayer_GOREVIVAL_yield*.so' --pattern yield-layer-helper.apk --pattern yieldtest-arm64 --pattern yield-layer-build.txt --pattern SHA256SUMS-layer
cd /abs/yield-files
sha256sum -c SHA256SUMS-layer
tail -n 1 yield-layer-build.txt
export ANDROID_SERIAL=PACIFICRAM
```

Every line of the third command must end in `OK` (on macOS:
`shasum -a 256 -c SHA256SUMS-layer`). The fourth command prints the result of
the host checks of that build and must say `0 failed`. All `# on the PC`
blocks below are run in that directory.

### PREFLIGHT

No launcher request. The second line makes a directory if it can; nothing
else is changed.

```sh
# outer adb shell
/system/bin/toybox id -u
/system/bin/toybox mkdir -p /data/local/debug/vulkan && /system/bin/toybox touch /data/local/debug/vulkan/probe && /system/bin/toybox rm /data/local/debug/vulkan/probe && echo ROUTE-1
/system/bin/toolbox setprop debug.go.yield.probe 7 && /system/bin/toolbox getprop debug.go.yield.probe
```

| Line | Answer | What to do |
|---|---|---|
| 1 | `2000` | the shell user, as expected: go on |
| 1 | anything else | go on, and put the answer into the report |
| 2 | `ROUTE-1` | place the layer with route 1 |
| 2 | `Permission denied`, or anything but `ROUTE-1` | place the layer with route 2 |
| 3 | `7` | properties can be set from this shell: go on |
| 3 | anything else | properties cannot be set from this shell: go on, STEER then works through the control file alone |

Line 2 is expected to say `Permission denied` on today's image: `/data/local`
belongs to root with mode 0751 and the shell is uid 2000 (`lineage.rc` line
19). For route 1 on a later image, the image builder adds these two lines to
`platform/pacific/linux44/lineage.rc` after line 20, the line that makes
`/data/local/tmp`: `mkdir /data/local/debug 0755 root shell` and
`mkdir /data/local/debug/vulkan 0755 shell shell`. Line 2 then answers
`ROUTE-1`. These two lines were not tried.

### PLACE THE LAYER

Both routes tell Android's loader, through global settings, to load the
layer into the processes of one package. The compositor is another package
and stays without it. Set `PKG` in the script to that package; the examples
name the browser, whose GPU process belongs to the same package.

| Global setting | Route 1: directory | Route 2: helper APK |
|---|---|---|
| `enable_gpu_debug_layers` | `1` | `1` |
| `gpu_debug_app` | the package | the package |
| `gpu_debug_layers` | `VK_LAYER_GOREVIVAL_yield` | `VK_LAYER_GOREVIVAL_yield` |
| `gpu_debug_layer_app` | not set | `org.gorevival.yieldlayer` |

The settings are read when a process of the package starts. Start the
package after the script has run: put the lab's own start lines for the
package into the same script, after its last line.

Each script writes the switch `enable_gpu_debug_layers` last, and ends at
the first line that fails (`|| exit 1`). Without the switch the other
settings do nothing (`GraphicsEnvironment.java` lines 307 to 310), so a
script that ended early has not told any process to load anything, and the
start lines after it have not run. `log-N` of such a script ends with
`finished exit=1 signal=0`.

#### Route 1: the directory

Only when PREFLIGHT line 2 answered `ROUTE-1`. The lab image boots with
SELinux permissive (`lineage_lab.py` line 321), so an app can list the
directory and open the file there; on an enforcing system it cannot
([Deployment](#deployment-on-android-14)).

```sh
# on the PC
adb push ./libVkLayer_GOREVIVAL_yield.so /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell /system/bin/toybox chmod 644 /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell /system/bin/toybox mv /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so
adb shell /system/bin/toybox ls -l /data/local/debug/vulkan
```

The last command must list `libVkLayer_GOREVIVAL_yield.so` with `-rw-r--r--`
and the size the file has on the PC, and no `.new` file. If the push says
`Permission denied`, use route 2. Then make one launcher request with this
script:

```sh
# guest launcher script
PKG=org.chromium.chrome
/system/bin/cmd settings put global gpu_debug_app "$PKG" || exit 1
/system/bin/cmd settings put global gpu_debug_layers VK_LAYER_GOREVIVAL_yield || exit 1
/system/bin/cmd settings put global enable_gpu_debug_layers 1 || exit 1
/system/bin/cmd settings get global gpu_debug_app
```

`log-N` must hold the package name and, after the output of the lab's start
lines, `finished exit=0 signal=0`. Then go to [PROVE](#prove). Otherwise the
first of these that fits:

1. `Can't find service` in `log-N`: the rule of the launcher request above.
   Wait, and make the same request again with the next N.
2. The package name is there and the `finished` line says another status:
   the settings are stored, and one of the lab's start lines failed. Make
   one [RESTART](#restart). If its `log-N` fails the same way, report it
   and stop.
3. Anything else: the layer is not switched on. Report `log-N` and stop.

#### Route 2: the helper APK

Needs nothing from PREFLIGHT line 2 and no change to the image.

```sh
# on the PC
adb shell /system/bin/toybox mkdir -p /data/local/tmp/apks
adb push ./yield-layer-helper.apk /data/local/tmp/apks/yield-layer-helper.apk
adb shell /system/bin/toybox chmod 644 /data/local/tmp/apks/yield-layer-helper.apk
```

Then make one launcher request with this script. Its second line is the
lab's usual install line with one more option, `--force-queryable`; a helper
that the lab has already installed its own way is installed again by it,
which does no harm.

```sh
# guest launcher script
PKG=org.chromium.chrome
/system/bin/cmd package install -r --force-queryable --user 0 /data/local/tmp/apks/yield-layer-helper.apk || exit 1
/system/bin/cmd settings put global gpu_debug_layer_app org.gorevival.yieldlayer || exit 1
/system/bin/cmd settings put global gpu_debug_app "$PKG" || exit 1
/system/bin/cmd settings put global gpu_debug_layers VK_LAYER_GOREVIVAL_yield || exit 1
/system/bin/cmd settings put global enable_gpu_debug_layers 1 || exit 1
/system/bin/cmd settings get global gpu_debug_app
```

`log-N` must hold `Success`, the package name and, after the output of the
lab's start lines, `finished exit=0 signal=0`. Then go to [PROVE](#prove).
Otherwise the first of these that fits:

1. `Can't find service` in `log-N`: the rule of the launcher request above.
   Wait, and make the same request again with the next N.
2. `Failure [INSTALL_FAILED_UPDATE_INCOMPATIBLE ...]`: a helper from another
   build is installed, and every build signs with its own key. Add the line
   `/system/bin/cmd package uninstall --user 0 org.gorevival.yieldlayer`
   before the install line and make the request again with the next N.
3. Any other `Failure [...]` line: the helper was not installed, and the
   layer is not switched on. Report the `Failure` line and stop.
4. `Success` and the package name are there and the `finished` line says
   another status: the helper is installed, the settings are stored, and one
   of the lab's start lines failed. Make one [RESTART](#restart). If its
   `log-N` fails the same way, report it and stop.
5. Anything else: the layer is not switched on. Report `log-N` and stop.

In cases 3 and 5 do not write the settings by hand: a process that is told
to load a layer it cannot find fails `vkCreateInstance` with
`VK_ERROR_LAYER_NOT_PRESENT`, and the package then has no Vulkan.

Why this works, read in the Android 14 sources (see
[Deployment](#deployment-on-android-14) for the lines): the loader adds the
helper's unpacked library directory and its APK to the search path of the
package named by `gpu_debug_app`. The helper must be installed for the same
user as that package (`--user 0`), and the package must be allowed to see
it: `--force-queryable` makes a package installed by the shell user visible
to every application, whatever the application's own manifest asks for.
The option was read in the sources and not tried. The route does not serve
a program that is not an app.

### STEER

The layer does nothing until a control turns it on. Write both the
properties and the control file, every time, with the same values. Where
both arrive, the file wins and the layer's first line says so
(`controls: file /data/local/tmp/goyield.conf (...)`). Where only one
arrives, that one steers.

SET, here for K=8 with a live device and the log on. Change only the five
numbers, and keep the two sets equal:

```sh
# outer adb shell
/system/bin/toolbox setprop debug.go.yield.every 0
/system/bin/toolbox setprop debug.go.yield.split 8
/system/bin/toolbox setprop debug.go.yield.budget 0
/system/bin/toolbox setprop debug.go.yield.live 1
/system/bin/toolbox setprop debug.go.yield.log 1
echo "every=0 split=8 budget=0 live=1 log=1" > /data/local/tmp/goyield.conf.new && /system/bin/toybox chmod 644 /data/local/tmp/goyield.conf.new && /system/bin/toybox mv /data/local/tmp/goyield.conf.new /data/local/tmp/goyield.conf
/system/bin/toybox cat /data/local/tmp/goyield.conf
```

The last command must print the line that was written. A `setprop` line that
fails (PREFLIGHT line 3 was not `7`) is not an error here: go on.

- Run SET once before the package starts. A device reads `live`, `log` and
  the process conditions only when it is created.
- With `live=1`, run SET again with other numbers while the application
  runs: each live device takes them within about half a second, at its next
  queue submit or present, and writes one `changed` line. This is a sweep in
  one launch. Leave each setting on for as long as the measurement needs.
- With `live=0` the values are read once. To change them, run SET and then
  [RESTART](#restart).
- `budget=0` is the default budget: 32 strips, or 2K above K=16.
- `every=0 split=0` with `live=1` is the baseline: the layer is loaded and
  records nothing of its own.
- The file is written under another name and renamed, so the layer never
  reads half of it. Keep it one line, and keep `echo`: the layer ignores a
  file whose last line has no line end, and a file with `key=value` on more
  than one line.

CLEAR removes the file and empties the properties:

```sh
# outer adb shell
/system/bin/toybox rm -f /data/local/tmp/goyield.conf /data/local/tmp/goyield.conf.new
/system/bin/toolbox setprop debug.go.yield.every ""
/system/bin/toolbox setprop debug.go.yield.split ""
/system/bin/toolbox setprop debug.go.yield.budget ""
/system/bin/toolbox setprop debug.go.yield.live ""
/system/bin/toolbox setprop debug.go.yield.log ""
/system/bin/toolbox setprop debug.go.yield.proc ""
/system/bin/toolbox setprop debug.go.yield.notproc ""
```

CLEAR does not stop a live device that is running: a device that has read
the file keeps its last values when the file goes away, and writes one line
that says so (`control file ... ignored: it is not there any more; this
device keeps ...`). To stop the layer's work in a running application, run
SET with `every=0 split=0`. A package started after CLEAR has the line
`device created: inactive (controls off)`.

### RESTART

Where a table says RESTART, make one launcher request with this script. It
stops every process of the package. Put the lab's own start lines for the
package into the same script, after its last line. Every RESTART costs one
launcher request.

```sh
# guest launcher script
PKG=org.chromium.chrome
/system/bin/cmd activity force-stop --user 0 "$PKG" || exit 1
echo "stopped $PKG"
```

`log-N` must hold `stopped <package>` and, after the output of the lab's
start lines, `finished exit=0 signal=0`. Then run [PROVE](#prove) again.
Otherwise the first of these that fits:

1. `Can't find service` in `log-N`: the rule of the launcher request above.
   Wait, and make the same request again with the next N.
2. Anything else: report `log-N` and stop.

### PROVE

No launcher request on the lab image: the guest's log is a file.

```sh
# outer adb shell
/system/bin/toybox grep -a -e GoYield -e GraphicsEnvironment -e GOREVIVAL -e "layer directory" -e "open apk" /data/local/tmp/fw-start
/system/bin/toybox ls -l /data/local/tmp/fw-start
```

On an Android system with a log daemon the same lines come from one launcher
request (the lab's guest runs none, so there this script prints nothing
useful):

```sh
# guest launcher script
/system/bin/logcat -d -s GoYield
```

Each line starts with its tag: `GoYield` for the layer, `GraphicsEnvironment`
for the code that reads the settings when a process starts, `vulkan` for
Android's loader. The loader's lines carry no process name.

First look for lines of the loader that say `failed` or `Failed`. They
decide before anything else:

| Line | Meaning | The one thing to do |
|---|---|---|
| `vulkan failed to load layer library '<path>': <reason>` | the loader found the layer file and could not open it. The package has no Vulkan while the settings stand | run REMOVE's script, report the line, stop |
| `vulkan failed to open apk '<path>': <number>` | route 2: the loader could not read the helper's APK | run REMOVE's script, report the line, stop |
| `vulkan Failed to open layer VK_LAYER_GOREVIVAL_yield` or `vulkan Failed to locate vkGetInstanceProcAddr in layer VK_LAYER_GOREVIVAL_yield` | the file was listed and could not be used | run REMOVE's script, report the line, stop |
| `vulkan failed to open layer directory '/data/local/debug/vulkan': <reason>`, and the layer was placed with route 1 | the package may not list the directory | run REMOVE's script, report the line, then place the layer with route 2 |
| the same line, and the layer was placed with route 2 | the directory of route 1 is there and closed to the package. Route 2 does not use it | nothing. Go on with the next table |

Then find the `device created` line of the process that renders (for the
browser `org.chromium.chrome:privileged_process0`). Every process that
created a Vulkan device through the layer has one, with its name and pid.
Act on it:

| Line | Meaning | The one thing to do |
|---|---|---|
| `GoYield <process>(<pid>): device created: active, every=0 split=8 budget=32 live=1 t=... controls: file /data/local/tmp/goyield.conf (every split budget live log)` | loaded, working, steered by the file | nothing. Measure |
| the same without `controls:` | loaded, working, steered by the properties; this process did not get the file | nothing. Measure |
| `... device created: active, ... live=1 ...` with other numbers than SET wrote, and a later `changed` line of the same pid with SET's numbers | the device was created before the last SET and has taken it | nothing. Measure |
| `... device created: active, ... live=1 ...` with other numbers than SET wrote, and no such `changed` line | the device has not taken the last SET | run SET again exactly as written and run PROVE once more. If the `changed` line is still missing, [RESTART](#restart) |
| `... device created: active, ... live=0 ...` with other numbers than SET wrote, or where a sweep is wanted | the device was created before the last SET, and it reads the values once | run SET with `live=1`, then RESTART |
| `... device created: inactive (controls off)` | loaded; no control arrived, or N, K and live are all 0 | run SET, then RESTART |
| `... inactive (process filter: the process name does not contain debug.go.yield.proc "<text>") ...` | a `proc` condition names another process | run CLEAR, run SET, then RESTART |
| `... inactive (process filter: the process name contains debug.go.yield.notproc "<text>") ...` | a `notproc` condition names this process | run CLEAR, run SET, then RESTART |
| `... inactive (process filter: the process name could not be read) ...` | a condition is set and `/proc/self/cmdline` gave no name | run CLEAR, run SET, then RESTART |
| `... inactive (the driver lacks <function>) ...` | this driver cannot run the layer | stop. Report the line |
| `... inactive (no queue family has timestamps) ...` | this driver cannot run the layer | stop. Report the line |
| `... inactive (the instance of this device is not known) ...` | the layer did not see the instance created | stop. Report the line |
| `GoYield <process>(<pid>): control file /data/local/tmp/goyield.conf ignored: <reason>`, just before the `device created` line of the same process | the file was there and not taken; the properties steered that device | run SET again exactly as written, then RESTART |
| `GoYield <process>(<pid>): control file /data/local/tmp/goyield.conf ignored: <reason>; this device keeps every=... split=... budget=...` | a running live device stopped taking the file and works on with the values shown | run SET again exactly as written. No RESTART: the device takes the new file and writes a `changed` line |
| `... changed every=... split=... budget=... from=file t=...` | a live device took new values, from the source named | nothing. The setting holds from this line's `t` to the next `changed` line |
| no `GoYield` line of that process, and a line `GraphicsEnvironment Vulkan debug layer list: VK_LAYER_GOREVIVAL_yield` | the settings arrived. Either the process has created no Vulkan device yet, or the log file was full, or the loader did not find the layer file, which it does not log | bring the application to the scene that renders and run PROVE once more. If the `GoYield` line is still missing, run REMOVE's script, report PROVE's output and stop |
| no `GoYield` line and no `GraphicsEnvironment GPU debug layers enabled for <package>` line | the settings did not reach the process | RESTART once. If the line is still missing, run REMOVE's script, report PROVE's output and stop: the settings were not stored, or the package takes no debug layers (it is not debuggable and its manifest does not set `com.android.graphics.injectLayers.enable`) |
| `GraphicsEnvironment Debug layer app 'org.gorevival.yieldlayer' not installed` | route 2: the package manager does not show the helper to this package. The helper is not installed for this user, or it was installed without `--force-queryable` and the package may not see other packages. The package has no Vulkan now | run REMOVE's script, then route 2 once more exactly as written. If the line comes again, run REMOVE's script, report the line and stop |

The line `vulkan Loaded layer VK_LAYER_GOREVIVAL_yield` is the loader's own
proof that it found the file and opened it in some process. It needs no
action. A layer the loader does not find at all leaves no line of the
loader (`api.cpp` line 672 sends that message to the application's debug
callbacks only).

The second command of the block shows the size of the log file. The lab's
logger stops after 6 MiB of messages. A file of about 6,000,000 bytes or more
is full and later lines are lost: reboot, and start the package sooner after
boot.

With the log control on, a device also writes a `running` line every 120
frames and a `device destroyed` line. The counters on two lines subtract to
what was done in between ([Log lines](#log-lines)).

The loader's lines were read in `android-14.0.0_r50`: `failed to load layer
library` in `layers_extensions.cpp` lines 145 and 154, `failed to open
layer directory` at line 368 (not written when the directory does not
exist), `failed to open apk` at line 386, `Failed to open layer`, `Failed
to locate` and `Loaded layer` in `api.cpp` lines 678, 684 and 690. They
have priority info or above, which the lab's logger keeps. The tag is
`vulkan` (`libvulkan/Android.bp` line 48).

### PICTURE-HASH

`yieldtest-arm64` is the test program of this directory built for the
headset. It draws 17 cases off screen and prints a hash of each final image,
without the layer and with it at three settings. The pictures must not
differ.

**Route 1 only.** With `--layer` the program asks for the layer by name, and
the loader then looks for the file in `/data/local/debug/vulkan` and nowhere
else: the search path into a helper package is set up in
`GraphicsEnvironment.java` when an app process starts (lines 130 to 137 and
323 to 347, called from `ActivityThread.java` line 7058), for the package
named by `gpu_debug_app` (`LoadedApk.java` lines 941 to 965), and a program
started from a shell has no package and never runs that code. Its only
search path is the directory (`layers_extensions.cpp` lines 482 to 486).
**If the layer was placed with route 2, skip PICTURE-HASH and say so in the
report: "picture hash skipped: the helper APK cannot serve a program that is
not an app".**

The program has to run inside the guest, where Vulkan is. Push it and make
it executable:

```sh
# on the PC
adb push ./yieldtest-arm64 /data/local/tmp/yieldtest-arm64
adb shell /system/bin/toybox chmod 755 /data/local/tmp/yieldtest-arm64
```

Then make one launcher request with this script. It runs the program four
times and writes four files:

```sh
# guest launcher script
GO_YIELD_LIVE=0 GO_YIELD_BUDGET=0 GO_YIELD_PROC=yieldtest GO_YIELD_NOTPROC=no-such-process GO_YIELD_EVERY=0 GO_YIELD_SPLIT=0 /data/local/tmp/yieldtest-arm64 --all > /data/local/tmp/hash-none.txt 2>&1
GO_YIELD_LIVE=0 GO_YIELD_BUDGET=0 GO_YIELD_PROC=yieldtest GO_YIELD_NOTPROC=no-such-process GO_YIELD_EVERY=0 GO_YIELD_SPLIT=8 /data/local/tmp/yieldtest-arm64 --all --layer > /data/local/tmp/hash-0-8.txt 2>&1
GO_YIELD_LIVE=0 GO_YIELD_BUDGET=0 GO_YIELD_PROC=yieldtest GO_YIELD_NOTPROC=no-such-process GO_YIELD_EVERY=4 GO_YIELD_SPLIT=0 /data/local/tmp/yieldtest-arm64 --all --layer > /data/local/tmp/hash-4-0.txt 2>&1
GO_YIELD_LIVE=0 GO_YIELD_BUDGET=0 GO_YIELD_PROC=yieldtest GO_YIELD_NOTPROC=no-such-process GO_YIELD_EVERY=1 GO_YIELD_SPLIT=8 /data/local/tmp/yieldtest-arm64 --all --layer > /data/local/tmp/hash-1-8.txt 2>&1
echo "picture-hash runs done"
```

`log-N` must hold `picture-hash runs done` and `finished exit=0 signal=0`.
How long the four runs take on the headset is not known; if `log-N` has no
`finished` line yet, wait and read it again. Then fetch and compare:

```sh
# on the PC
for n in none 0-8 4-0 1-8; do adb pull /data/local/tmp/hash-$n.txt ./hash-$n.txt; done
for f in hash-none.txt hash-0-8.txt hash-4-0.txt hash-1-8.txt; do echo "$f: $(grep -c ' ok$' "$f") of 17 lines ok"; grep '^case=' "$f" | cut -d' ' -f1,2 > "$f.cut"; done
for f in hash-0-8.txt hash-4-0.txt hash-1-8.txt; do [ "$(grep -c ' ok$' hash-none.txt)" = 17 ] && [ "$(grep -c ' ok$' "$f")" = 17 ] && diff hash-none.txt.cut "$f.cut" && echo "$f: same pictures"; done
```

Each file has one line per case. Three examples: a line of the run without
the layer, a line of a run with it, and what a run with `--layer` prints
when the file is not in the directory:

- `case=one hash=b336900b ok`
- `case=one hash=b336900b every=0 split=8 budget=32 submits=6 presents=0 draws=4 stamps=28 queries=28 split_draws=4 strips=32 unstamped: none uncut: none ok`
- `case=one hash=-------- FAILED the loader does not list VK_LAYER_GOREVIVAL_yield among its 0 layers`

The hash values here are lavapipe's. The headset's may differ from them;
they are compared with each other, not with this file.

What must hold, checked in this order:

1. If all 17 lines of the three `--layer` files say `FAILED the loader does
   not list VK_LAYER_GOREVIVAL_yield`, the file is not in
   `/data/local/debug/vulkan`. Do the push of route 1 once more and make the
   request of PICTURE-HASH again with the next N. If the lines are the same
   after that, report them and stop PICTURE-HASH.
2. The first `for f` line prints `17 of 17 lines ok` for each of the four
   files. A file with fewer has `FAILED` or `error` lines that say why:
   report those lines and stop PICTURE-HASH. Nothing below means anything
   until all four say 17. When four runs fail the same way their hash
   columns are equal too, which is why the second `for f` line counts first.
3. The second `for f` line prints `same pictures` three times: for each case
   the `hash=` value is the same in all four runs. Where a hash differs it
   prints the differing lines and no verdict, and the layer changed a pixel
   in that case at that setting: report the printed lines.
4. Every line of the three runs with `--layer` carries the layer's counters,
   and they start with the values of that run (`every=0 split=8 budget=32`,
   `every=4 split=0 budget=32`, `every=1 split=8 budget=32`). In the `0 8`
   run the line of case `one` must read `split_draws=4 strips=32`. A line
   that reads `layer inactive (...)` in place of the counters means the layer
   was loaded and did nothing: report it. A line with a hash and neither
   counters nor `layer inactive` means the layer's log could not be read
   back; the hash comparison still holds.

The environment wins over the control file and the properties, and each of
the four lines sets every control that changes what the layer does: live, N,
K, the budget (0 is its default) and the two process conditions
(`GO_YIELD_PROC=yieldtest` is part of this program's process name,
`GO_YIELD_NOTPROC=no-such-process` is not). `--layer` sets the log control.
A control file or properties left from STEER therefore do not change these
runs. Run by hand, `yieldtest-arm64 --case NAME` ends with exit status 0
when the run finished, 1 when it failed (a line `error ...` says why) and 2
for wrong arguments; `--help` prints the usage.

### REMOVE

A reboot of the lab image removes everything: `/data` is a tmpfs. Within a
boot, clear the settings first and remove the files last, so that no process
is told to load a file that is gone. Make one launcher request with this
script:

```sh
# guest launcher script
PKG=org.chromium.chrome
/system/bin/cmd settings delete global enable_gpu_debug_layers
/system/bin/cmd settings delete global gpu_debug_app
/system/bin/cmd settings delete global gpu_debug_layers
/system/bin/cmd settings delete global gpu_debug_layer_app
/system/bin/cmd activity force-stop --user 0 "$PKG"
/system/bin/cmd package uninstall --user 0 org.gorevival.yieldlayer
/system/bin/cmd settings get global gpu_debug_app
```

The last line must print `null`. The uninstall line prints `Success` after
route 2 and a `Failure` line after route 1; both are right. The `settings
get` line reads the settings back (`SettingsService.java` line 275 prints
`null` for a key that is not set). If the last line prints anything else,
make the same request again with the next N. If it is not `null` then
either, reboot: that removes everything. Then run CLEAR of
[STEER](#steer), and then:

```sh
# outer adb shell
/system/bin/toybox rm -f /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
/system/bin/toybox rm -f /data/local/tmp/yieldtest-arm64 /data/local/tmp/apks/yield-layer-helper.apk
/system/bin/toybox rm -f /data/local/tmp/hash-none.txt /data/local/tmp/hash-0-8.txt /data/local/tmp/hash-4-0.txt /data/local/tmp/hash-1-8.txt
/system/bin/toolbox setprop debug.go.yield.probe ""
/system/bin/toolbox setprop debug.vulkan.layers ""
```

To switch only the layer's work off and leave it loaded, run SET with
`every=0 split=0 live=0` and then [RESTART](#restart). Its line then reads
`device created: inactive (controls off)`.

### Every process

The property `debug.vulkan.layers` makes every process that uses Vulkan load
the layer, the compositor included. Use it only when the settings cannot
name the process. It needs route 1's directory with the file in it: a
process that cannot find the file cannot create a Vulkan instance. Name the
process the layer may act in, then set the property, then restart every
program that already uses Vulkan, the compositor included.

```sh
# outer adb shell
/system/bin/toolbox setprop debug.go.yield.proc org.chromium.chrome:privileged_process
/system/bin/toolbox setprop debug.vulkan.layers VK_LAYER_GOREVIVAL_yield
```

- The control file has no `proc=` key in SET, so the property above stays in
  force with it. To act in every process except the compositor, set
  `debug.go.yield.notproc` to `org.freedesktop.monado` in place of `proc`.
- A 32-bit process cannot load the arm64 file and fails to create its
  instance. To cover such processes, put
  `libVkLayer_GOREVIVAL_yield-armv7.so` into the same directory under a name
  that starts with `libVkLayer` and ends in `.so`; each process skips the
  file it cannot open (read in `layers_extensions.cpp`). The lab's guest has
  no 32-bit processes.
- If the settings of PLACE THE LAYER are present, the loader ignores
  `debug.vulkan.layers` in that package.
- REMOVE clears the property. Restart the compositor after it too.

### Plain Android device with adb root

On a userdebug Android 14 device with a working `adb root` there is one
side, and every command is typed on the PC. Route 1 is the usual one there;
route 2 and the control file work the same way. On a build that enforces
SELinux an app cannot list `/data/local/debug/vulkan`
([Deployment](#deployment-on-android-14)): use route 2, or run the third
line of the first block. `/data` usually survives a reboot on such a device
and `setenforce 0` does not, so run REMOVE's lines before a reboot.

```sh
# on the PC
adb root && adb wait-for-device
adb shell /system/bin/toybox mkdir -p /data/local/debug/vulkan
adb shell /system/bin/toybox setenforce 0
adb push ./libVkLayer_GOREVIVAL_yield.so /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell /system/bin/toybox chmod 644 /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new
adb shell /system/bin/toybox mv /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so.new /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so
adb shell /system/bin/toybox chmod 755 /data/local/debug /data/local/debug/vulkan
adb shell /system/bin/cmd settings put global gpu_debug_app org.chromium.chrome
adb shell /system/bin/cmd settings put global gpu_debug_layers VK_LAYER_GOREVIVAL_yield
adb shell /system/bin/cmd settings put global enable_gpu_debug_layers 1
adb shell '/system/bin/toolbox setprop debug.go.yield.split 8; /system/bin/toolbox setprop debug.go.yield.live 1; /system/bin/toolbox setprop debug.go.yield.log 1'
adb shell 'echo "every=0 split=8 budget=0 live=1 log=1" > /data/local/tmp/goyield.conf.new && /system/bin/toybox chmod 644 /data/local/tmp/goyield.conf.new && /system/bin/toybox mv /data/local/tmp/goyield.conf.new /data/local/tmp/goyield.conf'
adb shell /system/bin/cmd activity force-stop org.chromium.chrome
```

Start the application, then read the layer's lines and act on them with the
table of [PROVE](#prove):

```sh
# on the PC
adb shell /system/bin/logcat -d -s GoYield
```

To remove everything:

```sh
# on the PC
adb shell /system/bin/cmd settings delete global enable_gpu_debug_layers
adb shell /system/bin/cmd settings delete global gpu_debug_app
adb shell /system/bin/cmd settings delete global gpu_debug_layers
adb shell /system/bin/cmd settings delete global gpu_debug_layer_app
adb shell /system/bin/cmd activity force-stop org.chromium.chrome
adb shell /system/bin/toybox rm -f /data/local/tmp/goyield.conf /data/local/debug/vulkan/libVkLayer_GOREVIVAL_yield.so
adb shell "/system/bin/toolbox setprop debug.go.yield.split ''; /system/bin/toolbox setprop debug.go.yield.live ''; /system/bin/toolbox setprop debug.go.yield.log ''"
```

PICTURE-HASH there is its script typed as four `adb shell "..."` lines after
`adb root`, with the output files pulled as above.
