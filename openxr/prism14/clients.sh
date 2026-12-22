#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
umask 077
source ./common.sh
cc="$TOOL/aarch64-linux-android34-clang"
s="$REPO/openxr/scene"
d="${DAWN_BUILD:-$s/build/dawn}"
glue="$ANDROID_NDK_HOME/sources/android/native_app_glue"
loader=${KHR_LOADER:?Set KHR_LOADER to the ARM64 loader extracted from the Khronos 1.1.65 AAR}
broker=${BROKER_APK:-"$REPO/openxr/loader/build/broker.apk"}
printf '%s  %s\n' 49a3cb45735a23e596711ba3127e407cd34a0ce2ed09dbd4f1d1839006b96d0f "$loader" \
    010e67bdd196ab156e0d4a689c9ba5a65b927526a5f1f57319548e64ff495330 "$broker" | shasum -a 256 -c -
if (( $# == 0 )); then set -- gles vulkan dawn; fi
mkdir -p clients/{classes,build}
cp "$s"/{prism.cpp,prism.h,gles.cpp,vulkan.cpp,quality.h,shaders.py,*.glsl} clients/
cp "$s"/dawn/{renderer.cpp,prism.wgsl,start.h,stereo.h} clients/
cp "$broker" broker.apk
javac --release 8 -cp "$ANDROID_JAR" -d clients/classes PrismSurface.java
java -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" --output clients clients/classes/org/gorevival/xr14/PrismSurface.class
cd clients
prefix=
python3 -B ../scaling/client.py
case ${XR_SHADOW_CULL:-0} in
    0) ;;
    1) python3 -B ../scaling/shadow.py ;;
    *) echo 'XR_SHADOW_CULL must be 0 or 1' >&2; exit 2 ;;
esac
case ${XR_DETAIL:-0} in
    0) ;;
    1) python3 -B ../scaling/detail.py ;;
    *) echo 'XR_DETAIL must be 0 or 1' >&2; exit 2 ;;
esac
case ${XR_BEAM_LOD:-0} in
    0) ;;
    1) python3 -B ../scaling/lighting.py ;;
    *) echo 'XR_BEAM_LOD must be 0 or 1' >&2; exit 2 ;;
esac
case ${XR_GPU:-0} in
    0) ;;
    1) python3 -B ../timing/clients.py; prefix=profile/ ;;
    *) echo 'XR_GPU must be 0 or 1' >&2; exit 2 ;;
esac
case ${PACIFIC_PACKET_PROBE:-0} in
    0) ;;
    1|pressure|relief)
        [[ ${XR_GPU:-0} = 0 && ${PACIFIC_VK_FAULTS:-0} = 0 && ${PACIFIC_VK_SPLIT_REPLAY:-0} = 0 && ${PACIFIC_VK_SUBPASS_REPLAY:-0} = 0 && ${PACIFIC_VK_SPARE_REPLAY:-0} = 0 ]] || exit 2
        if [[ $PACIFIC_PACKET_PROBE != 1 ]]; then
            [[ $# = 1 && $1 = vulkan ]] || exit 2
        fi
        python3 -B ../packets/inject.py "$PACIFIC_PACKET_PROBE" ;;
    *) echo 'PACIFIC_PACKET_PROBE must be 0, 1, pressure or relief' >&2; exit 2 ;;
esac
"$cc" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o glue.o
case ${PACIFIC_VK_MRT_PROBE:-} in
    '') ;;
    single|paired) [[ ${PACIFIC_VK_SUBPASS_REPLAY:-0} = 1 ]] || exit 2 ;;
    *) exit 2 ;;
esac
case ${PACIFIC_VK_STEREO_TEST:-0}:${PACIFIC_VK_SUBPASS_REPLAY:-0}:${PACIFIC_VK_SPARE_REPLAY:-0} in
    0:*) ;;
    1:1:0|1:0:1|negative:1:0) [[ -z ${PACIFIC_VK_MRT_PROBE:-} ]] || exit 2 ;;
    *) exit 2 ;;
esac
case ${PACIFIC_VK_SAMPLES:-}:${PACIFIC_VK_SAMPLE_RATE:-0} in
    :0) ;;
    1:0|2:0|4:0|2:1|4:1)
        [[ ${PACIFIC_VK_SUBPASS_REPLAY:-0} = 1 && ${PACIFIC_VK_STEREO_TEST:-0} = 0 && -z ${PACIFIC_VK_MRT_PROBE:-} ]] ||
            { echo 'Sample tests need paired Vulkan subpasses without a stereo or target probe' >&2; exit 2; } ;;
    *) echo 'Expected 1, 2 or 4 samples. Per-sample shading requires 2 or 4.' >&2; exit 2 ;;
esac
case ${PACIFIC_VK_RESOLVE:-} in
    '') ;;
    ray|pixel|both)
        if [[ ! -f ../scaling/detail.py || ! -f ../scaling/client.py ]] ||
           ! grep -Fq 'vec3 ray=floorRay(at,view);' resolve.glsl; then
            echo 'Merge Prism scaling and checkerboard detail, then build with XR_DETAIL=1' >&2
            exit 2
        fi
        [[ ${XR_DETAIL:-0} = 1 && -n ${XR_RENDER_WIDTH:-} &&
           -z ${XR_EYE_WIDTH:-} && -z ${PACIFIC_VK_MRT_PROBE:-} &&
           -z ${PACIFIC_VK_SAMPLES:-} && ${PACIFIC_VK_STEREO_TEST:-0} != negative &&
           ( ${PACIFIC_VK_SUBPASS_REPLAY:-0} = 1 || ${PACIFIC_VK_SPARE_REPLAY:-0} = 1 ) ]] ||
            { echo 'Resolve tests need native outputs, floor detail, and multiview replay' >&2; exit 2; } ;;
    *) echo 'Expected ray, pixel or both' >&2; exit 2 ;;
esac
case ${PACIFIC_VK_RESOLVE_COMPARE:-0} in
    0) ;;
    1) [[ ${PACIFIC_VK_RESOLVE:-} = both && ${PACIFIC_VK_STEREO_TEST:-0} = 1 ]] || exit 2 ;;
    *) exit 2 ;;
esac
scene_replay=0
case ${PACIFIC_VK_SPLIT_REPLAY:-0}:${PACIFIC_VK_SUBPASS_REPLAY:-0}:${PACIFIC_VK_SPARE_REPLAY:-0} in
    0:0:0) python3 -B shaders.py "$SHADER_TOOLS" ;;
    1:0:0|0:1:0|0:0:1) scene_replay=1
       [[ ${XR_GPU:-0} = 0 && ${PACIFIC_VK_FAULTS:-0} = 0 ]] || exit 2
       python3 -B ../cache/scene.py
       if [[ -n ${PACIFIC_VK_SAMPLES:-} ]]; then
           python3 -B ../cache/msaa.py "$PACIFIC_VK_SAMPLES" "${PACIFIC_VK_SAMPLE_RATE:-0}"
       fi
       if [[ -n ${PACIFIC_VK_RESOLVE:-} ]]; then
           if [[ ${PACIFIC_VK_RESOLVE_COMPARE:-0} = 1 ]]; then
               python3 -B replay-shaders.py "$SHADER_TOOLS"
               python3 -B ../cache/compare.py
           fi
           python3 -B ../cache/resolve.py "$PACIFIC_VK_RESOLVE"
       fi
       python3 -B replay-shaders.py "$SHADER_TOOLS" ;;
    *) exit 2 ;;
esac
python3 -B -c 'import pathlib as p;p.Path("shader.h").write_text("constexpr const char prismShader[]=R\"wgsl(" +p.Path("prism.wgsl").read_text()+ ")wgsl\";\n")'
ks=${CLIENT_KEY:-"$s/build/debug.keystore"}
local_key
for name in "${@:-}"; do
    [[ -n "$name" ]] || { echo "provide gles vulkan dawn"; exit 1; }
    dir=$name/lib/arm64-v8a
    mkdir -p "$dir"
    cp "$loader" "$dir/libopenxr_loader.so"
    cp classes.dex "$name/"
    python3 -B - "$s/AndroidManifest.xml" "$name" "${PACIFIC_PANEL_NATIVE:-0}" <<'PY'
from pathlib import Path
import sys
n=sys.argv[2]
s=Path(sys.argv[1]).read_text().replace('org.gorevival.prism','org.gorevival.xr14.'+n).replace('"25"','"34"')
native=sys.argv[3]
if native not in ('0','1'):
    raise SystemExit("Expected PACIFIC_PANEL_NATIVE=0 or 1")
if native=='1':
    assert s.count('android:screenOrientation="landscape"')==1
    s=s.replace('android:screenOrientation="landscape"', 'android:screenOrientation="portrait"')
s=s.replace('android:versionCode="1"','android:versionCode="3"')
# Once another fullscreen task takes over, let NativeActivity run its teardown.
# A paused XR session still owns both triple-buffered swapchains.
assert s.count('android:launchMode="singleTask"')==1
s=s.replace('android:launchMode="singleTask"',
            'android:launchMode="singleTask" android:noHistory="true"')
s=s.replace('android:hasCode="false"','android:hasCode="true"').replace('android.app.NativeActivity','org.gorevival.xr14.PrismSurface')
s=s.replace('android:label="Prism"','android:label="Prism 14 '+n+'"')
s=s.replace('    <application ','''    <queries>
        <package android:name="org.gorevival.openxr"/>
        <package android:name="org.khronos.openxr.runtime_broker"/>
        <provider android:authorities="org.khronos.openxr.runtime_broker"/>
        <provider android:authorities="org.khronos.openxr.system_runtime_broker"/>
    </queries>
    <application ''')
Path(n,'AndroidManifest.xml').write_text(s)
PY
    opts=(-nostdlib++ -std=c++17)
    files=(classes.dex lib/arm64-v8a/libopenxr_loader.so lib/arm64-v8a/libprism.so)
    case "$name" in
      gles) backend=("${prefix}gles.cpp" -lEGL -lGLESv3);;
      vulkan)
        case ${PACIFIC_VK_FAULTS:-0} in
          0) backend=(-DPRISM_VK "${prefix}vulkan.cpp" -lvulkan) ;;
          1) [[ ${XR_GPU:-0} = 0 && ${PACIFIC_VK_REPLAY:-0} = 0 ]] || exit 2
             python3 -B ../faults/phase.py scene
             backend=(-DPRISM_VK vulkan-fault.cpp -lvulkan) ;;
          *) exit 2 ;;
        esac ;;
      dawn)
         opts=(-std=c++20 -static-libstdc++ -ffunction-sections -fdata-sections -Wl,--gc-sections,--exclude-libs,ALL -I"$d/dawn-headers/include")
         case ${PACIFIC_DAWN_EYE_UNIFORM:-0}:${PACIFIC_DAWN_VULKAN:-0} in
           0:*) ;;
           1:1|1:verify)
             opts+=(-DPRISM_DAWN_EYE_UNIFORM)
             python3 -B ../dawn-vk/uniform.py ;;
           *) echo 'PACIFIC_DAWN_EYE_UNIFORM=1 requires Dawn Vulkan' >&2; exit 2 ;;
         esac
         case ${PACIFIC_DAWN_VULKAN:-0} in
           0) backend=("${prefix}renderer.cpp" "$d"/arm64-v8a/libwebgpu_dawn.a -lEGL -lGLESv3 -lz) ;;
           1|verify)
             [[ $# == 1 && $1 == dawn && ${XR_GPU:-0} == 0 && ${PACIFIC_PACKET_PROBE:-0} == 0 &&
                ${XR_RENDER_WIDTH:-0} == 640 && ${XR_EYE_WIDTH:-1280} == 1280 ]] || {
               echo 'Dawn Vulkan requires only dawn, XR_RENDER_WIDTH=640 and no GPU/packet instrumentation' >&2
               exit 2
             }
             printf '%s  %s\n' 6d77c0032dfbd5f5af35e0dabcf31658ab84f7ceeeb68e54b1f0faa92df250e4 \
                 "$d"/arm64-v8a/libwebgpu_dawn.a | shasum -a 256 -c -
             opts+=(-DPRISM_DAWN_VULKAN_ONLY -DPRISM_VK -Wl,--wrap=dlsym)
             python3 -B ../dawn-vk/prepare.py "$PACIFIC_DAWN_VULKAN"
             case ${PACIFIC_DAWN_COMPARE:-0}:${PACIFIC_DAWN_VULKAN} in
               0:*) ;;
               1:verify) opts+=(-DPRISM_DAWN_COMPARE) ;;
               *) echo 'PACIFIC_DAWN_COMPARE=1 requires Dawn Vulkan verification' >&2; exit 2 ;;
             esac
             case ${PACIFIC_DAWN_EXTREMA:-0} in
               0) ;;
               1) opts+=(-DPRISM_DAWN_EXTREMA) ;;
               *) echo 'PACIFIC_DAWN_EXTREMA must be 0 or 1' >&2; exit 2 ;;
             esac
             if [[ $PACIFIC_DAWN_VULKAN == verify ]]; then opts+=(-DPRISM_DAWN_VERIFY); fi
             backend=(../dawn-vk/renderer.cpp "$d"/arm64-v8a/libwebgpu_dawn.a -lvulkan -lz) ;;
           *) echo 'PACIFIC_DAWN_VULKAN must be 0, 1 or verify' >&2; exit 2 ;;
         esac
         mkdir -p "$name/assets/licenses"
         cp "$d/dawn-license.txt" "$name/assets/licenses/"
         files+=(assets/licenses/dawn-license.txt);;
      *)exit 1;;
    esac
    app=prism.cpp
    if [[ $name = vulkan && $scene_replay = 1 ]]; then
        backend=(-DPRISM_VK replay-vulkan.cpp -lvulkan)
    fi
    case ${PACIFIC_VK_INTERLEAVE:-0} in
        0) ;;
        control|yield|profile|profile-control|profile-base)
            [[ $# = 1 && $name = vulkan && ${PACIFIC_VK_SPARE_REPLAY:-0} = 1 &&
               ${PACIFIC_VK_STEREO_TEST:-0} = 1 && ${PACIFIC_VK_RESOLVE_COMPARE:-0} = 0 ]] ||
                { echo 'Interleaving requires a single Vulkan build with guarded spare-view replay' >&2; exit 2; }
            python3 -B ../cache/interleave.py "$PACIFIC_VK_INTERLEAVE"
            app=interleave-prism.cpp
            backend=(-DPRISM_VK interleave-vulkan.cpp -lvulkan) ;;
        *) echo 'Expected PACIFIC_VK_INTERLEAVE=0, control, yield, profile, profile-base or profile-control' >&2; exit 2 ;;
    esac
    "${cc}++" -O2 -mcpu=kryo -fPIC -shared -fno-rtti -fno-exceptions -I"$glue" -I"$HYPERXR/include" -I. \
        "${opts[@]}" "$app" glue.o -L"$dir" "${backend[@]}" -lopenxr_loader -landroid -llog -ldl \
        -Wl,--no-undefined,-s -o "$dir/libprism.so"
    "$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest "$name/AndroidManifest.xml" -o "$name/base.apk"
    (cd "$name"; zip -q base.apk "${files[@]}")
    "$BUILD_TOOLS/zipalign" -f -p 4 "$name/base.apk" "$name/aligned.apk"
    out="../prism14-full-$name.apk"
    "$BUILD_TOOLS/apksigner" sign --ks "$ks" --ks-pass pass:android --out "$out" "$name/aligned.apk"
    "$BUILD_TOOLS/apksigner" verify "$out"
    unzip -p "$out" lib/arm64-v8a/libopenxr_loader.so | cmp - "$loader"
    "$BUILD_TOOLS/aapt" dump badging "$out"|grep -E '^package:|^launchable-activity:'
done
