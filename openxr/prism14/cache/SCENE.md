# Optional two-pass Vulkan scene replay

Replaying native multiview commands left the first eye stale on the
tested A530. Both ordinary and simultaneous-use command buffers failed
the paired capture check despite passing static checks. The default
producer keeps native multiview and records fresh commands each frame.

To test producer replay alongside [warp replay](README.md), set
`PACIFIC_VK_SPLIT_REPLAY=1` before building the clients and verifying
the APKs. Run `python3 -B cache/test_scene.py` as well. This setting
changes only the Vulkan producer. It is incompatible with per-API
fault probes and GPU timers. It does not enable Vulkan multiview.
Rebuild with `PACIFIC_VK_SPLIT_REPLAY=0` for native multiview.

The replay producer records two scene passes, two lighting passes
and two resolves. The first four passes use separate 2D attachment
views of each two-layer image. Shaders sample the original array and
select the layer with an eye-specific uniform. A slot is indexed by
left-eye image. A changed right-eye image invalidates the recording.
Wait for the slot fence before recording again or updating either
256-byte dynamic uniform range. All poses and animation constants
are written for both eyes on every frame.

Check XR_REPLAY scene and warp counts separately, measure actual
presentation timing and run both static and chronological eye checks.
Keep private APKs, raw frames and calibration files local.
