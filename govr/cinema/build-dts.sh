#!/usr/bin/env bash
# Optional FFmpeg executable for Cinema. See README.md for source and licensing.
set -euo pipefail
cd "$(dirname "$0")"
case "$(uname -s)" in
    Linux) host=linux-x86_64 ;;
    Darwin) host=darwin-x86_64 ;;
    *) echo "Use Linux or macOS" >&2; exit 1 ;;
esac
ndk=${ANDROID_NDK_HOME:-../toolchain/android-ndk-r28c}
export PATH="$(cd "$ndk/toolchains/llvm/prebuilt/$host/bin" && pwd):$PATH"
version=7.1.1
sha=733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
out=../build/cinema/dts
mkdir -p "$out"
if [[ -x "$out/libcinemaff.so" && "$out/libcinemaff.so" -nt "$0" &&
      "$out/libcinemaff.so" -nt "$ndk/source.properties" && -s "$out/COPYING.LGPLv2.1" ]]; then
    exit 0
fi
work=$(mktemp -d "$out/work.XXXXXX")
trap 'rm -rf "$work"' EXIT
archive=${FFMPEG_ARCHIVE:-"$work/ffmpeg.tar.xz"}
if [[ -z "${FFMPEG_ARCHIVE:-}" ]]; then
    curl -fsSL --retry 2 "https://ffmpeg.org/releases/ffmpeg-$version.tar.xz" -o "$archive"
fi
if command -v shasum >/dev/null; then
    actual=$(shasum -a 256 < "$archive")
else
    actual=$(sha256sum < "$archive")
fi
[[ "${actual%% *}" == "$sha" ]] || { echo "Incorrect FFmpeg SHA-256" >&2; exit 1; }
tar xf "$archive" -C "$work"
src=$work/ffmpeg-$version
(
    cd "$src"
    # Video is copied. The H.264 and HEVC probes recover reordering information
    # that is needed to remux B frames with correct decode timestamps.
    ./configure --target-os=android --arch=aarch64 --enable-cross-compile \
        --cc=aarch64-linux-android25-clang --cxx=aarch64-linux-android25-clang++ \
        --ar=llvm-ar --nm=llvm-nm --strip=llvm-strip --ranlib=llvm-ranlib \
        --disable-everything --disable-autodetect --disable-doc --disable-ffprobe \
        --disable-ffplay --disable-network --disable-debug --enable-small --enable-ffmpeg \
        --enable-protocol=file --enable-demuxer=matroska --enable-parser=dca,h264,hevc \
        --enable-decoder=dca,h264,hevc --enable-encoder=aac --enable-muxer=mp4 \
        --enable-bsf=aac_adtstoasc --enable-filter=aresample,anull,aformat \
        --extra-cflags='-mcpu=kryo -fPIC' --extra-ldflags='-pie'
    make -j"${JOBS:-4}" ffmpeg
)
cp "$src/COPYING.LGPLv2.1" "$out/"
mv "$src/ffmpeg" "$out/libcinemaff.so"
