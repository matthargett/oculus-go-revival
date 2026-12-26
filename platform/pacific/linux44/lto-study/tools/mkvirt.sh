#!/bin/bash
# usage: [KEXTRA="make args"] mkvirt.sh OUTNAME [scripts/config args...]
# virt config (out-virt-base/.config) plus option changes, then build Image + modules
K=${K:?set K to the study work directory}
cd $K
out=$1; shift
rm -rf $out; mkdir -p $out
cp out-virt-base/.config $out/.config
[ $# -gt 0 ] && ${KSRC:-kernel}/scripts/config --file $out/.config "$@"
./cfg.sh $out olddefconfig > $out.cfglog 2>&1
./build.sh $out Image modules "${KEXTRA[@]}" > $out.log 2>&1
cp $out.time $out.buildtime
