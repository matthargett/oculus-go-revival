#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
mkdir -p build/activity
javac --release 8 -cp "$ANDROID_JAR" -d build/activity RuntimeSurface.java
"$JAVA_HOME/bin/java" -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 \
    --min-api 34 --lib "$ANDROID_JAR" --output build/activity \
    build/activity/org/gorevival/openxr/RuntimeSurface.class
python3 -B - <<'PY'
from pathlib import Path
data=Path('build/activity/classes.dex').read_bytes()
assert data.startswith(b'dex\n')
with Path('build/activity-dex.h').open('w') as f:
    print('alignas(8) static constexpr unsigned char activityDex[]={',file=f)
    for offset in range(0,len(data),24):
        print(','.join(map(str,data[offset:offset+24]))+',',file=f)
    print('};',file=f)
PY
