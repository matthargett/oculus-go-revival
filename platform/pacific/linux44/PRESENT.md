# Separate presentation and buffer release on Pacific

In the Android 14 RAM guest, the 720-pixel pipe limit let the compositor
submit frames, but MDSS repeatedly timed out after 3 + 7 seconds. The
saved console showed five successive KGSL waits on merged fences one
frame ahead of the display timeline. For example, with the timeline at
12, retire points 13 and 14 were still active. The GPU needed point 13
to finish the frame that would advance the timeline to 13.

The video path advances that timeline once per completed commit.
[This patch](pacific-present.patch) sets the atomic retire fence to
`timeline + pending + 1` for Pacific fb0 with the board backlight marker,
DSI video mode and threshold two. The release fence stays at
`timeline + pending + 2` to protect the buffer still on screen. The old
sync driver merges points on a shared timeline by creation sequence, so
the earlier retire point must be allocated first. Both acquire waits and
timeout handling remain in force. A NULL release allocation now reports
`-ENOMEM` on all paths through the helper.

## Build and check

Use a fresh [prepared kernel tree](README.md). After `prepare.py`, run
the following from this directory, then build the kernel as usual.

```sh
python3 -B test-present.py "$SRC"
patch -d "$SRC" -p1 -f -F0 < pacific-present.patch
python3 -B test-present.py "$SRC"
```

The host test checks the pinned source hashes and compiles the real
handler against simulated fd and locking operations. It covers fb0 and
fb1, three panel types, zero to three pending commits, wraparound, merge
ordering, bad acquire fds and allocation failures. The baseline and
generic variants passed 870 cases each and Pacific passed 872. The
combined arm64 RAM kernel retained all 10,162 exported symbol CRCs.

Check a temporary boot with multiple changing frames. Inspect the kernel
console for `fb0_retire`, `waiter kgsl_sync_callback` and fence timeouts,
and verify SurfaceFlinger present timestamps separately. A successful
kernel build alone says nothing about visible cadence.

## Pacific result

The original console retained five MDSS wait failures from uptime 266.6
to 306.8 seconds. The patched console covered 34.3 to 305.7 seconds with
zero MDSS wait failures or timeouts.

With the same 720 + 720 pipe split and this patch, all three Android 14
Prism clients (GLES, Vulkan and Dawn over GLES) posted at least four
frames each. Dawn reached 600 submissions. Each SurfaceFlinger
capture contained two distinct, fully populated 1280 × 1440 views. The
app log showed no further `Fence waitForever` stalls. Four scheduler
warnings about an invalid present fence remained, three during startup
and one near Vulkan's first frame.

The guest reported 72 Hz. The three brief `measured_fps` samples were
13.2, 12.6 and 12.3 MDSS completions per second, respectively. These
counters cover the whole display and include startup. This run checks
forward progress and composition. It cannot establish sustained refresh
performance or through-lens latency.
