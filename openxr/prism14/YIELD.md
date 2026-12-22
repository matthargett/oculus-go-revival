# Give timewarp a turn between Vulkan submissions

An experiment for the single-threaded Pacific Prism producer. On a shared
Vulkan queue the compositor normally cannot submit while Prism owns the
swapchain images. This test allows one specific exception.

1. Acquire the next two images. Submit the scene pass for both eyes.
2. While entirely idle on the host queue, call the private
   `xrYieldWarpPACIFIC(XrSession)` function through the loader.
3. The worker may enqueue a warp of the **previous** published pair.
   The two reservations remain in force. Reacquiring either previous
   image invalidates that pair in the existing transfer path.
4. Regain exclusive queue use. Submit lighting and both resolves with
   one completion fence. Release both images and publish at xrEndFrame.

No new eye becomes visible at the midpoint. The producer must not be
multithreaded or access the queue concurrently. The worker consumes
permission while it owns the queue mutex, even if a timeout races the
submit. A missed ticket returns XR_TIMEOUT_EXPIRED and the tail can run.
The monotonic deadline limits the requested wait, not the time taken to
relock after a driver call. Shutdown and device failure take precedence.

## Run

Use the anchored 36/72 Hz handoff configuration in [HANDOFF.md](HANDOFF.md)
with `PACIFIC_WARP_SPLIT=1`. Pair it with the optional two-submit client.
The phase moves from 0.7 ms after to 4.5 ms before the repeat slot, for
both control and yield. Set `PACIFIC_SPLIT_US=9500` to try a 9.5 ms head start. The control submits its two command buffers
without the private call. Check XR_LOAN for grants, skips and timeouts.
Measure fresh and repeated posts separately with [PACKET.md](PACKET.md).
This private function is not part of the OpenXR API or intended for
arbitrary clients. Leave the option off on a general-purpose runtime.

Run the boundary and single-use checks from this directory.

```sh
for us in 4500 9500; do
  c++ -std=c++17 -DPACIFIC_SPLIT_US="$us" test-split.cpp -o /tmp/prism-loan && /tmp/prism-loan
done
```

## Measure scene spacing across a handoff

With a 9.5 ms lead and the publication guard enabled, try
`PACIFIC_SPLIT_SPACING=1`. The heavy scene and its much smaller tail can
finish far apart. For a granted handoff only, keep a scheduled start when
the preceding scene submit returned between 21 ms and one app period
before the slot, and publication preceded it by at least 4 ms. This
timestamp bounds submission spacing. It cannot establish GPU completion.

Run 215 on the Go recovered 53 starts and raised the displayed scene rate
from 35.12 to 35.75 fps. Three submitted pairs went unseen, up from one.
Keep this experiment off until there is a gain in delivery too.

```sh
c++ -std=c++17 -Wall -Werror test-spacing.cpp -o /tmp/prism-spacing && /tmp/prism-spacing
python3 -B test_split_report.py
python3 -B split_report.py boost.log.gz
```

The report uses complete 72-frame blocks after the final launch marker.
Guard and spacing counts cover the full launch, including partial blocks.
