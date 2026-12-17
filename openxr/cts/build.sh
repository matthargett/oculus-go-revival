#!/bin/bash
# Private ARM64 Android OpenXR CTS harness for Pacific XR on API 25.
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$JAVA_HOME/bin:$PATH"
variant=${1:-stock}
case $variant in
    stock|pixel) ;;
    *) echo "usage: $0 stock|pixel" >&2; exit 2 ;;
esac
bt=$BUILD_TOOLS
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
loader=${LOADER_BUILD:-../loader/build}
abi=lib/arm64-v8a
apk=build/OpenXR-CTS-1.1.65.0.apk
mkdir -p build
if [[ ! -f $apk ]]; then
    curl -fsSL --retry 2 https://github.com/KhronosGroup/OpenXR-CTS/releases/download/openxr-cts-1.1.65.0/OpenXR-CTS-1.1.65.0.apk -o "$apk"
fi
printf '%s  %s\n' 0f2f10c2d92114f6fb82eebd1a9e1e9eab6f94ab77d6bcff550a40767e5aa8f6 "$apk" | shasum -a 256 -c -
"$bt/apksigner" verify "$apk"
dir=$(mktemp -d build/work.XXXXXXXX)
trap 'rm -rf "$dir"' EXIT
mkdir -p "$dir/$abi"
cp "$apk" "$dir/work.apk"
cp "$loader/$abi/libopenxr_loader.so" "$dir/$abi/"
unzip -p "$apk" "$abi/libconformance_test.so" > "$dir/client.so"
printf '%s  %s\n' d341476a68edf9fb8014b52897f1463c65749ef4b315c27f8ff458fef433e63a "$dir/client.so" | shasum -a 256 -c -
zip -qd "$dir/work.apk" 'lib/armeabi-v7a/*' 'lib/x86*/*' 'META-INF/*.SF' 'META-INF/*.RSA' \
    'META-INF/MANIFEST.MF' "$abi/libopenxr_loader.so"
if [[ $variant == pixel ]]; then
    : "${MARLIN_LIBS:?build the private arm64-v8a libraries from vulkan/marlin/app}"
    for name in adreno_utils c++ cutils go_vk gsl llvm-glnext marlin marlinhw nativewindow sync; do
        cp "$MARLIN_LIBS/lib$name.so" "$dir/$abi/"
    done
    # Every direct import must resolve to the selected driver. Otherwise
    # a stray system symbol could receive a private Vulkan handle.
    "$llvm/llvm-nm" -D --undefined-only "$dir/client.so" > "$dir/imports"
    "$llvm/llvm-nm" -D --defined-only "$dir/$abi/libgo_vk.so" > "$dir/exports"
    python3 - "$dir" <<'PY'
from pathlib import Path
import sys
root = Path(sys.argv[1])
def symbols(file):
    return {line.split()[-1].split('@')[0] for line in (root/file).read_text().splitlines() if line.strip()}
required = {item for item in symbols("imports") if item.startswith("vk")}
if len(required) != 74:
    raise SystemExit(f"Unexpected OpenXR CTS Vulkan import count {len(required)}")
required.update(("go_marlin_image", "go_marlin_mutable_image", "go_marlin_destroy", "go_marlin_get"))
missing = required - symbols("exports")
if missing:
    raise SystemExit("Missing Marlin exports " + ", ".join(sorted(missing)))
print("Verified all 74 OpenXR CTS Vulkan imports and the private image ABI")
client = (root/"client.so").read_bytes()
old, new = b'libvulkan.so\0', b'libgo_vk.so\0\0'
if len(old) != len(new) or client.count(old) != 1:
    raise SystemExit("Unexpected CTS Vulkan library reference")
(root/"client.so").write_bytes(client.replace(old, new))
PY
    cp "$dir/client.so" "$dir/$abi/libconformance_test.so"
fi
(cd "$dir"; zip -0q work.apk "$abi"/*.so)
"$bt/zipalign" -f -p 4 "$dir/work.apk" "$dir/aligned.apk"
out="build/cts-$variant.apk"
"$bt/apksigner" sign --ks "$loader/debug.keystore" --ks-pass pass:android \
    --out "$out" "$dir/aligned.apk"
"$bt/apksigner" verify "$out"
unzip -p "$out" "$abi/libconformance_test.so" | cmp - "$dir/client.so"
for file in "$dir/$abi/"*.so; do
    unzip -p "$out" "$abi/${file##*/}" | cmp - "$file"
done
echo "$out"
