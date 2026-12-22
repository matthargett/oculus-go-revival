# Android 14 network, memory, statistics and ART startup

An offline phone framework still needs netd. Starting the signed daemon
alone left it waiting for `bpf.progs_loaded` while SystemServer tried
to obtain its Binder endpoint. The framework also repeatedly failed to
connect to lmkd and storaged. ART could not write its cache and selected
dex2oat32 even though the guest runs only arm64 processes.

Use the verified [services volume](STAGE-FRAMEWORK.md) with the existing
[ART and health lab](ART-SERVICE.md). Substitute `--framework services`
for `--framework full` on the RAM image builder. Keep the health,
composer, allocator, suspend, Zygote and KGSL options. The image
pins the new volume digest. The smaller volumes remain compatible with
their original profiles.

## What changes in RAM

- Mount a private BPF filesystem in the guest. The stock BPF loader
  runs before netd in a network namespace with no external links. Wait
  for its successful exit and property. The supervisor never writes the
  BPF completion property. This is an offline bootstrap test.
- Bring up the daemon sockets, cgroup metadata, statistics directories
  and in-kernel low memory killer. Only lmkd gets writable mounts of
  its two kernel parameters. The threshold and permission changes
  affect the temporary kernel for the remainder of this boot.
- Use the verified ART service's four file capabilities and classpaths.
  Set `dalvik.vm.dex2oat64.enabled=true` for the 64-bit runtime.
- Start storaged without a physical drive. A separate IVold endpoint is
  necessary for user volume lifecycle events. This profile does not
  mount a persistent user volume or provide charging telemetry.

## Check the logs and Binder service list

Keep the headset offline and use the same temporary transport and
automatic return procedure. Allow time for first-boot compilation.
Use the shell script entry point described in the framework lab.

```sh
/system/bin/service list
/system/bin/toybox cat /sys/module/lowmemorykiller/parameters/minfree
/system/bin/dumpsys activity processes | /system/bin/toybox grep mProcessesReady
```

Inspect the startup records for the BPF loader exit status, netd
registration, lmkd connection, ART results and system server survival.
On Pacific the loader reported 13 system and APEX objects, exited zero
and set the property. Network statistics needed its own writable
directory. After that correction and with the RAM volume test, 141
services registered. ART performed 49 optimizations and skipped 23
without failures. The framework then waited for Android audio policy.
This does not establish full Android startup or network connectivity.
Verify both boot hashes and the original slot on return.
