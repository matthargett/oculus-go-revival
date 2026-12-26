#!/bin/bash
# usage: [KEXTRA="make arg"] mkpac.sh OUTNAME [scripts/config args...]
# pacific_defconfig-derived config (out-base/.config) plus option changes, then build Image.gz-dtb + modules
K=${K:?set K to the study work directory}
cd $K
out=$1; shift
rm -rf $out; mkdir -p $out
cp out-base/.config $out/.config
[ $# -gt 0 ] && ${KSRC:-kernel}/scripts/config --file $out/.config "$@"
./cfg.sh $out olddefconfig > $out.cfglog 2>&1
./build.sh $out Image.gz-dtb modules "${KEXTRA[@]}" > $out.log 2>&1
cp $out.time $out.buildtime
