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

## Navigation update cost

A selection change between app tiles redraws one 848 × 164 region, or
848 × 332 when crossing rows. GL updates the existing texture before
either eye draws. A surface recreation, changed app list, status message
or tracking policy value still requires a full panel. No bitmap
cache or second stereo texture is needed.

On a Pacific Android 14 RAM guest, 24 alternating synthetic gamepad
left/right events per build produced 24 distinct SurfaceView presents.
Median panel raster time went from 52.88 to 8.84 ms. Median Android
key time to layer present fell from 91.99 to 49.55 ms, and p95 from
120.29 to 60.65 ms. Each input was isolated between draws and matched
by monotonic interval. Includes Android dispatch and scheduling.
Excludes Bluetooth and physical scanout. These samples cover horizontal
moves. Check the policy row, cross-row movement and resume separately.

### Tracking setting transitions

The policy tile also changes the two lines of help beneath it. Moving
between an app and the policy updates the app tile (424 × 164) and
the policy and help strip (1280 × 264) separately. Changing the policy
itself or the other cached state still requires a full redraw.

For the same 24 Linux virtual-pad events per boot, median CPU raster
time fell from 62.91 to 30.66 ms. Linux write to the first native
present fence fell from 97.06 to 69.69 ms at the median and 142.73
to 101.01 ms at p95. The internal pad turned horizontal Linux keys into
vertical Android actions on this rotated display. External controllers
can take a different path. No key mapping changed.

### Selection redraw

When the app list, policy and status are unchanged, changing selection
updates only the affected tiles and any changed help strip. The panel
uses its original coordinate system. Skip drawing text and paths outside
the crop. Keep a full repaint for an invalid texture or changed content.

On the Go, switching between Vulkan and the tracking-loss tile gave these
results with the same Linux virtual gamepad, 24 measured actions per boot
and exact producer frame IDs. The CPU column covers panel rasterization.
End-to-end here starts immediately before the Linux input write and ends
at Android layer presentation. These timings exclude Bluetooth and light
output.

| Redraw | CPU median | Present median / p95 |
| --- | ---: | ---: |
| Full panel | 62.91 ms | 97.06 / 142.73 ms |
| Tile and help strip | 30.66 ms | 69.69 / 101.01 ms |
| Skip off-crop drawing too | 19.07 ms | 60.47 / 85.14 ms |
