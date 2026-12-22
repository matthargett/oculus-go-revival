#!/bin/bash
# SPDX-License-Identifier: MIT
# Exercise Monado's real relation history and math independently of the guest.
set -euo pipefail
umask 077
cd "$(dirname "$0")"
: "${MONADO:?Pinned Monado checkout}" "${EIGEN:?Eigen 3.4 include directory}"
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
mkdir "$temp/xrt"
# No optional Monado integrations needed for these four math files.
for header in have build; do
    echo '#pragma once' > "$temp/xrt/xrt_config_$header.h"
done
src="$MONADO/src/xrt"
flags=(-DNDEBUG -O1 -ffunction-sections -fdata-sections -I. -I"$temp"
    -I../../../../openxr/prism14 -I"$src/include" -I"$src/auxiliary"
    -I"$EIGEN" -I"$src/../external")
link=-Wl,--gc-sections
if [[ $(uname) == Darwin ]]; then link=-Wl,-dead_strip; fi
"${CC:-cc}" -std=gnu11 "${flags[@]}" -c "$src/auxiliary/math/m_predict.c" -o "$temp/m_predict.o"
"${CXX:-c++}" -std=c++20 "${flags[@]}" "$link" -pthread check_prediction.cpp \
    "$src"/auxiliary/math/m_{relation_history,base,quatexpmap}.cpp "$temp/m_predict.o" -o "$temp/check"
"$temp/check"
