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
