#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
case "$0" in */*) cd "${0%/*}" ;; esac
R=$PWD
export ANDROID_ROOT="$R" ANDROID_ART_ROOT="$R" ANDROID_RUNTIME_ROOT="$R"
export ANDROID_I18N_ROOT="$R" ANDROID_TZDATA_ROOT="$R" ANDROID_CONSCRYPT_ROOT="$R"
export ANDROID_DATA="$R/data" TMPDIR="$R/tmp" HOME="$R/data" ANDROID_LOG_TAGS='*:i'
/system/bin/toybox chmod 0555 "$R/bin/dalvikvm64"
/system/bin/toybox chmod 0444 "$R/check.dex" "$R/probe.dex" "$R/cinema.dex" "$R"/javalib/*.jar
/system/bin/toybox mkdir -p "$ANDROID_DATA/dalvik-cache/arm64" "$ANDROID_DATA/misc" "$TMPDIR"
BOOTCLASSPATH=
for b in $(/system/bin/toybox cat boot.list); do BOOTCLASSPATH="${BOOTCLASSPATH:+$BOOTCLASSPATH:}$R/javalib/$b.jar"; done
export BOOTCLASSPATH DEX2OATBOOTCLASSPATH="$BOOTCLASSPATH"
case "${1:-}" in
    "") set -- -cp "$R/check.dex" PacificArt "$R/probe.dex" ;;
    --cinema) set -- -cp "$R/cinema.dex" org.gorevival.cinema.StereoLayoutTest ;;
    *) exit 2 ;;
esac
export LD_LIBRARY_PATH="$R/lib64:/system/lib64"
exec "$R/bin/dalvikvm64" -Xint -Xms16m -Xmx128m -Xnoimage-dex2oat \
    -Ximage:"$R/boot.art" -Xbootclasspath:"$BOOTCLASSPATH" \
    -Djava.io.tmpdir="$TMPDIR" -Djava.library.path="$R/lib64:/system/lib64" "$@"
