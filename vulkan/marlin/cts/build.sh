#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$JAVA_HOME/bin:$PATH"
: "${MARLIN_LIBS:?set to the private app arm64-v8a directory}"
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
cc=$llvm/aarch64-linux-android25-clang
lib=build/lib/arm64-v8a
bt=$BUILD_TOOLS
mkdir -p "$lib"
apk=build/deqp-10_r16.apk
if [[ ! -f "$apk" ]]; then (cd build; python3 ../get-apk.py); fi
printf '%s  %s\n' f69b1c526ae0fb341d836f556fcd5fef3c4751388d2c393f800eaff4a852a2c4 "$apk" | shasum -a 256 -c -
"$bt/apksigner" verify "$apk"
unzip -p "$apk" lib/arm64-v8a/libdeqp.so > "$lib/libdeqp.so"
python3 - "$lib/libdeqp.so" <<'PY'
from pathlib import Path
import sys
p=Path(sys.argv[1])
data=p.read_bytes()
old, new=b'libvulkan.so\0',b'libgohalx.so\0'
assert len(old)==len(new) and data.count(old)==1
p.write_bytes(data.replace(old,new))
PY
for name in adreno_utils c++ cutils gsl llvm-glnext marlin marlinhw nativewindow sync;do
    cp "$MARLIN_LIBS/lib$name.so" "$lib/"
done
flags=(-std=c11 -Wall -Wextra -Werror -O2 -mcpu=kryo -shared -fPIC -Wl,--no-undefined)
"$cc" "${flags[@]}" -I"${HAL_DIR:-../..}" loader.c -Wl,-soname,libgohalx.so -llog -ldl -o "$lib/libgohalx.so"
"$cc" "${flags[@]}" activity.c -Wl,-soname,libgocts.so -llog -L"$lib" -Wl,--no-as-needed \
    -ldeqp -lnativewindow -Wl,--allow-shlib-undefined -o "$lib/libgocts.so"
# Preserve shader, mesh and reference assets used by each Vulkan case.
unzip -oq "$apk" 'assets/vulkan/*' -d build
"$bt/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -A build/assets -o build/base.apk
(cd build; zip -q base.apk lib/arm64-v8a/*.so)
"$bt/zipalign" -f -p 4 build/base.apk build/aligned.apk
ks=build/debug.keystore
if [[ ! -f "$ks" ]];then
    keytool -genkeypair -keystore "$ks" -alias gocts -storepass android -keypass android \
        -keyalg RSA -keysize 2048 -validity 3650 -dname "CN=Local dEQP debug"
fi
"$bt/apksigner" sign --ks "$ks" --ks-pass pass:android --out build/gocts.apk build/aligned.apk
"$bt/apksigner" verify build/gocts.apk
