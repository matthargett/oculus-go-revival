#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
umask 077
source ./common.sh
mkdir -p build/classes build/lib/arm64-v8a
export USE_VK=${USE_VK:-1}
export USE_IMU=${USE_IMU:-0}
case "$USE_IMU" in 0|1) ;; *) echo 'USE_IMU must be 0 or 1' >&2; exit 2;; esac
export PACIFIC_WARP=${PACIFIC_WARP:-0}
export PACIFIC_WARP_UNIFORMS=${PACIFIC_WARP_UNIFORMS:-0}
case $PACIFIC_WARP_UNIFORMS in
    0) ;;
    1) [[ ${PACIFIC_VK_REPLAY:-0} = 1 && $USE_VK = 1 ]] || exit 2 ;;
    *) exit 2 ;;
esac
export PACIFIC_GL_SRGB=${PACIFIC_GL_SRGB:-0}
case "$PACIFIC_GL_SRGB,${PACIFIC_GL_SRGB_AUDIT:-0}" in
    0,0) ;;
    1,0|1,1) [[ $PACIFIC_WARP = 1 ]] || { echo "sRGB requires PACIFIC_WARP=1" >&2; exit 2; } ;;
    *) echo "Use PACIFIC_GL_SRGB=1 for the optional sRGB test and audit." >&2; exit 2 ;;
esac
export PACIFIC_ORDERED=${PACIFIC_ORDERED:-0}
case "$PACIFIC_ORDERED,$PACIFIC_WARP,${PACIFIC_GL_SRGB_AUDIT:-0},${PACIFIC_WARP_AUDIT:-0}" in
    0,*) ;;
    1,1,0,0) python3 -B ordered-shaders.py ;;
    *) echo 'Ordered layers require warp without capture instrumentation' >&2; exit 2 ;;
esac
export PACIFIC_DIRECT_GL=${PACIFIC_DIRECT_GL:-0}
case "$PACIFIC_DIRECT_GL,$PACIFIC_ORDERED" in
    0,*|1,1) ;;
    *) echo 'Direct GLES requires ordered layers for the general path' >&2; exit 2 ;;
esac
warp_source=warp.py
case ${PACIFIC_VK_REPLAY:-0} in
    0) ;;
    1) [[ $PACIFIC_WARP = 1 && ${PACIFIC_WARP_AUDIT:-0} = 0 && ${PACIFIC_VK_FAULTS:-0} = 0 ]] || exit 2
       python3 -B cache/warp.py
       warp_source=build/replay/warp.py ;;
    *) exit 2 ;;
esac
case $PACIFIC_WARP in
    0) ;;
    1) [[ $USE_IMU = 1 && $USE_VK = 1 && ${XR_PERF:-0} = 0 ]] || exit 2
       python3 -B lens.py "${PACIFIC_MESH:?Set PACIFIC_MESH to the private v6 mesh}" build/lens.h
       PYTHONPATH=. python3 -B "$warp_source" build/warp.h ;;
    *) exit 2 ;;
esac
bash activity-dex.sh
python3 -B prepare.py
prefix=
case ${XR_PERF:-0} in
    0) ;;
    1) python3 -B timing/runtime.py; prefix=build/profile/ ;;
    *) echo 'XR_PERF must be 0 or 1' >&2; exit 2 ;;
esac
files=("${prefix}adapter.cpp" "${prefix}display.cpp")
if [[ $PACIFIC_GL_SRGB = 1 ]]; then files+=(-DPACIFIC_GL_SRGB=1); fi
if [[ ${PACIFIC_GL_SRGB_AUDIT:-0} = 1 ]]; then files+=(-DPACIFIC_GL_SRGB_AUDIT=1); fi
if [[ $PACIFIC_WARP = 1 ]]; then files+=(-DPACIFIC_WARP); fi
case ${PACIFIC_FRAME_HISTORY:-0} in
    0) ;;
    1) [[ $PACIFIC_WARP = 1 ]] || exit 2
       files+=(-DPACIFIC_FRAME_HISTORY) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_PACKET:-0} in
    0) ;;
    1) [[ ${PACIFIC_FRAME_HISTORY:-0} = 1 && $USE_IMU = 1 ]] || exit 2
       files+=(-DPACIFIC_WARP_PACKET=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_SPLIT:-0} in
    0) [[ -z ${PACIFIC_SPLIT_US+x} ]] || exit 2 ;;
    1) [[ ${PACIFIC_WARP_HANDOFF:-0} = 1 && ${PACIFIC_GRID_ANCHOR:-0} = 1 &&
          ${PACIFIC_APP_HZ:-0} = 36 ]] || exit 2
       case ${PACIFIC_SPLIT_US:-4500} in
           4500|9500) files+=(-DPACIFIC_WARP_SPLIT=1 "-DPACIFIC_SPLIT_US=${PACIFIC_SPLIT_US:-4500}") ;;
           *) exit 2 ;;
       esac ;;
    *) exit 2 ;;
esac
case ${PACIFIC_SPLIT_SPACING:-0} in
    0) ;;
    1) [[ ${PACIFIC_WARP_SPLIT:-0} = 1 && ${PACIFIC_PUBLISH_GUARD:-0} = 1 &&
          ${PACIFIC_SPLIT_US:-0} = 9500 ]] || exit 2
       files+=(-DPACIFIC_SPLIT_SPACING=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_SLACK:-0} in
    0) ;;
    1) [[ ${PACIFIC_WARP_PACKET:-0} = 1 && ${PACIFIC_WARP_HANDOFF:-0} = 1 &&
          ${PACIFIC_GRID_ANCHOR:-0} = 1 && ${PACIFIC_APP_HZ:-0} = 36 &&
          ${PACIFIC_GRID_LEAD_US:-0} = 3500 ]] || exit 2
       files+=(-DPACIFIC_WARP_SLACK=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_AUDIT:-0} in
    0) ;;
    1) [[ $PACIFIC_WARP = 1 ]] || exit 2
       files+=(-DPACIFIC_WARP_AUDIT) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_EYE_BUFFERS:-3} in
    3) ;;
    2) [[ $PACIFIC_WARP = 1 ]] || exit 2
       files+=(-DPACIFIC_DOUBLE_BUFFER) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_GRID:-0} in
    0) ;;
    1) [[ $PACIFIC_WARP = 1 ]] || exit 2
       files+=(-DPACIFIC_GRID=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_GRID_ANCHOR:-0} in
    0) ;;
    1) [[ ${PACIFIC_GRID:-0} = 1 ]] || exit 2
       lead=${PACIFIC_GRID_LEAD_US:-9000}
       [[ "$lead" =~ ^(0|[1-9][0-9]{0,4})$ && "$lead" -lt 13904 ]] || exit 2
       files+=(-DPACIFIC_GRID_ANCHOR=1 "-DPACIFIC_GRID_LEAD_NS=$((lead*1000))") ;;
    *) exit 2 ;;
esac
case ${PACIFIC_GL_SCAN:-0} in
    0) ;;
    # Keep the half-rate Vulkan handoff and repeat predictors unchanged.
    1) [[ $PACIFIC_DIRECT_GL = 1 && ${PACIFIC_GRID_ANCHOR:-0} = 1 &&
          ${PACIFIC_APP_HZ:-36} = 36 && ${PACIFIC_WARP_SPLIT:-0} = 0 &&
          ${PACIFIC_WARP_DRAIN:-0} = 0 && ${PACIFIC_WARP_SLACK:-0} = 0 ]] || exit 2
       files+=(-DPACIFIC_GL_SCAN=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_GL_ROLLING:-0} in
    0) ;;
    1) [[ ${PACIFIC_GL_SCAN:-0} = 1 ]] || exit 2
       files+=(-DPACIFIC_GL_ROLLING=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_HANDOFF:-0} in
    0) ;;
    1) [[ ${PACIFIC_GRID:-0} = 1 && $USE_VK = 1 ]] || exit 2
       files+=(-DPACIFIC_WARP_HANDOFF=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_GRACE:-0} in
    0) ;;
    1) [[ ${PACIFIC_WARP_HANDOFF:-0} = 1 && ${PACIFIC_APP_HZ:-0} = 36 &&
          ${PACIFIC_GRID_ANCHOR:-0} = 1 && $lead = 3500 ]] || exit 2
       files+=(-DPACIFIC_WARP_GRACE=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_EARLY:-0} in
    0) ;;
    1) [[ ${PACIFIC_WARP_GRACE:-0} = 1 ]] || exit 2
       files+=(-DPACIFIC_WARP_EARLY=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_PUBLISH_GUARD:-0} in
    0) ;;
    1) [[ ${PACIFIC_WARP_HANDOFF:-0} = 1 && ${PACIFIC_FRAME_HISTORY:-0} = 1 &&
          ${PACIFIC_GRID_ANCHOR:-0} = 1 && ${PACIFIC_APP_HZ:-0} = 36 && $lead = 3500 ]] || exit 2
       files+=(-DPACIFIC_PUBLISH_GUARD=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_TICKETS:-0} in
    0) ;;
    1) [[ ${PACIFIC_WARP_HANDOFF:-0} = 1 && ${PACIFIC_FRAME_HISTORY:-0} = 1 ]] || exit 2
       files+=(-DPACIFIC_WARP_TICKETS=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_SLOW_GATE:-0} in
    0) ;;
    1) [[ ${PACIFIC_WARP_TICKETS:-0} = 1 && ${PACIFIC_WARP_EARLY:-0} = 1 ]] || exit 2
       files+=(-DPACIFIC_WARP_SLOW_GATE=1) ;;
    *) exit 2 ;;
esac
case ${PACIFIC_WARP_DRAIN:-0} in
    0) ;;
    1) [[ ${PACIFIC_GRID_ANCHOR:-0} = 1 && ${PACIFIC_FRAME_HISTORY:-0} = 1 ]] || exit 2
       # The repeat prediction requires the tested two-to-one cadence.
       [[ ${PACIFIC_APP_HZ:-0} = 36 && $lead = 3500 ]] || exit 2
       files+=(-DPACIFIC_WARP_DRAIN=1) ;;
    *) exit 2 ;;
esac
variant=check
manifest=AndroidManifest.xml
# Only the WSI translation unit uses generated source in replay mode.
if [[ ${PACIFIC_VK_REPLAY:-0} = 1 ]]; then prefix=build/replay/; fi
if [[ $USE_IMU = 1 ]]; then
    files+=(-DPACIFIC_IMU)
    variant=imu
    manifest=build/AndroidManifest.xml
    sed -e 's/versionCode="15"/versionCode="16"/' -e 's/display prototype/BMI055 diagnostic/' \
        AndroidManifest.xml > "$manifest"
fi
case ${PACIFIC_VK_FAULTS:-0} in
    0) if [[ $USE_VK = 1 ]]; then files+=(-DGFX_VK "${prefix}wsi.cpp" -lvulkan); fi ;;
    1) [[ $PACIFIC_WARP = 1 && ${PACIFIC_WARP_AUDIT:-0} = 0 && ${PACIFIC_VK_REPLAY:-0} = 0 ]] || exit 2
       python3 -B faults/phase.py warp
       files+=(-DGFX_VK build/wsi-fault.cpp -lvulkan) ;;
    *) exit 2 ;;
esac
lib=build/lib/arm64-v8a/libpacificxr.so
"$TOOL/aarch64-linux-android34-clang++" -std=c++17 -O2 -mcpu=kryo -fPIC -shared -nostdlib++ -fno-exceptions -fno-rtti \
  -fvisibility=hidden -I. -I"$HYPERXR/src" -I"$HYPERXR/include" \
  "${files[@]}" -lEGL -lGLESv3 -llog -landroid -ldl -Wl,--no-undefined,-s,-soname,libpacificxr.so,--version-script,exports.map -o "$lib"
"$TOOL/llvm-readelf" --dyn-syms "$lib" |grep xrNegotiate
javac --release 8 -cp "$ANDROID_JAR" -d build/classes RuntimeService.java
"$JAVA_HOME/bin/java" -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" --output build build/classes/org/gorevival/openxr/RuntimeService.class
"$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest "$manifest" -o build/base.apk
(cd build; zip -q base.apk classes.dex lib/arm64-v8a/libpacificxr.so)
"$BUILD_TOOLS/zipalign" -f -p 4 build/base.apk build/aligned.apk
out=pacificxr14-$variant-gl.apk
if [[ $USE_VK = 1 ]]; then out=pacificxr14-$variant.apk; fi
ks=${RUNTIME_KEY:-"$REPO/openxr/runtime/build/debug.keystore"}
local_key
"$BUILD_TOOLS/apksigner" sign --ks "$ks" --ks-pass pass:android --out "$out" build/aligned.apk
"$BUILD_TOOLS/apksigner" verify "$out"
