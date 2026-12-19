# Prism Home

A head-locked stereo menu for the Android 14 Pacific RAM boot. It opens the installed Prism Vulkan, OpenGL ES and Dawn clients and optionally Cinema. Missing packages are dimmed. The app registers a regular launcher activity and leaves the default Android home and system settings alone.

**Travel · 3DoF** describes the fixed orientation-only tracking capability of this Pacific runtime. The head-locked menu uses a stereo panel with the device's RGB optical calibration. It draws only on changes.

### Tracking-loss behavior

Select the **On tracking loss** tile to switch between **Hold view** (default) and **Fade to black**. The choice lasts for the current launcher session and survives activity recreation through saved instance state. When opening any of the three Prism demos, Home sends the boolean extra `org.gorevival.xr14.FADE_ON_LOSS`. Cinema receives no extra. The companion Pacific runtime implements the policy during tracking loss. Other clients and system settings are unaffected.

With all clients installed, test each sequence starting from the Vulkan tile. Select means Cross, D-pad Center or Enter.

| Keys | Expected result |
| --- | --- |
| Select | Open Vulkan |
| Right, Select | Open OpenGL ES |
| Down, Select | Open Dawn |
| Down, Right, Select | Open Cinema |
| Up, Select | Switch the selected tracking-loss option |
| Up, Select, Down, Select | Switch policy and open Vulkan |
| Up, Select, Down, Right, Select | Switch policy and open OpenGL ES |

Volume Up and Down cycle backward and forward across installed clients and the policy tile. Hold either for 600 ms to activate the selected tile. Starting on Vulkan, tap Volume Up, hold either key until the policy changes and release, then tap Volume Down and hold either key to launch Vulkan with the new policy.

## Build and check

Use the same exported REPO, JAVA_HOME, BUILD_TOOLS, ANDROID_JAR and client debug key as the Prism client build. Set PACIFIC_MESH to the owner's Pacific v6 file. CLIENT_KEY overrides the default local debug keystore path. Keep the resulting APK and build directory private because they include the headset's calibration.

```sh
./build.sh
mkdir -p build/test
"$JAVA_HOME/bin/javac" --release 8 -d build/test Menu.java TestMenu.java
"$JAVA_HOME/bin/java" -ea -cp build/test org.gorevival.xr14.home.TestMenu
```

The resulting activity is `org.gorevival.xr14.home/.Home`. The `PrismHome` log reports the surface size and a package availability bitmask. Vulkan, OpenGL ES, Dawn and Cinema have values 1, 2, 4 and 8 respectively. Check both eyes for a level, readable title and matching selection. Tap volume to cycle and hold either volume key for 600 ms to open. The D-pad changes selection, and Cross, Enter or D-pad Center opens it. Verify the activity returns after closing a client.

The host test covers 400 navigation cases across all package combinations, policy toggling and restoration, and the Prism-only extra selection. It cannot verify system key delivery, a specific controller's button mapping or a through-lens view.
