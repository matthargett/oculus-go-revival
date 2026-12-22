# Cold-start mailbox timing control

Use the pinned WebGPU input-selection benchmark only. Set
`PACIFIC_XR_PRIME=2` alongside `PACIFIC_PACKED=lod-benchmark`. Keep the
other benchmark settings identical for cold trials with and without
this switch. Native geometry, bundles and two slots can be selected with
`PACIFIC_SCALE=1 PACIFIC_ENCODER=bundle PACIFIC_MESH=original PACIFIC_QUEUE=two`.
Use a fresh browser process for each cold trial and count aborted
launches separately. The switch is off unless explicitly requested.

The page installs its projection layer before requesting local-floor.
The control waits for two genuine immersive callbacks after that request
succeeds, then passes the same space to the app. Neither callback requests
a pose or subimage, submits GPU work or advances the app benchmark.
The app receives every callback it requests. The observer sees only
the app callbacks. Require `-prime2`, `prime.delivered == 2`, `checks.prime`
and the existing full workload checks. These are diagnostic runs.

In M162 the browser can start a pending frame before processing a change in
enabled composition layers. A nonempty mailbox vector carrying a previous
layer ID could reach Blink, which looks up the projection destination late
during the texture-array copy. An unqueried frame skips that copy. Recovery
after these extra frames would be consistent with a startup race, and
would still need both producer and consumer layer-ID traces to identify
its cause. Completely empty vectors or later mismatches may still stall
or abort. Keep the missing-image patch for a rebuilt browser.
