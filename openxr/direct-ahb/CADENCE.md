# Check actual delivery during a transport trial

Use `verify.py` for pixel correctness and rejection checks first.
The client can end 65 frames per second while only 36 get displayed.
Use a separate timing run without readback. Keep its client and server
log, its SurfaceFlinger polls and a GPU clock capture from the same boot.

From the host during the temporary RAM trial, collect read-only samples
over the whole test. The columns are uptime in seconds, GPU frequency
in Hz, maximum power level and thermal power level.

```sh
adb -s PACIFICRAM exec-out '
    test "$(uname -r)" = 4.4.302-pacific || exit 1
    cd /sys/class/kgsl/kgsl-3d0 || exit 1
    for i in $(seq 1 680); do
        read -r t rest </proc/uptime
        read -r hz <gpuclk || break
        read -r cap <max_pwrlevel || break
        read -r therm <thermal_pwrlevel || break
        echo "$t $hz $cap $therm"
        sleep .5
    done' > clocks.txt
python3 -B cadence.py vk direct-vk-time.log sf-vk.txt clocks.txt
python3 -B cadence.py gl direct-gl-time.log sf-gl.txt clocks.txt --require-hz 315000000
```

Use the merged Android output as the first file. The second is the
corresponding trial script's stdout, including the `SURFACE` headers.
The two files need matching timestamps in the guest's clock domain.
The analyzer trims both to the client's timing interval, joins actual
presentations with the [service auditor](../../platform/pacific/monado/service/audit.py)
and requires a single window covering at least 80% of the timed duration.
Report that coverage as well as the client and display rates.
GPU and pose timing triples are median, p95 and maximum milliseconds.

The optional frequency check rejects mixed samples, nonzero power or
thermal limits and gaps greater than one second, including the edges.
A constant sample series cannot rule out transitions between polls.
A 72 Hz refresh vote alone does not establish timewarp cadence.

## Two-minute deadline comparison

Use a new lab boot for each arm. Keep the service APK, runtime, display
driver, kernel, app, 72 Hz vote and sensor calibration identical. Do not
start a fixed clock trial. Set the `trial` assignment in a disposable copy
of `run.sh` to `deadline-off` or `deadline-on`. Run only that copy after
installing the service. The timed run starts after two seconds of warm-up.
The existing correctness mode still uses five seconds and readback.

Alongside the clock capture above, poll the kernel from the RAM shell.
Save lines of this form in `hints.txt`.

```sh
cd /sys/class/kgsl/kgsl-3d0 || exit 1
while read -r t rest </proc/uptime; do
    read -r min <min_pwrlevel || exit 1
    read -r status <devfreq/warp_deadline || exit 1
    echo "$t $min $status"
    sleep .5
done
```

Keep the independent thermal abort monitor running. Save its output in
`heat.txt` with one row every 2–3 seconds. Each row begins with guest
uptime in seconds, then `temp=582 online=0-3` for a 58.2 °C maximum
across TSENS and all four cores online. The script rejects early
returns. Use the producer log and SurfaceFlinger poll output from
the same boot.

```sh
python3 -B sustained.py direct-vk-time.log sf-vk.txt clocks.txt heat.txt hints.txt
```

Check that both arms retain the original min_pwrlevel, only the enabled
run has hints, actual clocks follow requests, and requests expire or
clear on teardown. Sampled counters are deltas between the first and
last kernel reads inside each window. A sample histogram cannot measure
energy. Adjacent display fence pairs crossing a block boundary are
counted only in the full run. This transport fixture does little work
in the client and cannot predict complex scene throughput.
