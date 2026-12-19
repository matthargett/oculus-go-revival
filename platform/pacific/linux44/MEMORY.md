# Sampling memory on the Go

Run [memory-sample.sh](memory-sample.sh) as the ordinary shell user on stock
Android, or through the temporary guest's framework shell runner. A shell
outside the guest can read the same kernel counters but does not have the
same Binder services. The probe is read-only. It takes five snapshots about
250 ms apart and requests one bounded process report after the snapshots.

Use the same awake state and app order on both systems. Sample once before
launching, at the end of each run with the app still focused, and after
release. Keep screen captures, installation, temporary upload files and
`dumpsys meminfo` outside frame timing windows. Record app uptime separately.
Process reporting can itself cause pauses.

```sh
python3 -B test_memory_report.py
python3 -B memory_report.py idle.log vulkan.log gles.log dawn.log > memory.csv
```

The reporter accepts standalone or embedded samples. Memory columns are
medians in MiB. Missing readings are blank. VM events are counter changes
during each short sample only. To measure reclaim across a full app run,
also record uptime and VM counters from the host at intervals spanning
launch and steady rendering.

- `MemAvailable` estimates system headroom including reclaimable pages.
  `MemFree` only counts unused pages. Raising the background reclaim
  watermark also changes the headroom estimate.
- `Shmem` includes tmpfs and the guest's sealed SquashFS volumes. Report
  their size separately. They consume real memory throughout the RAM boot.
- Each PSS column includes cached processes for that demo. PSS can miss
  graphics allocations. Avoid adding it to the kernel totals.
