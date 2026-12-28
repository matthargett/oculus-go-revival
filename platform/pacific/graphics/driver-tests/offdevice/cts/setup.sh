#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Prepare the WebGPU CTS for the off-device rig: an Android arm64 Node (V8), Dawn's Node
# binding built for Android, the CTS, and Dawn's run-cts tool. Linux x86-64 host.
#   WORK=/abs/dir ANDROID_NDK_HOME=/abs/ndk bash setup.sh
# Needs git, cmake, ninja, go, node, npm, python3, curl, ar and about 4 GB in WORK.
# The Dawn build is about 1,100 compile steps.
#
# These are the commands of the session that produced the results in ../README.md, gathered
# into one script. The script as a whole has not been rerun from an empty directory.
set -euo pipefail
: "${WORK:?absolute work directory}" "${ANDROID_NDK_HOME:?Android NDK}"
here=$(cd "$(dirname "$0")" && pwd)
tc=$(ls -d "$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*)
cc=$tc/bin/aarch64-linux-android28-clang
mkdir -p "$WORK"/{dl,lib,dawn,res}

# 1. Node for Android arm64, from the Termux package repository, unpacked under WORK/root
#    at the absolute path its binaries expect. ROOT is the bionic root of ../scripts/fetch_root.sh.
: "${ROOT:?the Android root made by ../scripts/fetch_root.sh}"
mkdir -p "$WORK/root"
ln -sfn "$ROOT/system" "$WORK/root/system"
repo=https://packages.termux.dev/apt/termux-main
curl -sS -f -o "$WORK/dl/Packages" "$repo/dists/stable/main/binary-aarch64/Packages"
python3 -I "$here/deps.py" "$WORK/dl/Packages" nodejs | while read -r name _ size file; do
  case $name in ca-certificates|resolv-conf|openssl3) continue ;; esac
  curl -sS -f -o "$WORK/dl/$name.deb" "$repo/$file"
  [[ $(stat -c %s "$WORK/dl/$name.deb") == "$size" ]]
  tmp=$(mktemp -d "$WORK/dl/x.XXXXXX")
  (cd "$tmp" && ar x "../$name.deb" && tar -xf data.tar.* -C "$WORK/root")
  rm -rf "$tmp"
done

# 2. Two small preloads: a crash reporter, and a stand-in for libandroid.so.
"$cc" -O1 -g -shared -fPIC -Wall "$here/crashlog.c" -ldl -o "$WORK/lib/libcrashlog.so"
"$cc" -O1 -shared -fPIC -Wl,-soname,libandroid.so "$here/android_stub.c" -o "$WORK/lib/libandroid.so"

# 3. Dawn, latest, with its Node binding, for Android arm64.
[[ -d $WORK/dawn-src ]] || git clone -q --depth 1 https://dawn.googlesource.com/dawn "$WORK/dawn-src"
(
  cd "$WORK/dawn-src"
  python3 -B tools/fetch_dawn_dependencies.py --shallow
  for dep in node-api-headers node-addon-api gpuweb; do
    [[ -e third_party/$dep/.git ]] && continue
    line=$(grep -A1 "'third_party/$dep'" DEPS | grep -o "external/[^']*")
    git init -q "third_party/$dep"
    git -C "third_party/$dep" fetch -q --depth 1 "https://chromium.googlesource.com/${line%@*}" "${line#*@}"
    git -C "third_party/$dep" checkout -q FETCH_HEAD
  done
  # A crash or slow start under emulation must not be taken for a dead server.
  sed -i 's/case <-time.After(time.Second \* 10):/case <-time.After(time.Second * 180):/' \
    tools/src/cmd/run-cts/node/server.go
  go build -o "$WORK/run-cts" ./tools/src/cmd/run-cts
)
cat >"$WORK/android.cmake" <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(ANDROID TRUE)
set(CMAKE_C_COMPILER $tc/bin/aarch64-linux-android28-clang)
set(CMAKE_CXX_COMPILER $tc/bin/aarch64-linux-android28-clang++)
set(CMAKE_AR $tc/bin/llvm-ar)
set(CMAKE_RANLIB $tc/bin/llvm-ranlib)
set(CMAKE_FIND_ROOT_PATH $tc/sysroot)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
EOF
link='-llog -landroid -static-libstdc++'
cmake -S "$WORK/dawn-src" -B "$WORK/dawn-build" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$WORK/android.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-g0 \
  -DCMAKE_SHARED_LINKER_FLAGS="$link" -DCMAKE_MODULE_LINKER_FLAGS="$link" \
  -DDAWN_BUILD_NODE_BINDINGS=ON -DDAWN_BUILD_SAMPLES=OFF -DDAWN_BUILD_TESTS=OFF -DDAWN_BUILD_PROTOBUF=OFF \
  -DDAWN_ENABLE_OPENGLES=OFF -DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_NULL=ON -DDAWN_USE_GLFW=OFF \
  -DTINT_BUILD_TESTS=OFF -DTINT_BUILD_CMD_TOOLS=OFF -DTINT_BUILD_GLSL_WRITER=OFF \
  -DTINT_BUILD_GLSL_VALIDATOR=OFF -DTINT_BUILD_IR_BINARY=OFF -DDAWN_ENABLE_INSTALL=OFF
ninja -C "$WORK/dawn-build" dawn.node
cp "$WORK/dawn-build/dawn.node" "$WORK/dawn-src/src/dawn/node/cts.cjs" "$WORK/dawn/"

# 4. The CTS, latest, built for Node.
[[ -d $WORK/cts ]] || git clone -q --depth 1 https://github.com/gpuweb/cts.git "$WORK/cts"
(cd "$WORK/cts" && npm ci --no-audit --no-fund --ignore-scripts && npx grunt node)

echo "Dawn $(git -C "$WORK/dawn-src" rev-parse HEAD)"
echo "CTS  $(git -C "$WORK/cts" rev-parse HEAD)"
echo "Try: WORK=$WORK OUT=... BLOB=... $here/node.sh $here/probe.cjs $WORK/dawn/cts.cjs"
