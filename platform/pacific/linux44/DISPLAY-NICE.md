# Test display service scheduling during a Pacific RAM boot

A late SurfaceFlinger commit can cost a panel interval even when the
warp finished in time. Add `--display-nice` to an existing
`lineage_lab.py --activities --composer` build to test a higher normal
scheduling priority. The default leaves niceness unchanged.

Before the normal UID change, the children for SurfaceFlinger and HWC
request niceness −10. Other HALs keep the existing behavior. This switch
does not enable real-time scheduling or change the kernel RT budget.
A service can change priorities after startup. Check the live main and
binder threads before interpreting the results.

For a comparison, hold the runtime, display phase, scene, trace settings
and CPU policy fixed. Check scheduler delays, present intervals and
producer frame times. A run that also changes warp lead or drains queued
frames cannot isolate the effect of the scheduling switch.

Run `python3 -B -m unittest test_display_nice` for the option checks.
