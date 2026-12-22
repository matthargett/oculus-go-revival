# Session synchronization in the Android 14 experiment

The [session lifecycle](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html#session-lifecycle)
distinguishes starting a running session from synchronizing its frame
loop. The [Khronos CTS layer](https://github.com/KhronosGroup/OpenXR-CTS/blob/openxr-cts-1.1.65.0/src/conformance/conformance_layer/Session.cpp#L96-L116)
checks whether at least one successful frame has been submitted. In
the previous adapter HyperXR queued SYNCHRONIZED inside BeginSession.
The unmodified space group on the Go generated 12 such warnings on each
of Vulkan2 and GLES, even when all six cases passed.

The Android 14 adapter now records completion only on successful
xrEndFrame, including an empty initial frame with shouldRender false.
On the next event poll, a live surface permits VISIBLE after
SYNCHRONIZED. Android window focus controls FOCUSED. Every new run
starts with the frame gate closed. A requested exit or loss of the
surface during startup can still require the shutdown path through
SYNCHRONIZED to STOPPING. The latter rare event may still produce a CTS
warning. This change leaves the Android 7.1 runtime untouched.

Run `python3 -B -m unittest test_session_sync`.
For hardware checks, use the [guest CTS](../cts/guest/README.md) with
the session and spaces groups. Verify the conformance API layer is active
and inspect the complete app logs for warnings and transition errors,
including during shutdown. XML success alone does not show these.
