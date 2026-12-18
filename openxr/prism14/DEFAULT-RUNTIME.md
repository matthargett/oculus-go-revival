# Set a single default runtime on a disposable Android 14 Go

After installing all five packages on a fresh guest, the installable
broker (version 6) found the runtime service but returned an empty cursor.
Its chooser looks for a matching selected_runtime preference. There was
no saved choice in the empty profile. All three Activities opened and
then returned XR_ERROR_RUNTIME_UNAVAILABLE before rendering.

When testing the installable broker alone, choose Pacific XR in its
Activity first. For automated tests on an empty Go image with a known
runtime, there is a second option. Package a read-only device default
in the runtime itself. The unmodified Khronos loader queries the
installable broker first and uses its standard system provider URI as
a fallback. This does not grant the runtime system privileges. The
provider returns its own installed library directory and filename for
OpenXR 1, arm64-v8a only, and declines to run outside the RAM guest.

Only install this variant on an isolated guest you control that has no
system broker. It declares the system broker authority. It is unsuitable
for a phone, a consumer distribution or a multi-runtime user profile.
The APK supplying that authority can select code that runs inside apps.
Use the same trusted checkout and signing key as the runtime build.

After building the runtime and before launching the five-package test in
[README.md](README.md), run the following in the same build directory.

```sh
USE_IMU=1 ./default-runtime.sh
```

For the fixed-view runtime use USE_IMU=0. Check that the build verifies
the input APK and compares the extracted ARM64 library against the local
build both before and after signing. Substitute the resulting -default.apk
for the runtime only. Keep the installable broker and the original Prism
clients. Start with a fresh RAM guest. The system broker query should
log PacificBroker, followed by loader negotiation. Check the resumed
Activity and the eye comparison separately.
