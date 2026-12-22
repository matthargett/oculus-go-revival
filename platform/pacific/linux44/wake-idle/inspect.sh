# Read-only. Pass the script as one shell argument while the benchmark is visible.
set -eu
test "$(uname -r)" = 4.4.302-pacific || exit 1
id
for dir in /proc/[0-9]*; do
    test -r "$dir/cmdline" || continue
    IFS= read -r -d '' name 2>/dev/null <"$dir/cmdline" || continue
    case "$name" in org.chromium.chrome|org.chromium.chrome:*) ;; *) continue ;; esac
    for f in "$dir"/task/*/comm; do
        test -r "$f" || continue
        read -r role <"$f" || continue
        case "$role" in CrGpuMain|CrRendererMain|Chrome_ChildIOT|OpenXrRenderLoo) ;; *) continue ;; esac
        task=${f%/comm}
        tid=${task##*/}
        file=/proc/$tid/sched_wake_up_idle
        echo "$name $role $tid"
        ls -ln "$file" || :
        cat "$file" || :
        if test -w "$file";then echo writable;else echo readonly;fi
    done
done
