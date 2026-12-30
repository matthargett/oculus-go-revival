#!/bin/bash
# SPDX-License-Identifier: MIT
# Rebuild both halves of the Monado service in a disposable checkout.
set -euo pipefail
umask 077
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../../.." && pwd)
: "${MONADO:?Pinned upstream checkout}" "${ANDROID_NDK_HOME:?}" "${EIGEN3_DIR:?Eigen3Config.cmake directory}"
: "${JAVA_HOME:?}" "${BUILD_TOOLS:?}" "${ANDROID_JAR:?API 34 platform}" "${PACIFIC_MESH:?Local Go v6 calibration}"
out=${1:?Private build output directory}
revision=1f117617d2589fe9d6e163f94cca8df5a3df3edd
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
mkdir -p "$out"
out=$(cd "$out" && pwd)
d=$(mktemp -d "$out/.monado.XXXXXX")
trap 'rm -rf "$d"' EXIT
src="$d/src"
mkdir -p "$src" "$d/lib/arm64-v8a" "$d/classes" "$d/gen"
git -C "$MONADO" archive "$revision" | tar -xf - -C "$src"
(cd "$src" && git apply --unidiff-zero "$here/combined-samplers.patch" "$here/guest.patch")
if [[ ${PACIFIC_SUBIMAGE:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/subimage.patch")
fi
if [[ ${PACIFIC_ATLAS_SEAM:-0} == 1 ]]; then
    [[ ${PACIFIC_SUBIMAGE:-0} == 1 ]] || { echo 'Atlas requires PACIFIC_SUBIMAGE=1' >&2; exit 1; }
    (cd "$src" && git apply --unidiff-zero "$here/atlas.patch")
fi
cube=OFF
if [[ ${PACIFIC_CUBE:-0} == 1 || ${PACIFIC_VK_CUBE:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/cube.patch")
    if [[ ${PACIFIC_VK_CUBE:-0} == 1 ]]; then
        # Restore upstream Vulkan release only. Adreno GLES cannot
        # import a cube with glEGLImageTargetTexStorageEXT.
        (cd "$src" && git apply --unidiff-zero -R \
            --include=src/xrt/auxiliary/android/android_ahardwarebuffer_allocator.c \
            --include=src/xrt/auxiliary/vk/vk_image_allocator.c \
            '--include=src/xrt/compositor/client/comp_vk_client.*' "$here/cube.patch" &&
            git apply --unidiff-zero "$here/vulkan-cube.patch")
    fi
    cube=ON
fi
if [[ ${PACIFIC_PREBEGIN:-0} == 1 ]]; then PACIFIC_STAGES=1; fi
if [[ ${PACIFIC_STAGES:-0} == 1 ]]; then PACIFIC_DEADLINE=1; fi
if [[ ${PACIFIC_DEADLINE:-0} == 1 ]]; then PACIFIC_PHASE=1; fi
if [[ ${PACIFIC_RECOVERY:-0} == 1 ]]; then PACIFIC_HANDOFF=1; fi
if [[ ${PACIFIC_HANDOFF:-0} == 1 ]]; then PACIFIC_BOUNDED=1; fi
if [[ ${PACIFIC_BOUNDED:-0} == 1 ]]; then PACIFIC_PHASE=1; fi
pacing=${PACIFIC_PACING:-0}
if [[ ${PACIFIC_PHASE:-0} == 1 ]]; then pacing=1; fi
if [[ ${PACIFIC_TIMING:-0} == 1 || $pacing == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/timing.patch")
fi
if [[ $pacing == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/pace.patch")
fi
if [[ ${PACIFIC_PHASE:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/phase.patch")
    cp "$here/pacific_phase.h" "$src/src/xrt/compositor/main/"
fi
if [[ ${PACIFIC_BOUNDED:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/budget.patch")
    cp "$here/pacific_budget.h" "$src/src/xrt/auxiliary/util/"
fi
if [[ ${PACIFIC_HANDOFF:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/handoff.patch")
    cp "$here/pacific_handoff.h" "$src/src/xrt/compositor/multi/"
fi
if [[ ${PACIFIC_CLIENT_TIMING:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/client.patch")
    cp "$here/pacific_client.h" "$src/src/xrt/state_trackers/oxr/"
fi
if [[ ${PACIFIC_EVENT_BATCH:-0} == 1 ]]; then PACIFIC_IPC=1; fi
if [[ ${PACIFIC_IPC:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/ipc.patch")
    cp "$here/pacific_ipc.h" "$src/src/xrt/ipc/shared/"
fi
if [[ ${PACIFIC_PROJECTION:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/projection.patch")
fi
if [[ ${PACIFIC_EVENT_BATCH:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/events.patch")
fi
if [[ ${PACIFIC_RECOVERY:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/recovery.patch")
fi
if [[ ${PACIFIC_DIRECT_AHB:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/direct-ahb.patch")
fi
if [[ ${PACIFIC_DEADLINE:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/deadline.patch")
    cp "$here/pacific_deadline.h" "$src/src/xrt/compositor/main/"
fi
if [[ ${PACIFIC_STAGES:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/stages.patch")
    cp "$here/pacific_stages.h" "$src/src/xrt/compositor/main/"
fi
if [[ ${PACIFIC_WARP_CPUS:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/warp-cpus.patch")
    cp "$here/pacific_warp_cpus.h" "$src/src/xrt/compositor/multi/"
fi
if [[ ${PACIFIC_PREBEGIN:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/prebegin.patch")
    cp "$here/pacific_prebegin.h" "$src/src/xrt/compositor/main/"
fi
driver="$src/src/xrt/drivers/android"
cp "$here/pacific.cpp" "$here/../profile/pacific.hpp" "$repo/openxr/prism14/pose.h" "$driver/"
python3 -B "$repo/openxr/prism14/lens.py" "$PACIFIC_MESH" "$driver/lens.h"
cp "$here/prediction.hpp" "$driver/"
# Scripted head position, controllers and hands for profile training (SIM.md).
# Whoever can write /data/local/tmp/apptest/sim-mode or set a debug. property
# drives sessions on this build: the adb shell, and for the property also
# system apps and any process on an image with permissive SELinux.
# It gets its own output names and version name, so the staging tool cannot
# take it for a normal build.
sim=
if [[ ${PACIFIC_SIM:-0} == 1 ]]; then
    (cd "$src" && git apply --unidiff-zero "$here/sim.patch")
    cp "$here/pacific_sim.cpp" "$here/pacific_sim_mode.h" "$driver/"
    sim=-sim
fi

cmake -S "$src" -B "$d/out" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-31 -DANDROID_STL=c++_static \
  -DCMAKE_BUILD_TYPE=Release -DEigen3_DIR="$EIGEN3_DIR" \
  -DXRT_FEATURE_SERVICE=ON -DXRT_FEATURE_OPENXR_LAYER_CUBE="$cube" -DXRT_ANDROID_PACKAGE=org.freedesktop.monado.openxr_runtime \
  -DXRT_BUILD_DRIVER_ANDROID=ON -DXRT_BUILD_DRIVER_REMOTE=OFF -DXRT_BUILD_DRIVER_SIMULATED=OFF
cmake --build "$d/out" --target openxr_monado monado-service -j "${JOBS:-4}"
targets="$d/out/src/xrt/targets"
"${tools[0]}/llvm-strip" --strip-unneeded "$targets/openxr/libopenxr_monado.so" -o "$d/libpacificxr.so"
"${tools[0]}/llvm-strip" --strip-unneeded "$targets/service-lib/libmonado-service.so" -o "$d/lib/arm64-v8a/libmonado-service.so"

ipc="$src/src/xrt/ipc/android/src/main"
aidl -p"$(dirname "$ANDROID_JAR")/framework.aidl" -I"$ipc/aidl" -o"$d/gen" \
    "$ipc/aidl/org/freedesktop/monado/ipc/IMonado.aidl"
# Retain upstream Client, MonadoImpl, MonadoView and NativeCounterpart.
# Remove build-only AndroidX annotations as no shrinker runs in this lab.
for j in "$ipc"/java/org/freedesktop/monado/ipc/*.java "$src"/src/xrt/auxiliary/android/src/main/java/org/freedesktop/monado/auxiliary/*.java; do
  sed -E '/^import androidx.annotation/d; s/@(CheckResult|Keep|NonNull|Nullable|GuardedBy\("[^"]+"\))//g' "$j" > "$d/$(basename "$j")"
done
javac --release 11 -cp "$ANDROID_JAR" -d "$d/classes" "$here"/*.java "$d"/*.java "$d/gen/org/freedesktop/monado/ipc/IMonado.java"
java -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 31 --lib "$ANDROID_JAR" \
    --output "$d" "$d"/classes/org/freedesktop/monado/*/*.class
# shellcheck disable=SC2086
aapt2 link -I "$ANDROID_JAR" --manifest "$here/AndroidManifest.xml" ${sim:+--version-name pacific-sim} -o "$d/base.apk"
(cd "$d" && zip -q base.apk classes.dex lib/arm64-v8a/libmonado-service.so)
zipalign -p 4 "$d/base.apk" "$d/aligned.apk"
if [[ ! -f "$out/guest.keystore" ]]; then
    keytool -genkeypair -keystore "$out/guest.keystore" -alias service -storepass android \
        -keypass android -keyalg RSA -keysize 2048 -validity 3650 -dname "CN=RAM guest only"
fi
apksigner sign --ks "$out/guest.keystore" --ks-pass pass:android --out "$d/monado-service.apk" "$d/aligned.apk"
apksigner verify "$d/monado-service.apk"
mv "$d/libpacificxr.so" "$out/libpacificxr$sim.so"
mv "$d/monado-service.apk" "$out/monado-service$sim.apk"
shasum -a 256 "$out/libpacificxr$sim.so" "$out/monado-service$sim.apk"
if [[ -n $sim ]]; then
    echo 'PACIFIC_SIM build: scripted input, driven by whoever can write /data/local/tmp/apptest/sim-mode (adb shell) or set debug.pacific.sim (adb shell, system apps; any process when SELinux is permissive). For profile training only. Never ship it.' >&2
fi
