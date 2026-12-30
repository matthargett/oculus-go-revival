#!/bin/bash
# usage: mkroot.sh
# Builds the facsimile root filesystem image ${FAXIMG:-$K/fax/root.img}:
# Debian trixie arm64 packages extracted without running maintainer scripts
# (mmdebstrap --variant=extract, so no foreign-architecture emulation is
# needed on the host), plus the three programs in this directory under /fax.
# Needs on the host: mmdebstrap, the Debian archive keyring, an aarch64 cross
# gcc with its libc, e2fsprogs. Nothing is mounted and nothing runs as the
# target architecture.
set -eu
: "${K:?set K to the work directory}"
: "${REPO:?set REPO to the repository}"
F=$REPO/platform/pacific/linux44/lto-study/facsimile
W=$K/fax
R=$W/dl-rootfs/root
IMG=${FAXIMG:-$W/root.img}
CC=${CROSS_COMPILE:-aarch64-linux-gnu-}gcc
mkdir -p "$W/build"

if [ ! -d "$R" ]; then
  mkdir -p "$W/dl-rootfs"
  mmdebstrap --variant=extract --architectures=arm64 \
    --keyring=/usr/share/keyrings/debian-archive-keyring.gpg \
    --include=libc6,libc-bin,busybox-static,coreutils,dash,bash,strace,monado-service,libopenxr1-monado,libopenxr-loader1,libopenxr-utils,mesa-vulkan-drivers,libvulkan1,vulkan-tools,libopenxr-dev,libvulkan-dev \
    trixie "$R" "deb https://deb.debian.org/debian trixie main"
fi

# Only the OpenXR and Vulkan headers are staged: the client is linked against
# the cross compiler's own (older) glibc, not against the Debian one.
rm -rf "$W/build/inc"; mkdir -p "$W/build/inc"
cp -r "$R/usr/include/openxr" "$R/usr/include/vulkan" "$R/usr/include/vk_video" "$W/build/inc/"
$CC -O2 -Wall -static "$F/faxinit.c" -o "$W/build/faxinit"
$CC -O2 -Wall -static -pthread "$F/andtests.c" -o "$W/build/andtests"
$CC -O2 -Wall -std=gnu99 -I"$W/build/inc" "$F/xrloop.c" -o "$W/build/xrloop" \
  -L"$R/usr/lib/aarch64-linux-gnu" -l:libopenxr_loader.so.1 -l:libvulkan.so.1 -Wl,--allow-shlib-undefined

# ext4 without the features a 4.4 kernel does not know. The programs are
# written into the image with debugfs so the package tree stays untouched.
rm -f "$IMG"
mke2fs -q -t ext4 -O ^orphan_file,^metadata_csum_seed -L faxroot -d "$R" "$IMG" 1200M
{
  echo "mkdir /fax"
  for b in faxinit xrloop andtests; do
    echo "write $W/build/$b /fax/$b"
    echo "sif /fax/$b mode 0100755"
  done
} | debugfs -w "$IMG" > /dev/null
echo "built $IMG"
