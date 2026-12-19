#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
umask 077
export PATH="${JAVA_HOME:?}/bin:$PATH"
: "${ANDROID_JAR:?}" "${BUILD_TOOLS:?}" "${REPO:?}" "${PACIFIC_MESH:?}"
mkdir -p build/classes build/assets
python3 -B - <<'PY'
from pathlib import Path
import os,struct,sys
sys.path.insert(0, str(Path(os.environ['REPO']) / 'platform/pacific/linux44'))
from optics import vertices
v=list(struct.iter_unpack('<6f',vertices(Path(os.environ['PACIFIC_MESH']).read_bytes())))
with open('build/assets/grid','wb') as f:
    for eye in (0,1):
        for y in range(33):
            for x in range(33):
                f.write(struct.pack('<8f',x/32,y/32,*v[y*66+eye*33+x]))
PY
javac --release 8 -encoding UTF-8 -cp "$ANDROID_JAR" -d build/classes Home.java Menu.java
java -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
     --output build build/classes/org/gorevival/xr14/home/*.class
"$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o build/base.apk
(cd build; zip -q base.apk classes.dex assets/grid)
"$BUILD_TOOLS/zipalign" -f 4 build/base.apk build/aligned.apk
ks=${CLIENT_KEY:-"$REPO/openxr/scene/build/debug.keystore"}
"$BUILD_TOOLS/apksigner" sign --ks "$ks" --ks-pass pass:android --out prism-home.apk build/aligned.apk
"$BUILD_TOOLS/apksigner" verify prism-home.apk
"$BUILD_TOOLS/aapt" dump badging prism-home.apk | grep -E '^package:|^launchable-activity:'
