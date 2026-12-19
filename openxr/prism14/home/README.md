# Prism Home

A head-locked stereo menu for the Android 14 Pacific RAM boot. It opens the installed Prism Vulkan, OpenGL ES and Dawn clients and optionally Cinema. Missing packages are dimmed. The app registers a regular launcher activity and leaves the default Android home and system settings alone.

**Travel · 3DoF** describes the companion Pacific OpenXR runtime. It tracks orientation only. **On tracking loss · Hold view** means the runtime retains the last valid orientation and clears its tracked flag until a fresh sample arrives. The labels describe behavior. They do not toggle system features. The menu uses a fixed stereo panel with the device's RGB optical calibration. It draws only on changes.

## Build and check

Use the same exported REPO, JAVA_HOME, BUILD_TOOLS, ANDROID_JAR and client debug key as the Prism client build. Set PACIFIC_MESH to the owner's Pacific v6 file. CLIENT_KEY overrides the default local debug keystore path. Keep the resulting APK and build directory private because they include the headset's calibration.

```sh
./build.sh
mkdir -p build/test
"$JAVA_HOME/bin/javac" --release 8 -d build/test Menu.java TestMenu.java
"$JAVA_HOME/bin/java" -ea -cp build/test org.gorevival.xr14.home.TestMenu
```

The resulting activity is `org.gorevival.xr14.home/.Home`. The `PrismHome` log reports the surface size and a package availability bitmask. Vulkan, OpenGL ES, Dawn and Cinema have values 1, 2, 4 and 8 respectively. Check both eyes for a level, readable title and matching selection. Tap volume to cycle and hold either volume key for 600 ms to open. The D-pad changes selection, and Cross, Enter or D-pad Center opens it. Verify the activity returns after closing a client.

The host test covers navigation across every package combination. It cannot verify system key delivery, a specific controller's button mapping or a through-lens view.
