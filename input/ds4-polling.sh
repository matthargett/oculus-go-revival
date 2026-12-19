#!/system/bin/sh
# Opt-in Magisk overlay for the Go's existing Bluetooth interop table.
# Does not restart Bluetooth, release bonds or write a system partition.
set -eu
umask 022
root=/data/adb/modules
module=$root/go-ds4-poll
file=system/etc/bluetooth/interop_database.conf
ident=go-ds4-poll
[ "$(id -u)" = 0 ] && [ "$(getprop ro.product.device)" = pacific ] || {
    echo "Run as root on Pacific." >&2; exit 1;
}
if [ -e "$module" ]; then
    [ -f "$module/module.prop" ] && grep -qx "id=$ident" "$module/module.prop" ||
        { echo "Unrecognized module directory." >&2; exit 1; }
fi
case "${1:-status}" in
    status)
        if [ -f "$module/remove" ]; then echo "Removal pending"
        elif [ -e "$module/disable" ]; then echo "Disabled"
        elif [ -f "$module/$file" ]; then echo "Installed"
        else echo "Absent"; fi
        grep '^00:1F:E2-' "/$file" || true
        ;;
    install)
        [ -d "$root" ] && [ ! -e "$module" ] || { echo "Need Magisk and an unused module path." >&2; exit 1; }
        tmp=$(mktemp -d /data/adb/go-ds4-poll.XXXXXX)
        trap 'rm -rf "$tmp"' EXIT
        line='00:1F:E2-0x0001 = SSR_Max_Lat_Based'
        [ "$(grep -c '^\[INTEROP_UPDATE_HID_SSR_MAX_LAT\]$' "/$file")" = 1 ] || exit 1
        if grep -q '^00:1F:E2-' "/$file" && ! grep -qx "$line" "/$file"; then
            echo "Conflicting controller entry." >&2; exit 1
        fi
        mkdir -p "$tmp/system/etc/bluetooth"
        while IFS= read -r row || [ -n "$row" ]; do
            [ "$row" != "$line" ] || continue
            printf '%s\n' "$row"
            if [ "$row" = '[INTEROP_UPDATE_HID_SSR_MAX_LAT]' ]; then
                printf '%s\n' "$line"
            fi
        done <"/$file" >"$tmp/$file"
        [ "$(grep -xc "$line" "$tmp/$file")" = 1 ]
        cat >"$tmp/module.prop" <<'PROP'
id=go-ds4-poll
name=Go DS4 polling
version=1.0
versionCode=1
author=Go Revival
description=Reduce Bluetooth sniff subrating delay for 00:1F:E2 HID devices on Pacific
PROP
        chmod 755 "$tmp"
        mv "$tmp" "$module"
        trap - EXIT
        echo "Overlay prepared for the next boot."
        ;;
    uninstall)
        if [ -d "$module" ]; then touch "$module/remove"; fi
        echo "Reboot to restore the original Bluetooth table."
        ;;
    *) echo "Use install, status or uninstall." >&2; exit 2 ;;
esac
