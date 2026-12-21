# Pacific cross-process Vulkan probe

This standalone Android 14 lab APK asks whether the two halves of an XR
runtime could share full-size eyes and synchronize their Vulkan work on the
installed graphics stack. It needs a running framework and GPU. There is no
dependency on an OpenXR runtime, Play Services, privileged app permissions or
a persistent OS installation.

The foreground activity binds a non-exported service in a second process
under the same app UID. Binder passes one end of a private Unix socket pair.
Each process creates its own Vulkan 1.1 instance, logical device and queue.
The producer allocates two 1280 × 1440 RGBA8 Android hardware buffers, imports
each into dedicated Vulkan memory and sends each handle once. The receiver
imports those handles into its own device.

Three submissions clear both eyes with different color pairs. Acquires and
releases transfer ownership via the external queue family between compatible
devices on the same driver. Each handoff exports a binary semaphore as a
real sync FD, passes it with SCM_RIGHTS and imports it temporarily on the
other queue. The receiver signals another sync FD after compute sampling.
The producer waits on it before overwriting the eyes, including an explicit
final reacquire. Both sides export before waiting on their own command
completion fence. There is no CPU staging of either eye.

The compute shader checks every texel against its expected color. Only 24
bytes of statistics per pair are read on the CPU. The colors distinguish
swapped, stale, blank and partially updated eyes. Uniform colors cannot
establish optical geometry or orientation. The local waits intentionally
serialize resource reuse. Passing here does not establish overlapping GPU
work, latency, compositor output, cross-UID authorization or XR conformance.

## Build and check

Use an isolated writable copy. Supply ANDROID_NDK_HOME, JAVA_HOME for JDK
17, BUILD_TOOLS with Android build tools 34 including D8, ANDROID_JAR for
the platform stubs and SHADER_TOOLS containing glslc and spirv-val. The build
makes a local diagnostic signing key. Keep it and all artifacts private.

    bash build.sh
    python3 -B test_check.py

On the disposable guest only, install ipc.apk for arm64-v8a and launch
`org.gorevival.xr14.ipc/.Probe`. The activity exits on completion. Capture
one launch in the guest log collector's tag and message format, with lines
beginning `PacificIPC `. Run `python3 -B check.py sample.log` to require
distinct PIDs, two imports per process, all six synchronization transfers,
all three GPU readouts and a final success marker. A launch result from the
activity manager alone is insufficient.

## Separate package UIDs

Run `bash build.sh split` for ipc-service.apk and ipc-client.apk. The
two APKs share a local signing identity, run as different app UIDs, and
explicitly name each other. Install the service first. A signature-level
permission gates service binding. Before passing the socket the client
checks the installed receiver's signature and UID. Before accepting it the
receiver checks the calling UID with Binder, enforces the permission, and
checks the client package's signature. This restricts the lab service to
the specific signed client. Arbitrary third-party clients would need an
independent broker authorization and lifetime policy.

The `ipc2` shell snippet fits the disposable guest runner. It checks the
kernel, Android release, guest marker and absence of boot block devices
before installing either APK. Capture the package listing and launch result
as ipc2.timeline and the tag/message log as ipc2.log.

    python3 -B check.py ipc2.log --uids ipc2.timeline

This adds a check that the two app UIDs reported by Package Manager match
the identities observed during the Binder transaction. The single-package
variant stays available through plain `bash build.sh`.
