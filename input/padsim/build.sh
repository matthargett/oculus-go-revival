#!/usr/bin/env bash
# Builds padsim for the host and as a static arm64 program, and runs the
# tests. `--host` skips the arm64 build, which needs the NDK.
set -euo pipefail
cd "$(dirname "$0")"

mkdir -p build
# The report descriptors come from the CTS, by hash, into the ignored build
# directory. A second run finds them there and needs no network.
python3 -I descriptors/fetch.py descriptors/cts.lock build/cts
python3 -I descriptors/gen.py build/cts build/gen/cts_rdesc.h

flags=(-std=c11 -Wall -Wextra -Werror -O2 -pthread -Ibuild/gen)
library=(mode.c timeline.c pack.c devices.c)
sources=(padsim.c uhid.c uinput.c "${library[@]}")
host_cc=${HOST_CC:-${CC:-cc}}
"$host_cc" "${flags[@]}" "${sources[@]}" -o build/padsim-host
"$host_cc" "${flags[@]}" test/test.c "${library[@]}" -lm -o build/test
build/test

if [[ ${1:-} != --host ]]; then
    case $(uname -s) in
    Darwin) host=darwin-x86_64 ;;
    Linux) host=linux-x86_64 ;;
    *) echo "unsupported build host" >&2; exit 1 ;;
    esac
    ndk=${ANDROID_NDK_HOME:-../../govr/toolchain/android-ndk-r28c}
    cc="$ndk/toolchains/llvm/prebuilt/$host/bin/aarch64-linux-android25-clang"
    # No -mcpu: the same file runs on the headset and in emulated guests.
    "$cc" "${flags[@]}" -static "${sources[@]}" -o build/padsim
fi

python3 -I test/run.py
