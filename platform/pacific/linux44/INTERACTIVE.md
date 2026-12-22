# Limit CPU load in the temporary activity lab

The 4.4 build uses the performance governor by default. On one Pacific,
running repeated activity boots caused thermal hotplug events during
startup. With only CPUs 0–1 left online the boot stopped being a useful
rendering test. Leave all kernel thermal controls enabled.

Pass `--interactive-cpu` with `--activities` to the image builder. The
framework runner selects interactive scaling on both policies before
loading the sealed volume. It uses the Go's observed interactive settings
for target loads, high-speed thresholds and high-speed frequencies. The
peak requests of 1,593,600 and 1,824,000 kHz are lower than the stock
ceilings. Existing lower ceilings are left alone. The settings last only
until the RAM boot ends. This experiment is specific to Pacific. It is disabled by
default.

Look for `pacific-fw: cpu0` and `cpu2` in the kernel log. Each operation
reports zero on success. Confirm `scaling_governor`, `scaling_cur_freq`
and `scaling_max_freq` under both CPU frequency policies. Record online
cores and thermal zones throughout the test. Compare application launch,
framework startup and sustained presentation. An over-temperature event
invalidates a comparison. End that trial with the RAM lab return marker
and allow the hardware to cool. Never force a core online.
