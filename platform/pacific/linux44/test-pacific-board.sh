#!/bin/sh
# Compare both 4.4 DTBs to independently compiled stock board descriptions.
set -eu
stock="${1:?expected the extracted Oculus 3.18 source directory}"
out="${2:?expected the 4.4 Kbuild output directory}"
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-board.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
base="$stock/arch/arm/boot/dts/qcom"
for name in oculus-pacific-v1.0 oculus-pacific-v1.1; do
    "${CC:-cc}" -E -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
        -I"$base" -I"$stock/include" -I"$stock/arch/arm64/boot/dts" \
        "$base/$name.dts" -o "$tmp/$name.pre"
    "$out/scripts/dtc/dtc" -Wno-unit_address_vs_reg -I dts -O dtb \
        -o "$tmp/$name.dtb" "$tmp/$name.pre"
    python3 -B "$here/check-board.py" "$tmp/$name.dtb" \
        "$out/arch/arm64/boot/dts/qcom/$name.dtb"
done
