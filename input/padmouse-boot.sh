#!/system/bin/sh
# Optional Magisk service.d installation. No edits to system or boot images.
set -eu
umask 077
base=/data/adb/go-padmouse
hook=/data/adb/service.d/91-go-padmouse.sh
marker=go-revival-padmouse-v1
bin=$base/padmouse

owned() {
    [ -f "$base/owner" ] && [ "$(cat "$base/owner")" = "$marker" ]
}
running() {
    [ -f "$base/pid" ] || return 1
    pid=$(cat "$base/pid")
    case "$pid" in ''|*[!0-9]*|0|1) return 1;; esac
    [ "$(readlink "/proc/$pid/exe" 2>/dev/null || :)" = "$bin" ]
}
stop_pad() {
    if running; then
        kill -TERM "$pid"
        i=0
        while running; do
            i=$((i+1))
            if [ "$i" -gt 8 ]; then echo "Timed out stopping padmouse" >&2; return 1; fi
            sleep 1
        done
    fi
}
start_pad() {
    owned && [ -x "$bin" ] || return 1
    if running; then echo "padmouse already running, pid $pid"; return 0; fi
    set -- --service
    [ "$(cat "$base/init")" = yes ] || set -- "$@" --no-init
    [ "$(cat "$base/grab")" = yes ] || set -- "$@" --no-grab
    package=$(cat "$base/mouse")
    [ -z "$package" ] || set -- "$@" --mouse "$package"
    "$bin" "$@" </dev/null >"$base/log" 2>&1 &
    echo "$!" >"$base/pid"
}
[ "$(id -u)" = 0 ] || { echo "Requires Magisk root" >&2; exit 1; }
case "${1:-boot}" in
    boot)
        [ "${0##*/}" = "${hook##*/}" ] || { echo "Specify install, status, start, stop or uninstall" >&2; exit 1; }
        # service.d already runs asynchronously. Avoid holding up other scripts.
        (
            i=0
            while [ "$i" -lt 90 ]; do
                i=$((i+1))
                if [ "$(getprop sys.boot_completed)" = 1 ]; then
                    [ -x "$hook" ] && start_pad
                    exit
                fi
                sleep 2
            done
        ) </dev/null >/dev/null 2>&1 &
        ;;
    install)
        shift
        init=yes
        grab=yes
        package=
        while [ "$#" -gt 0 ]; do
            case "$1" in
                --no-init) init=no ;;
                --no-grab) grab=no ;;
                --mouse)
                    shift
                    package=${1:-}
                    case "$package" in ''|*[!A-Za-z0-9_.,]*|com.oculus.*) exit 2;; esac ;;
                *) echo "Unknown option $1" >&2; exit 2 ;;
            esac
            shift
        done
        src=$(dirname "$0")/padmouse
        [ -f "$src" ] && [ ! -L "$src" ] || { echo "Place padmouse next to this script" >&2; exit 1; }
        if [ -e "$base" ] || [ -e "$hook" ]; then
            owned || { echo "Refusing to replace an unrelated installation" >&2; exit 1; }
            stop_pad
        fi
        mkdir -p "$base" /data/adb/service.d
        chmod 700 "$base"
        echo "$marker" >"$base/owner"
        echo "$init" >"$base/init"
        echo "$grab" >"$base/grab"
        echo "$package" >"$base/mouse"
        cp "$src" "$bin.new"
        chmod 700 "$bin.new"
        mv "$bin.new" "$bin"
        cp "$0" "$base/boot.new"
        chmod 700 "$base/boot.new"
        mv "$base/boot.new" "$hook"
        start_pad
        ;;
    start|stop|status|uninstall)
        owned || { echo "No managed installation"; exit 1; }
        case "$1" in
            start) start_pad ;;
            stop) stop_pad ;;
            status) if running; then echo "running pid $pid"; else echo "stopped"; exit 1; fi ;;
            uninstall)
                stop_pad
                [ ! -e "$hook" ] || rm "$hook"
                for name in pid init grab mouse log padmouse owner; do
                    [ ! -f "$base/$name" ] || rm "$base/$name"
                done
                rmdir "$base"
                ;;
        esac
        ;;
    *) echo "Expected install, start, stop, status or uninstall" >&2; exit 2 ;;
esac
