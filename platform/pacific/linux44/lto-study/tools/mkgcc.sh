#!/bin/bash
# usage: mkgcc.sh OUTNAME BASECONFIG_OUT TARGETS [scripts/config args...]  -- clean GCC build from another out dir's .config
K=${K:?set K to the study work directory}
cd $K
out=$1; base=$2; targets=$3; shift 3
rm -rf $out; mkdir -p $out
cp $base/.config $out/.config
[ $# -gt 0 ] && kernel-gcc/scripts/config --file $out/.config "$@"
./build-gcc.sh $out olddefconfig > $out.cfglog 2>&1
./build-gcc.sh $out $targets > $out.log 2>&1
cp $out.time $out.buildtime
