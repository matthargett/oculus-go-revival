#!/bin/bash
# usage: build.sh OUTNAME [make args...]   (expects $K/OUTNAME/.config to exist)
K=${K:?set K to the study work directory}
export PATH=$K/llvm/bin:$PATH
export SRC=${KSRC:-$K/kernel} OUT=$K/$1 JOBS=4
name=$1; shift
cd $K
/usr/bin/time -v -o $K/$name.time sh ${REPO:?set REPO to the repository root}/platform/pacific/linux44/make.sh "$@"
echo "build exit $?"
