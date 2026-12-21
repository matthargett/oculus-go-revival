# Upstream OpenXR CTS in the Pacific Android 14 RAM guest

The guest has no emulated external storage. The runner passes Catch2 a temporary output file and skips the default external XML reporter. The test APK and its loader are unchanged. This can expose loader, runtime and API-layer integration failures before individual tests begin.

Use a private, offline, storage-isolated activity guest with the diagnostic runtime discoverable by manifest or broker. The script checks the shell UID, kernel, API level, activity staging directory and absence of the boot-device directory. It stops the CTS activity before and after testing. For the duration of the run the shell-created report is writable by the app and other processes, so use only trusted guest packages.

1. Verify the Android ARM64-capable [Khronos 1.1.65.0 APK](https://github.com/KhronosGroup/OpenXR-CTS/releases/tag/openxr-cts-1.1.65.0) against SHA-256 `0f2f10c2d92114f6fb82eebd1a9e1e9eab6f94ab77d6bcff550a40767e5aa8f6` and the upstream signature. Install it unchanged as `org.khronos.openxr.cts` in the guest for user 0.
2. From `openxr/cts`, generate a script for a single group and plugin with the commands below. Stage it through the same launch directory as the activity tests. Keep the command output, including its XML delimiters, in a private timeline file.
3. Check the matching capture. Repeat for `extra`, `session` or `spaces`. Use the same plugin in both commands. Choose `Vulkan2`, `Vulkan` (legacy) or `OpenGLES`.

```sh
python3 -B report.py --guest-script --group guest/core.txt --plugin Vulkan2 > "$PRIVATE/run"
# After the guest runs that script
python3 -B report.py --guest --group guest/core.txt --plugin Vulkan2 "$PRIVATE/cts.timeline"
python3 -B test_report.py
```

Status 0 means that all selected top-level cases passed. Status 1 means a complete report with failures. Status 2 means a missing, invalid or mismatched report. A successful activity launch and empty XML count as no result. The checker verifies the graphics plugin, runtime name, filters, top-level cases and failure totals. The four disjoint groups request 24 cases and cannot establish OpenXR conformance. Verify the negotiated loader and API layer separately in the guest log.
