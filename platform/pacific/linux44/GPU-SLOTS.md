# Auditing A530 counters on Pacific

A successful KGSL GET reserves a software slot. It does not establish
that the selected event stayed active in hardware. Idle transitions can
also break a delta between snapshots. This optional test separates the
reservation, command completion, startup generation and raw 64-bit
counter changes. It never reads a selector register.

## Slot budget

The [Marlin fault detector](https://github.com/LineageOS/android_kernel_google_marlin/blob/81dd0ed4bd78799e5313771e7abd9f13293fcf83/drivers/gpu/msm/adreno_a5xx.c#L3051)
reserves three of twelve shader processor slots. Its SP events are
1, 53 and 39. The original ten-event SP sample shares ID 53 and fits.
The local/global memory variant needs ten additional selectors, leaving
the last request (LM bank conflicts) with EBUSY. The audit leaves the
three fault-detection events intact. It omits GM load and store, requests
the LM events and includes busy-cycle controls for RAS and UCHE.

Linux task PMU permissions and KGSL have separate controls. This code
does not change task permissions. The [RAM lab](COUNTERS.md) enables the
perfcounter switch before graphics starts. On this build a disabled switch
makes the KGSL READ ioctl return EPERM. A successful read confirms the
gate was open.

## Private build and capture

Use the same prepared Marlin source and host environment as the
[board build](README.md). The stock KGSL driver suffices for allocations,
slot inspection, raw deltas, rollbacks and lockstep checks.

```sh
export PACIFIC_LM=1 PACIFIC_GPU_AUDIT=1
PACIFIC_KEEP=1 ./build-pacific-counters.sh "$PRIVATE/held"
PACIFIC_KEEP=0 ./build-pacific-counters.sh "$PRIVATE/live"
PACIFIC_KEEP=0 PACIFIC_GPU_AUDIT=reverse ./build-pacific-counters.sh "$PRIVATE/reverse"
python3 -B -m unittest test_gpu_slots test_display_profile
```

Leave PACIFIC_GPU_AUDIT unset for the original profiles and existing
binary pins. Build and verify a separate temporary RAM image for each
trial with the selected pinned helper and the same display, system and app
inputs. Keep the existing storage isolation and return deadline.

Start with Home, then test the same renderers in the same order. The
held variant keeps the Home references. The live variant releases them
between processes. Reverse changes request order to exercise different
physical slots. Record the collector log as `counters`.

For startup and command processor diagnostics only, optionally apply
[the software log patch](pacific-counter-audit.patch) to a disposable
copy of the prepared kernel source before kernel compilation. It observes
up to 180 existing command wait results and 80 group reads. It adds
no register accesses or permission changes. Logging can perturb timing.

```sh
patch -d "$KERNEL" -p1 -f -F0 < pacific-counter-audit.patch
```

For this optional kernel, save the same guest's timestamped kernel
messages as `pc`. The RAM guest has a small log ring. Append snapshots
during acquisition, for example by including the following command every
two seconds in the existing host monitor for that guest.

```sh
adb -s PACIFICRAM shell 'dmesg | grep "pacific-pc "' >> "$RUN/pc"
```

## Interpretation

Run `python3 -B gpu_slots.py "$RUN" --json > "$RUN/slots.json"`.

* GET returns RBBM counter offsets. QUERY returns the driver's event
  table. The tool checks both offsets and the table before and after
  the timed interval. Reusing an assigned event does not require a new
  command submission. A successful wait confirms the command completed.
  Neither table entries nor waits certify a hardware event selection.
* A startup epoch requires a matching read in the kernel log within
  1 ms before to 100 ms after the monotonic collector timestamp. A
  changed epoch means the startup routine ran. A stable epoch alone
  cannot rule out local power transitions or a reset. Missing samples
  give no evidence about startup.
* Treat any negative delta as a broken interval. Check for changes
  across startup epochs. Compare suspicious counter pairs to selector
  zero (busy cycles) within their own block. Repeat under a different
  slot order and allocation lifetime. Matching traffic in two independent
  channels can be genuine. The 0.1% lockstep heuristic flags candidates
  for investigation, without assigning a cause.
* Even a coherent sample is GPU-wide. These counts cannot identify
  shader register spills or physical SRAM overflow. A zero local store
  count cannot establish that the compiler never spilled. Per-shader
  attribution requires independent compiler evidence.

## Do not read selectors directly

On the tested A530, a separate experiment reading back the programmed
selectors on a live guest produced invalid SP and TP values and the
guest stopped responding. Those blocks may power down independently.
The diagnostics here rely exclusively on software state and the existing
KGSL counter ioctls.
