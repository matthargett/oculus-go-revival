#!/bin/bash
# Build just M119's OpenXR loader. Do not touch the default hello_xr loader.
set -euo pipefail
cd "$(dirname "$0")"
: "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME for API 25}"
port=${PORT:-../../browser/m119}
sdk=58a00cf85c39ad5ec4dc43a769624e420c06179a
sha=7e569650555575896b98c917c2bfb1df69e54e6ca80e6b84d1e740402692d8b1
archive=build/openxr-$sdk.tar.gz
out=build/m119
mkdir -p build
if [[ ! -e "$archive" ]]; then
    curl --retry 3 -fsSL "https://codeload.github.com/KhronosGroup/OpenXR-SDK/tar.gz/$sdk" -o "$archive.part"
    mv "$archive.part" "$archive"
fi
printf '%s  %s\n' "$sha" "$archive" | shasum -a 256 -c -
tree=$(mktemp -d "$PWD/build/sdk.XXXXXXXX")
trap 'rm -r "$tree"' EXIT
source_root=$tree/third_party/openxr/src
mkdir -p "$source_root"
tar -xzf "$archive" --strip-components=1 -C "$source_root"
# Use the identical API 25 JNI lookup changes as the browser port.
awk '/^--- / { active = ($2 ~ /^a\/third_party\/openxr\//) } active' "$port/startup.patch" |
    patch -d "$tree" -f -F0 -p1
# NDK r30 removed std::char_traits<unsigned short>. The helper only
# builds a contiguous buffer of jchar units for NewString with a size.
python3 - "$source_root/src/external/jnipp/jnipp.cpp" <<'PY'
from pathlib import Path
import sys
p = Path(sys.argv[1])
s = p.read_text()
for count, before, after in [
    (3, "std::basic_string<jchar>", "std::vector<jchar>"),
    (1, "result += jchar(0xD800 + (ch >> 10));", "result.push_back(jchar(0xD800 + (ch >> 10)));"),
    (1, "result += jchar(ch);", "result.push_back(jchar(ch));"),
    (6, "jstr.c_str(), jsize(jstr.length())", "jstr.data(), jsize(jstr.size())"),
]:
    if s.count(before) != count:
        sys.exit("Unexpected jnipp source near " + before)
    s = s.replace(before, after)
p.write_text("#include <vector>\n" + s)
PY
cmake -G Ninja -S "$source_root" -B "$tree/out" \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-25 -DANDROID_STL=c++_static \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DBUILD_LOADER=ON -DDYNAMIC_LOADER=ON
cmake --build "$tree/out" --target openxr_loader --parallel 4
mkdir -p "$out"
cp "$tree/out/src/loader/libopenxr_loader.so" "$out/"
cp "$source_root/src/external/jnipp/LICENSE"* "$out/"
echo "Built $out/libopenxr_loader.so for arm64-v8a"
