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
case ${XR_GPU:-0} in
    0) ;;
    1) python3 -B ../timing/clients.py; prefix=profile/ ;;
    *) echo 'XR_GPU must be 0 or 1' >&2; exit 2 ;;
esac
python3 -B - <<'PY'
from pathlib import Path
p=Path('prism.cpp')
s=p.read_text()
start=s.index('        char w[PROP_VALUE_MAX]')
end=s.index('        Quality q;',start)
s=s[:start]+'        const char *w="1280",*h="1440",*ffr="0",*c="0";\n'+s[end:]
s=s.replace('if (!quality(q,w,h,ffr,c))', 'if (!quality(q,w,h,ffr,c) || q.width!=1280 || q.inner!=1280 || q.height!=1440 || q.innerHeight!=1440 || q.center!=1.f)')
p.write_text(s)
PY
"$cc" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o glue.o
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
      vulkan) backend=(-DPRISM_VK "${prefix}vulkan.cpp" -lvulkan);;
      dawn)
         opts=(-std=c++20 -static-libstdc++ -ffunction-sections -fdata-sections -Wl,--gc-sections,--exclude-libs,ALL -I"$d/dawn-headers/include")
         backend=("${prefix}renderer.cpp" "$d"/arm64-v8a/libwebgpu_dawn.a -lEGL -lGLESv3 -lz)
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
