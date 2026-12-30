#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Everything ../build.sh needs, on a bare Linux x86-64 machine, in one directory.
#
#   bash host-setup.sh WORK        then        . WORK/env.sh
#
# WORK is an absolute path with 25 GB free: the checkout is 11 GB and each build phase adds
# about 5 GB. Needs git, curl, python3, unzip, zip, openssl and base64. Steps already done are skipped.
# Apps are signed with Android's public test key. One signed with another key does not
# install over them, so uninstall that one first.
set -euo pipefail
umask 077
[[ $# -eq 1 && $1 == /* ]] || { sed -n 3,11p "$0" >&2; exit 2; }
work=$1
pin=08ce7086e35ffafb3058289d36752e6a2882fb54
mkdir -p "$work"; cd "$work"

[[ -d depot_tools ]] || git clone -q --depth 1 https://chromium.googlesource.com/chromium/tools/depot_tools.git
export PATH="$work/depot_tools:$PATH" DEPOT_TOOLS_UPDATE=0 DEPOT_TOOLS_METRICS=0
[[ -f depot_tools/python3_bin_reldir.txt ]] || (cd depot_tools && ./ensure_bootstrap)

# Dawn at the browser's pin with V8 and the Android toolchain. No history: it is not needed.
if [[ ! -f synced-$pin ]]; then
  [[ -d dawn/.git ]] || git clone -q https://dawn.googlesource.com/dawn dawn
  git -C dawn checkout -q "$pin"
  cp dawn/scripts/standalone-with-v8.gclient dawn/.gclient
  printf '\ntarget_os = ["android"]\n' >>dawn/.gclient
  (cd dawn && gclient sync --no-history --shallow)
  # llvm-profdata, to merge the recorded profiles.
  (cd dawn && python3 tools/clang/scripts/update.py --package=coverage_tools)
  touch "synced-$pin"
fi

# The NDK's native_app_glue, two files. The checkout's NDK copy leaves them out.
glue=$work/ndkglue/sources/android/native_app_glue
if [[ ! -s $glue/android_native_app_glue.c ]]; then
  mkdir -p "$glue"
  for f in android_native_app_glue.c android_native_app_glue.h; do
    curl -sS -f -A curl "https://android.googlesource.com/platform/ndk/+/refs/heads/ndk-r28-release/sources/android/native_app_glue/$f?format=TEXT" |
      base64 -d >"$glue/$f"
  done
fi

# Khronos OpenXR loader for Android, 1.1.65, with its headers.
if [[ ! -s oxr/x/jni/arm64-v8a/libopenxr_loader.so ]]; then
  mkdir -p oxr/dl oxr/x
  curl -sS -f -L -A curl -o oxr/dl/loader.aar \
    https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/download/release-1.1.65/openxr_loader_for_android-1.1.65.aar
  unzip -q -o oxr/dl/loader.aar 'jni/arm64-v8a/libopenxr_loader.so' 'prefab/modules/headers/include/openxr/*.h' -d oxr/x
  echo '49a3cb45735a23e596711ba3127e407cd34a0ce2ed09dbd4f1d1839006b96d0f  oxr/x/jni/arm64-v8a/libopenxr_loader.so' >oxr/sum
  sha256sum -c oxr/sum
fi

jdk=$work/dawn/third_party/jdk/current
# Signing key: Android's public test key, the same on every machine, so that a build from
# one machine installs over a build from another. It protects nothing.
if [[ ! -s test.keystore ]]; then
  mkdir -p key
  aosp=https://android.googlesource.com/platform/build/+/refs/heads/main/target/product/security
  curl -sS -f -A curl "$aosp/testkey.pk8?format=TEXT" | base64 -d >key/testkey.pk8
  curl -sS -f -A curl "$aosp/testkey.x509.pem?format=TEXT" | base64 -d >key/testkey.x509.pem
  openssl pkcs8 -inform DER -nocrypt -in key/testkey.pk8 -out key/testkey.pem
  openssl pkcs12 -export -in key/testkey.x509.pem -inkey key/testkey.pem -name prism \
    -passout pass:android -out test.keystore
  rm -f key/testkey.pem
fi

sdk=$work/dawn/third_party/android_sdk/public
jar=$(ls -d "$sdk"/platforms/android-*/android.jar | sort -V | tail -1)
tools=$(ls -d "$sdk"/build-tools/* | sort -V | tail -1)
cat >env.sh <<ENV
export PATH=$work/depot_tools:$work/dawn/third_party/node/linux-amd64/bin:\$PATH DEPOT_TOOLS_UPDATE=0 DEPOT_TOOLS_METRICS=0
export ANDROID_NDK_HOME=$work/ndkglue
export ANDROID_JAR=$jar
export BUILD_TOOLS=$tools
export JAVA_HOME=$jdk
export OPENXR_INCLUDE=$work/oxr/x/prefab/modules/headers/include
export KHR_LOADER=$work/oxr/x/jni/arm64-v8a/libopenxr_loader.so
export P3_KEYSTORE=$work/test.keystore P3_KEYSTORE_PASS=android
ENV
echo "wrote $work/env.sh"
