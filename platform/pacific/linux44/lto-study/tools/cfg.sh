#!/bin/bash
# usage: cfg.sh OUTNAME target
K=${K:?set K to the study work directory}
export PATH=$K/llvm/bin:$PATH
export SRC=${KSRC:-$K/kernel} OUT=$K/$1 JOBS=4
mkdir -p $OUT
shift
sh ${REPO:?set REPO to the repository root}/platform/pacific/linux44/make.sh "$@"
