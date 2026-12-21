#!/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")"
umask 077
: "${MONADO:?}" "${REPO:?}"
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
if [[ -z ${PACIFIC_MESH:-} ]]; then
    PACIFIC_MESH=$d/fixture.bin
    echo "Using the synthetic optics fixture"
    (cd "$REPO/openxr/prism14"
     python3 -B -c 'from test_lens import synthetic; import sys; sys.stdout.buffer.write(synthetic())') >"$PACIFIC_MESH"
fi
python3 -B "$REPO/openxr/prism14/lens.py" "$PACIFIC_MESH" "$d/lens.h"
"${CXX:-c++}" -std=c++17 -O2 -Werror -Wall -I"$d" -I"$MONADO/src/xrt/include" \
    -I"$REPO/openxr/prism14" check.cpp -o "$d/profile"
"$d/profile"
