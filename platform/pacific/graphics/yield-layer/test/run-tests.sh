#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Run what ../build.sh built and print one PASS or FAIL line per check.
#   OUT=/abs/out test/run-tests.sh            (default ../out)
# Host part (out/host): the logic tests, then yieldtest on Mesa lavapipe through the real Vulkan
#   loader, with this layer above the Khronos validation layers. Every case must give the same
#   image hash as without the layer and no validation message; a build of the layer without its
#   query reset must give a message. The exit-handler check runs without the validation layers,
#   which themselves crash when Vulkan is torn down from an exit handler. The checks of the control
#   file name it with GO_YIELD_CONF; those of a live layer rewrite it while the program draws (read
#   again every millisecond here) and compare the image after every frame. With strace, the layer's
#   opens of the file are counted.
# Rig part (out/rig; needs BLOB and ROOT as ../../driver-tests/offdevice/run.sh does): the Android
#   arm64 layer under the headset's own driver. Nothing is drawn there; the checks read the
#   driver's command stream (test/dump.py) and the calls the driver received (CHAIN_TRACE). The
#   checks of the three control sources preload a stand-in for Android's properties
#   (test/propshim.c) and read qemu's system call trace for the opens of the control file.
# Build part (out/android, out/android32; needs readelf): what the Android libraries export, and what
#   kind of program out/android/yieldtest is and which libraries it asks for; and, when it was built,
#   what out/android/yield-layer-helper.apk holds (unzip; BUILD_TOOLS for apksigner and aapt2). Then
#   ../build.sh itself, run with stand-ins for the compilers and the SDK tools (needs keytool, zip and
#   unzip, no NDK): what it leaves behind after an NDK without 32-bit libraries and after a signature
#   that does not verify.
# Everything written goes to $OUT/results.
set -uo pipefail
T="$(cd "$(dirname "$0")" && pwd)"
O="${OUT:-$T/../out}"; RES="$O/results"; mkdir -p "$RES"
pass=0; fail=0
ok() { echo "PASS $1: $2"; pass=$((pass+1)); }
bad() { echo "FAIL $1: $2"; fail=$((fail+1)); }
check() { if [[ "$2" == "$3" ]]; then ok "$1" "$2"; else bad "$1" "got '$2', expected '$3'"; fi; }

if [[ -x "$O/host/yieldtest" ]]; then
    H="$O/host"
    export VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}"
    SYS_LAYERS="${SYS_LAYERS:-/usr/share/vulkan/explicit_layer.d}"
    if "$H/logic_test" > "$RES/logic.txt" 2>&1; then ok host-logic "$(tail -1 "$RES/logic.txt")"; else bad host-logic "$(tail -3 "$RES/logic.txt" | tr '\n' ' ')"; fi
    layered() {   # layered DIR EVERY SPLIT program args...
        local dir=$1 every=$2 split=$3; shift 3
        VK_LAYER_PATH="$dir:$SYS_LAYERS" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield:VK_LAYER_KHRONOS_validation \
            GO_YIELD_LOG=1 GO_YIELD_EVERY=$every GO_YIELD_SPLIT=$split "$@" 2>&1
    }
    : > "$RES/host.txt"
    CASES=("one" "strips --n 32" "static" "mixed" "blended" "multiview --n 1" "multiview --n 32" "secondary" "indexed --n 32" \
           "twopass --n 16" "reuse --n 600 --size 512x2048" "query" "threads --n 32" "clobber" "clobbersec" "many --n 40" "eyes")
    for c in "${CASES[@]}"; do
        # shellcheck disable=SC2086
        base=$("$H/yieldtest" --case $c 2>&1 | grep -o 'hash=[0-9a-f]*')
        wrong=""; n=0
        for cfg in "0 0" "4 0" "0 8" "1 8" "3 64"; do
            # shellcheck disable=SC2086
            out=$(layered "$H" $cfg "$H/yieldtest" --case $c)
            { echo "== case $c every/split $cfg"; echo "$out"; } >> "$RES/host.txt"
            got=$(grep -o 'hash=[0-9a-f]*' <<< "$out")
            [[ -n "$base" && "$got" == "$base" ]] || wrong+=" [$cfg: image $got, without the layer $base]"
            grep -q 'VUID\|Validation Error' <<< "$out" && wrong+=" [$cfg: validation message]"
            grep -q 'teardown done' <<< "$out" || wrong+=" [$cfg: did not finish]"
            n=$((n+1))
        done
        if [[ -z "$wrong" ]]; then ok "host-image $c" "$base in $n layer settings, no validation message"; else bad "host-image $c" "$wrong"; fi
    done
    # shellcheck disable=SC2046
    check host-split-count "$(grep -A9 '== case one every/split 0 8' "$RES/host.txt" | grep -o 'stamps=[0-9]* queries=[0-9]* split_draws=[0-9]* strips=[0-9]*' | head -1)" "stamps=28 queries=28 split_draws=4 strips=32"
    check host-multiview-queries "$(grep -A9 '== case multiview --n 1 every/split 0 8' "$RES/host.txt" | grep -o 'stamps=[0-9]* queries=[0-9]*' | head -1)" "stamps=28 queries=56"
    check host-blended "$(grep -A9 '== case blended every/split 0 8' "$RES/host.txt" | grep -o 'split_draws=[0-9]*.*' | head -1)" "split_draws=4 strips=32 unstamped: none uncut: blend=4"
    check host-exhaust "$(grep -A9 '== case reuse --n 600 --size 512x2048 every/split 1 8' "$RES/host.txt" | grep -o 'unstamped:.*uncut' | head -1)" "unstamped: exhausted=878 uncut"
    check host-threads "$(grep -A9 '== case threads --n 32 every/split 3 64' "$RES/host.txt" | grep -o 'draws=[0-9]* stamps=[0-9]* queries=[0-9]*' | head -1)" "draws=2048 stamps=640 queries=640"
    # a pass of many candidate draws: the subpass gets the strips of its budget and no more. The default at K=8 is 32:
    # 4 of 40 draws are cut in each of 4 frames; GO_YIELD_BUDGET=64: 8 of 40.
    cuts() { grep -o 'device destroyed.*' <<< "$1" | grep -o 'split_draws=[0-9]*.*' | tail -1; }
    hashof() { grep -o 'hash=[0-9a-f]*' <<< "$1" | tail -1; }
    check host-strip-budget "$(grep -A9 '== case many --n 40 every/split 0 8' "$RES/host.txt" | grep -o 'split_draws=[0-9]*.*' | head -1)" "split_draws=16 strips=128 unstamped: none uncut: budget=144"
    many=$("$H/yieldtest" --case many --n 40 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(layered "$H" 0 8 env GO_YIELD_BUDGET=64 "$H/yieldtest" --case many --n 40); echo "== budget 64, many"$'\n'"$out" >> "$RES/host.txt"
    check host-strip-budget-64 "$(hashof "$out") $(cuts "$out")" "$many split_draws=32 strips=256 unstamped: none uncut: budget=128"
    # two full-screen draws in one pass (the two eyes), K=32: both are cut by default (the default is then 64), the
    # second is refused with a budget of 32
    eyes=$("$H/yieldtest" --case eyes 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(layered "$H" 0 32 "$H/yieldtest" --case eyes); echo "== eyes K=32"$'\n'"$out" >> "$RES/host.txt"
    check host-eyes-split32 "$(hashof "$out") $(cuts "$out")" "$eyes split_draws=8 strips=256 unstamped: none uncut: none"
    out=$(layered "$H" 0 32 env GO_YIELD_BUDGET=32 "$H/yieldtest" --case eyes); echo "== eyes K=32 budget 32"$'\n'"$out" >> "$RES/host.txt"
    check host-eyes-budget32 "$(hashof "$out") $(cuts "$out")" "$eyes split_draws=4 strips=128 unstamped: none uncut: budget=4"
    # the same at K=64 on a target high enough for 64 strips: the default is 128 and both are cut, except that the
    # first frame's pool of 64 queries is used up by the first cut (the next frames have 256)
    eyes64=$("$H/yieldtest" --case eyes --size 512x2048 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(layered "$H" 0 64 "$H/yieldtest" --case eyes --size 512x2048); echo "== eyes K=64"$'\n'"$out" >> "$RES/host.txt"
    check host-eyes-split64 "$(grep -o 'device created: active, every=0 split=64 budget=[0-9]*' <<< "$out" | grep -o 'budget=.*') $(hashof "$out") $(cuts "$out")" \
        "budget=128 $eyes64 split_draws=7 strips=448 unstamped: none uncut: exhausted=1"
    out=$(layered "$H" 0 64 env GO_YIELD_BUDGET=64 "$H/yieldtest" --case eyes --size 512x2048); echo "== eyes K=64 budget 64"$'\n'"$out" >> "$RES/host.txt"
    check host-eyes-split64-budget64 "$(hashof "$out") $(cuts "$out")" "$eyes64 split_draws=4 strips=256 unstamped: none uncut: budget=4"
    # the budget control: 1..4096, anything else is the default, which is 32 strips or two cuts when that is more
    b=""
    for v in 1 32 4096 0 99999 many; do
        out=$(layered "$H" 0 8 env GO_YIELD_BUDGET=$v "$H/yieldtest" --case one); echo "== budget $v"$'\n'"$out" >> "$RES/host.txt"
        b+="$v:$(grep -o 'device created: active, every=0 split=8 budget=[0-9]*' <<< "$out" | grep -o '[0-9]*$') "
    done
    check host-budget-range "$b" "1:1 32:32 4096:4096 0:32 99999:4096 many:32 "
    b=""
    for k in 2 8 16 17 32 64; do
        out=$(layered "$H" 0 $k "$H/yieldtest" --case one); echo "== default budget, K=$k"$'\n'"$out" >> "$RES/host.txt"
        b+="$k:$(grep -o "device created: active, every=0 split=$k budget=[0-9]*" <<< "$out" | grep -o '[0-9]*$') "
    done
    check host-budget-default "$b" "2:32 8:32 16:32 17:34 32:64 64:128 "
    # a command buffer freed after every frame: the pool size learned in the first frame carries over to the next ones
    check host-grow-fresh "$(layered "$H" 1 0 "$H/yieldtest" --case strips --n 100 --frames 30 | grep -o 'unstamped:.*uncut' | head -1)" "unstamped: exhausted=35 uncut"
    check host-grow-fresh-multiview "$(layered "$H" 0 64 "$H/yieldtest" --case multiview --n 1 --frames 30 --size 512x2048 | grep -o 'split_draws=[0-9]*.*' | head -1)" \
        "split_draws=29 strips=1856 unstamped: none uncut: exhausted=1"
    # Vulkan torn down from an exit handler that was registered before the layer was loaded. Not counted when the
    # software GPU alone does not survive that.
    if [[ "$("$H/yieldtest" --case one --atexit 2>&1 | tail -1)" == "teardown done" ]]; then
        out=$(VK_LAYER_PATH="$H" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield GO_YIELD_LOG=1 GO_YIELD_SPLIT=8 "$H/yieldtest" --case one --atexit 2>&1); rc=$?
        echo "== exit handler"$'\n'"$out" >> "$RES/host.txt"
        if [[ $rc == 0 ]] && grep -q 'device destroyed every=0 split=8' <<< "$out" && [[ "$(tail -1 <<< "$out")" == "teardown done" ]]; then
            ok host-exit-handler "teardown from an exit handler ran to the end, the device was destroyed through the layer"
        else bad host-exit-handler "exit status $rc: $(tail -2 <<< "$out" | tr '\n' ' ')"; fi
    else echo "SKIP host-exit-handler: teardown from an exit handler does not finish on this software GPU without the layer"; fi
    # the per-process switch: the process name here is the path of yieldtest
    proc() {   # proc "VAR=value ..." -> the layer's device line and what it counted
        local out
        # shellcheck disable=SC2086
        out=$(env $1 VK_LAYER_PATH="$H:$SYS_LAYERS" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield:VK_LAYER_KHRONOS_validation GO_YIELD_LOG=1 GO_YIELD_SPLIT=8 \
            "$H/yieldtest" --case one 2>&1)
        echo "== proc $1"$'\n'"$out" >> "$RES/host.txt"
        echo "$(grep -o 'device created: [a-z]*[^"]*' <<< "$out" | head -1 | sed 's/ t=[0-9]*//; s/[ ,(]*$//') / $(grep -o 'submits=[0-9]*' <<< "$out" | tail -1) $(grep -o 'split_draws=[0-9]*' <<< "$out" | tail -1) / $(grep -o 'hash=[0-9a-f]*' <<< "$out")"
    }
    one=$("$H/yieldtest" --case one 2>&1 | grep -o 'hash=[0-9a-f]*')
    check host-proc-named "$(proc GO_YIELD_PROC=host/yieldtest)" "device created: active, every=0 split=8 budget=32 live=0 / submits=6 split_draws=4 / $one"
    check host-proc-other "$(proc GO_YIELD_PROC=org.chromium.chrome)" "device created: inactive (process filter: the process name does not contain debug.go.yield.proc / submits=0 split_draws=0 / $one"
    check host-notproc-named "$(proc GO_YIELD_NOTPROC=yieldtest)" "device created: inactive (process filter: the process name contains debug.go.yield.notproc / submits=0 split_draws=0 / $one"
    check host-notproc-other "$(proc GO_YIELD_NOTPROC=monado)" "device created: active, every=0 split=8 budget=32 live=0 / submits=6 split_draws=4 / $one"
    check host-proc-both "$(proc "GO_YIELD_PROC=yieldtest GO_YIELD_NOTPROC=host/")" "device created: inactive (process filter: the process name contains debug.go.yield.notproc / submits=0 split_draws=0 / $one"

    # ---- the periodic line comes every 120 frames, with the time
    out=$(layered "$H" 0 8 "$H/yieldtest" --case reuse --n 2 --frames 250); echo "== cadence"$'\n'"$out" >> "$RES/host.txt"
    check host-log-cadence "$(grep -o 'running every=0 split=8 budget=32 t=[0-9]* submits=[0-9]* ' <<< "$out" | sed 's/.*submits=//' | tr -d '\n')" "120 240 "

    # ---- a live layer (GO_YIELD_LIVE=1). Values off: active, and nothing is stamped or cut in any case.
    LIVE="$RES/goyield.conf"; zero='stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none'
    wrong=""
    for c in "${CASES[@]}"; do
        # shellcheck disable=SC2086
        base=$("$H/yieldtest" --case $c 2>&1 | grep -o 'hash=[0-9a-f]*')
        # shellcheck disable=SC2086
        out=$(layered "$H" 0 0 env GO_YIELD_LIVE=1 "$H/yieldtest" --case $c); echo "== live idle, case $c"$'\n'"$out" >> "$RES/host.txt"
        [[ -n "$base" && "$(hashof "$out")" == "$base" ]] || wrong+=" [$c: image $(hashof "$out"), without the layer $base]"
        grep -q 'device created: active, every=0 split=0 budget=32 live=1 t=' <<< "$out" || wrong+=" [$c: not active]"
        grep -q "device destroyed every=0 split=0 budget=32 t=[0-9]* submits=[0-9]* presents=0 draws=[0-9]* $zero\$" <<< "$out" || wrong+=" [$c: $(grep -o 'stamps=.*' <<< "$out" | tail -1)]"
        grep -q 'VUID\|Validation Error' <<< "$out" && wrong+=" [$c: validation message]"
        grep -q 'teardown done' <<< "$out" || wrong+=" [$c: did not finish]"
    done
    if [[ -z "$wrong" ]]; then ok host-live-idle "${#CASES[@]} cases with live=1 and both values 0: active, image as without the layer, $zero"; else bad host-live-idle "$wrong"; fi

    # live "VAR=value ..." yieldtest arguments... ; the layer above the validation layers, live and logging by the
    # environment, its three values in the control file $LIVE, which is not there until an --at writes it
    live() {
        local vars=$1; shift
        rm -rf "${LIVE:?}" "${LIVE:?}.new"
        # shellcheck disable=SC2086
        env VK_LAYER_PATH="$H:$SYS_LAYERS" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield:VK_LAYER_KHRONOS_validation GO_YIELD_LOG=1 GO_YIELD_LIVE=1 \
            GO_YIELD_LIVE_MS=1 GO_YIELD_CONF="$LIVE" $vars "$H/yieldtest" --conf "$LIVE" "$@" 2>&1
    }
    lines() { grep -o 'device created: .*\|changed every.*\|device destroyed.*' <<< "$1" | sed "s/ t=[0-9]*//; s| file $LIVE | file CONF |" | tr '\n' ';'; }
    FROMFILE="controls: environment (live log), file CONF (every split)"
    # Seven changes in eight frames, the image read back after every frame: every frame as without the layer.
    SWEEP="--at -1=0,0 --at 1=0,8 --at 2=0,0 --at 3=4,0 --at 4=1,8 --at 5=3,64,128 --at 6=0,0 --at 7=0,32,32"
    for c in "${CASES[@]}"; do
        [[ $c == threads* ]] && continue
        # shellcheck disable=SC2086
        base=$("$H/yieldtest" --case $c --frames 8 --frame-hashes 2>&1 | grep -o 'hashes=[0-9a-f,]*')
        # shellcheck disable=SC2086
        out=$(live "" --case $c --frames 8 --frame-hashes $SWEEP); echo "== live sweep, case $c"$'\n'"$out" >> "$RES/host.txt"
        got=$(grep -o 'hashes=[0-9a-f,]*' <<< "$out"); n=$(grep -c ': changed every=' <<< "$out"); wrong=""
        [[ ${#base} -eq 78 && "$got" == "$base" ]] || wrong+=" [frames $got, without the layer $base]"
        [[ $n == 7 ]] || wrong+=" [$n changes logged, 7 made]"
        grep -q 'VUID\|Validation Error' <<< "$out" && wrong+=" [validation message]"
        grep -q 'teardown done' <<< "$out" || wrong+=" [did not finish]"
        if [[ -z "$wrong" ]]; then ok "host-live-sweep $c" "8 frames, 7 changes: $base"; else bad "host-live-sweep $c" "$wrong"; fi
    done
    # What each line carries: the new values and the counters so far. Frames 0-1 at 0/0, 2-3 at K=8, 4 at 0/0, 5 at N=4.
    out=$(live "" --case one --frames 6 --at -1=0,0 --at 2=0,8 --at 4=0,0 --at 5=4,0); echo "== live segments"$'\n'"$out" >> "$RES/host.txt"
    check host-live-segments "$(lines "$out")" "device created: active, every=0 split=0 budget=32 live=1 $FROMFILE;changed every=0 split=8 budget=32 from=file submits=4 presents=0 draws=2 $zero;changed every=0 split=0 budget=32 from=file submits=7 presents=0 draws=4 stamps=14 queries=14 split_draws=2 strips=16 unstamped: none uncut: none;changed every=4 split=0 budget=32 from=file submits=9 presents=0 draws=5 stamps=14 queries=14 split_draws=2 strips=16 unstamped: none uncut: none;device destroyed every=4 split=0 budget=32 submits=11 presents=0 draws=6 stamps=14 queries=14 split_draws=2 strips=16 unstamped: none uncut: none;"
    t=$(grep -o 'device created: .*\|changed every.*\|device destroyed.*' <<< "$out" | grep -o ' t=[0-9]*' | cut -c4- | tr '\n' ' ')
    # shellcheck disable=SC2086
    if [[ $(wc -w <<< "$t") == 5 && "$(printf '%s\n' $t | sort -n -u | tr '\n' ' ')" == "$t" ]]; then ok host-live-times "the five lines carry rising CLOCK_MONOTONIC times: $t"; else bad host-live-times "times: $t"; fi
    # the change lines are written with the log control off, the summary lines are not
    out=$(live "GO_YIELD_LOG=0" --case one --frames 6 --at -1=0,0 --at 2=0,8 --at 4=0,0 --at 5=4,0); echo "== live, log off"$'\n'"$out" >> "$RES/host.txt"
    check host-live-log-off "$(grep -c ': changed every=' <<< "$out") changed, $(grep -c 'device destroyed\|: running ' <<< "$out") summary" "3 changed, 0 summary"
    one=$("$H/yieldtest" --case one 2>&1 | grep -o 'hash=[0-9a-f]*')
    # a frame recorded before a change and submitted after it keeps the values it began with: frame 2 is not cut, frame 3 is
    out=$(live "" --case one --at -1=0,0 --at 2=0,8); echo "== live, change before recording"$'\n'"$out" >> "$RES/host.txt"
    check host-live-early "$(hashof "$out") $(cuts "$out")" "$one split_draws=2 strips=16 unstamped: none uncut: none"
    out=$(live "" --case one --at -1=0,0 --at 2=0,8 --late); echo "== live, change after recording"$'\n'"$out" >> "$RES/host.txt"
    check host-live-late "$(hashof "$out") $(cuts "$out")" "$one split_draws=1 strips=8 unstamped: none uncut: none"
    # pipelines created while K was 0 are cut once K is 8: a static scissor (made dynamic at creation) and the four of "mixed"
    for c in static mixed; do
        base=$("$H/yieldtest" --case $c 2>&1 | grep -o 'hash=[0-9a-f]*')
        out=$(live "" --case $c --at -1=0,0 --at 2=0,8); echo "== live, pipelines of $c"$'\n'"$out" >> "$RES/host.txt"
        want="split_draws=2 strips=16 unstamped: none uncut: none"; [[ $c == mixed ]] && want="split_draws=8 strips=64 unstamped: none uncut: none"
        check "host-live-pipelines $c" "$(hashof "$out") $(cuts "$out")" "$base $want"
    done
    # K grows from 0 to 64 under two views: the first cut needs 126 queries, the pool has 64, the next recording has 256
    base=$("$H/yieldtest" --case multiview --n 1 --size 512x2048 --frames 6 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(live "" --case multiview --n 1 --size 512x2048 --frames 6 --at -1=0,0 --at 2=0,64); echo "== live, pool growth"$'\n'"$out" >> "$RES/host.txt"
    check host-live-grow "$(hashof "$out") $(grep -o 'device destroyed.*' <<< "$out" | grep -o 'stamps=.*')" "$base stamps=189 queries=378 split_draws=3 strips=192 unstamped: none uncut: exhausted=1"
    # A budget the file does not give follows K: 32 at K=8 (frame 1), 64 at K=32 (frame 2: both eyes cut). budget=32 sets
    # it (32 at K=32, frame 3: the second eye refused). A file without the key gives the default again (frames 4 and 5),
    # and so does budget=0 (frame 6: no change, no line).
    base=$("$H/yieldtest" --case eyes --frames 7 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(live "" --case eyes --frames 7 --at -1=0,0 --at 1=0,8 --at 2=0,32 --at 3=0,32,32 --at 4=0,8 --at 5=0,32 --at 6=0,32,0); echo "== live, budget follows K"$'\n'"$out" >> "$RES/host.txt"
    check host-live-budget-follows "$(grep -o ': changed every=0 split=[0-9]* budget=[0-9]*' <<< "$out" | sed 's/.*split=//; s/ budget=/:/' | tr '\n' ' ')/ $(hashof "$out") $(cuts "$out")" \
        "8:32 32:64 32:32 8:32 32:64 / $base split_draws=11 strips=256 unstamped: none uncut: budget=1"
    # Setting the budget to the value the default already gives changes nothing that is recorded and logs no line; kept
    # in the file, it is 32 at K=32 too, not the default's 64.
    out=$(live "" --case eyes --frames 4 --at -1=0,0 --at 1=0,8 --at 2=0,8,32 --at 3=0,32,32); echo "== live, budget set to the default's value"$'\n'"$out" >> "$RES/host.txt"
    check host-live-budget-set-quietly "$(grep -o ': changed every=0 split=[0-9]* budget=[0-9]*' <<< "$out" | sed 's/.*split=//; s/ budget=/:/' | tr '\n' ' ')/ $(cuts "$out")" \
        "8:32 32:32 / split_draws=5 strips=64 unstamped: none uncut: budget=1"
    # A file that is broken while the device lives changes nothing: K=8 from the file stays through a line that is not
    # key=value, a text without its line end, an empty file, no file, a value that is no number, the keys on two lines,
    # until a whole file says 0. The first reading that does not take the file says so in one line; the six broken states
    # that follow one another give no second line.
    refusals() { grep -o 'control file .*' <<< "$1" | sed "s|control file $LIVE |control file CONF |" | tr '\n' ';'; }
    base=$("$H/yieldtest" --case one --frames 8 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(live "" --case one --frames 8 --at -1=0,8 --at 1=junk --at 2=@nonl:every=0,split=0 --at 3=@empty --at 4=@rm --at 5=every=0,split=x --at 6=every=0/split=0 --at 7=0,0); echo "== live, file broken mid-run"$'\n'"$out" >> "$RES/host.txt"
    check host-live-broken-mid-run "$(lines "$out" | cut -d';' -f1,2 | sed 's/submits=[0-9]* presents=0 //') $(grep -c ': changed every=' <<< "$out") changed, $(hashof "$out") / $(refusals "$out")" \
        "device created: active, every=0 split=8 budget=32 live=1 $FROMFILE;changed every=0 split=0 budget=32 from=file draws=7 stamps=49 queries=49 split_draws=7 strips=56 unstamped: none uncut: none 1 changed, $base / control file CONF ignored: it holds a token that is not key=value; this device keeps every=0 split=8 budget=32;"
    # One line each time a reading stops taking the file, and the values in it are the ones the device keeps: the file
    # removed (frame 1), taken again with K=16 (frame 2), written with its keys on two lines (frame 3), emptied (frame 4,
    # still refused: no line), whole again (frame 5).
    base=$("$H/yieldtest" --case one --frames 6 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(live "GO_YIELD_LOG=0" --case one --frames 6 --at -1=0,8 --at 1=@rm --at 2=0,16 --at 3=every=0/split=0 --at 4=@empty --at 5=4,0); echo "== live, each refusal logged once"$'\n'"$out" >> "$RES/host.txt"
    check host-live-refusal-lines "$(grep -o 'control file .*\|changed every=[0-9]* split=[0-9]* budget=[0-9]* from=[a-z+]*' <<< "$out" | sed "s|control file $LIVE |control file CONF |" | tr '\n' ';') $(hashof "$out")" \
        "control file CONF ignored: it is not there any more; this device keeps every=0 split=8 budget=32;changed every=0 split=16 budget=32 from=file;control file CONF ignored: it holds key=value on more than one line; this device keeps every=0 split=16 budget=32;changed every=4 split=0 budget=32 from=file; $base"
    # A device that has taken no file yet: a file that appears and cannot be taken is named once, with the same line as
    # at device creation (the other sources rule, here none: the values stay 0); emptied, it is still refused and gives
    # no line; removed and written whole, it is taken.
    base=$("$H/yieldtest" --case one --frames 5 2>&1 | grep -o 'hash=[0-9a-f]*')
    out=$(live "GO_YIELD_LOG=0" --case one --frames 5 --at 1=junk --at 2=@empty --at 3=@rm --at 4=0,8); echo "== live, a bad file appears"$'\n'"$out" >> "$RES/host.txt"
    check host-live-bad-file-appears "$(grep -o 'control file .*\|changed every=[0-9]* split=[0-9]* budget=[0-9]* from=[a-z+]*' <<< "$out" | sed "s|control file $LIVE |control file CONF |" | tr '\n' ';') $(hashof "$out")" \
        "control file CONF ignored: it holds a token that is not key=value;changed every=0 split=8 budget=32 from=file; $base"
    # The file removed while the device lives: the values stay (frames 2 and 3 are cut like 0 and 1). Written again, it is read again.
    out=$(live "" --case one --frames 6 --at -1=0,8 --at 2=@rm --at 4=4,0); echo "== live, file removed mid-run"$'\n'"$out" >> "$RES/host.txt"
    check host-live-file-removed "$(lines "$out" | cut -d';' -f2 | sed 's/submits=[0-9]* presents=0 //') / $(grep -c ': changed every=' <<< "$out") changed / $(hashof "$out")" \
        "changed every=4 split=0 budget=32 from=file draws=4 stamps=28 queries=28 split_draws=4 strips=32 unstamped: none uncut: none / 1 changed / $one"
    # No file when the device is created: a live device looks for it at every reading, so a sweep can begin by writing it.
    out=$(live "" --case one --at 2=0,8); echo "== live, file appears"$'\n'"$out" >> "$RES/host.txt"
    check host-live-file-appears "$(lines "$out" | cut -d';' -f1,2 | sed 's/submits=[0-9]* presents=0 //') $(hashof "$out") $(cuts "$out")" \
        "device created: active, every=0 split=0 budget=32 live=1;changed every=0 split=8 budget=32 from=file draws=2 $zero $one split_draws=2 strips=16 unstamped: none uncut: none"
    # With live off the file is read when the device is created and not again; with live on, the process controls still rule.
    conf() {   # conf "VAR=value ..." yieldtest arguments... ; the layer above the validation layers, the control file $LIVE as it is
        local vars=$1; shift
        # shellcheck disable=SC2086
        env VK_LAYER_PATH="$H:$SYS_LAYERS" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield:VK_LAYER_KHRONOS_validation GO_YIELD_CONF="$LIVE" $vars "$H/yieldtest" "$@" 2>&1
    }
    created() { grep -o 'device created: .*' <<< "$1" | head -1 | sed "s/ t=[0-9]*//; s| file $LIVE | file CONF |; s/^device created: //"; }
    rm -rf "${LIVE:?}"; printf 'every=0 split=8\n' > "$LIVE"
    out=$(conf "GO_YIELD_LOG=1 GO_YIELD_LIVE_MS=1" --case one --conf "$LIVE" --at 2=0,0); echo "== file, not live"$'\n'"$out" >> "$RES/host.txt"
    check host-conf-not-live "$(created "$out") / $(grep -c ': changed every=' <<< "$out") changed / $(hashof "$out") $(cuts "$out")" \
        "active, every=0 split=8 budget=32 live=0 controls: environment (log), file CONF (every split) / 0 changed / $one split_draws=4 strips=32 unstamped: none uncut: none"
    out=$(live "GO_YIELD_PROC=org.chromium.chrome" --case one --at 2=0,0); echo "== live, other process"$'\n'"$out" >> "$RES/host.txt"
    check host-live-proc-other "$(grep -o 'device created: .*' <<< "$out") / $(grep -c ': changed every=' <<< "$out") changed / $(hashof "$out")" \
        "device created: inactive (process filter: the process name does not contain debug.go.yield.proc \"org.chromium.chrome\"), every=0 split=0 live=1 were asked for / 0 changed / $one"
    # four threads record while a fifth changes the values every 2 ms (three times, with draws that can be cut and that cannot)
    wrong=""; n=0
    for a in "--n 4" "--n 4" "--n 32"; do
        # shellcheck disable=SC2086
        base=$("$H/yieldtest" --case threads $a --frames 16 2>&1 | grep -o 'hash=[0-9a-f]*')
        # shellcheck disable=SC2086
        out=$(live "" --case threads $a --frames 16 --churn --at 0=3,64 --at 0=0,0 --at 0=1,8,32 --at 0=0,8); echo "== live, threads $a"$'\n'"$out" >> "$RES/host.txt"
        k=$(grep -c ': changed every=' <<< "$out"); n=$((n+k))
        [[ -n "$base" && "$(hashof "$out")" == "$base" ]] || wrong+=" [$a: image $(hashof "$out"), without the layer $base]"
        [[ $k -gt 0 ]] || wrong+=" [$a: no change was read]"
        grep -q 'VUID\|Validation Error' <<< "$out" && wrong+=" [$a: validation message]"
        grep -q 'teardown done' <<< "$out" || wrong+=" [$a: did not finish]"
    done
    if [[ -z "$wrong" ]]; then ok host-live-threads "3 runs, $n changes read while four threads recorded: image as without the layer, no validation message"; else bad host-live-threads "$wrong"; fi
    # The interval without the test override is 500 ms: a change is read no sooner after the device was created.
    wrong=""; n=0
    for settle in 20 600; do
        rm -rf "${LIVE:?}"; printf 'every=0 split=0\n' > "$LIVE"
        out=$(conf "GO_YIELD_LOG=1 GO_YIELD_LIVE=1" --case one --frames 2 --conf "$LIVE" --settle-ms $settle --at 1=0,8); echo "== live, default interval, settle $settle"$'\n'"$out" >> "$RES/host.txt"
        t0=$(grep -o 'device created: active.* t=[0-9]*' <<< "$out" | grep -o ' t=[0-9]*' | grep -o '[0-9]*$'); t1=$(grep -o ': changed every=0 split=8 budget=32 from=file t=[0-9]*' <<< "$out" | grep -o '[0-9]*$')
        [[ -z "$t1" ]] || { n=$((n+1)); [[ $((t1-t0)) -ge 500000000 ]] || wrong+=" [settle $settle ms: read after $(((t1-t0)/1000000)) ms]"; }
        [[ $settle == 20 || -n "$t1" ]] || wrong+=" [settle $settle ms: the change was not read]"
    done
    if [[ -z "$wrong" ]]; then ok host-live-interval "a change made 600 ms after the device was created is read, and none sooner than 500 ms ($n read)"; else bad host-live-interval "$wrong"; fi

    # ---- the control file with a device that is not live (GO_YIELD_CONF names the file here; on Android it is
    # /data/local/tmp/goyield.conf). The file alone turns the layer on.
    rm -rf "${LIVE:?}"; printf 'every=0 split=8 log=1\n' > "$LIVE"
    out=$(conf "" --case one); echo "== file alone"$'\n'"$out" >> "$RES/host.txt"
    check host-conf-file "$(created "$out") / $(hashof "$out") $(cuts "$out")" "active, every=0 split=8 budget=32 live=0 controls: file CONF (every split log) / $one split_draws=4 strips=32 unstamped: none uncut: none"
    # For each control the environment variable wins over the file, and the file gives the others. A variable that is
    # set and empty is not set. (Without properties here: the rig checks file over property.)
    printf '# all seven\nevery=4 split=8 budget=64 live=1 log=1 proc=yieldtest notproc=nosuch\n' > "$LIVE"
    got=""; wrong=""
    for v in "" GO_YIELD_EVERY=2 GO_YIELD_SPLIT=16 GO_YIELD_BUDGET=16 GO_YIELD_LIVE=0 GO_YIELD_LOG=0 GO_YIELD_PROC=other GO_YIELD_NOTPROC=yieldtest GO_YIELD_SPLIT=; do
        out=$(conf "$v" --case one); echo "== precedence, ${v:-no variable}"$'\n'"$out" >> "$RES/host.txt"
        got+="[${v:-none}] $(created "$out" | sed 's/ (process filter[^)]*)//'), $(grep -c 'device destroyed' <<< "$out") destroyed"$'\n'
        [[ "$(hashof "$out")" == "$one" ]] || wrong+=" [$v: image $(hashof "$out"), without the layer $one]"
        grep -q 'VUID\|Validation Error' <<< "$out" && wrong+=" [$v: validation message]"
    done
    all="file CONF (every split budget live log proc notproc)"
    want="[none] active, every=4 split=8 budget=64 live=1 controls: $all, 1 destroyed
[GO_YIELD_EVERY=2] active, every=2 split=8 budget=64 live=1 controls: environment (every), file CONF (split budget live log proc notproc), 1 destroyed
[GO_YIELD_SPLIT=16] active, every=4 split=16 budget=64 live=1 controls: environment (split), file CONF (every budget live log proc notproc), 1 destroyed
[GO_YIELD_BUDGET=16] active, every=4 split=8 budget=16 live=1 controls: environment (budget), file CONF (every split live log proc notproc), 1 destroyed
[GO_YIELD_LIVE=0] active, every=4 split=8 budget=64 live=0 controls: environment (live), file CONF (every split budget log proc notproc), 1 destroyed
[GO_YIELD_LOG=0] active, every=4 split=8 budget=64 live=1 controls: environment (log), file CONF (every split budget live proc notproc), 0 destroyed
[GO_YIELD_PROC=other] inactive, every=4 split=8 live=1 were asked for controls: environment (proc), file CONF (every split budget live log notproc), 1 destroyed
[GO_YIELD_NOTPROC=yieldtest] inactive, every=4 split=8 live=1 were asked for controls: environment (notproc), file CONF (every split budget live log proc), 1 destroyed
[GO_YIELD_SPLIT=] active, every=4 split=8 budget=64 live=1 controls: $all, 1 destroyed
"
    if [[ "$got" == "$want" && -z "$wrong" ]]; then ok host-conf-precedence "each of the 7 controls set in the file and in the environment: the variable wins, the file gives the other six, the line names both; an empty variable does not count"
    else bad host-conf-precedence "$wrong$(diff <(echo "$want") <(echo "$got") | grep '^[<>]' | tr '\n' ' ')"; fi
    # A file that cannot be taken whole is not used at all: one line with the reason, the layer as with no file (here:
    # off, and not even logging, though every such file but the last six asks for split=8 and log=1), the image the same.
    got=""; wrong=""; n=0
    broken() {   # broken NAME ; the file $LIVE is in place
        out=$(conf "" --case one); echo "== broken file: $1"$'\n'"$out" >> "$RES/host.txt"; n=$((n+1))
        got+="$1: $(grep -o 'control file .*' <<< "$out" | sed "s|control file $LIVE ignored: ||" | tr '\n' ';')"$'\n'
        [[ "$(grep -o 'device created: .*\|device destroyed.*' <<< "$out" | tr '\n' ';')" == "device created: inactive (controls off);" ]] || wrong+=" [$1: $(grep -o 'device created: .*\|device destroyed' <<< "$out" | tr '\n' ';')]"
        [[ "$(hashof "$out")" == "$one" ]] || wrong+=" [$1: image $(hashof "$out"), without the layer $one]"
        rm -rf "${LIVE:?}"
    }
    rm -rf "${LIVE:?}" "${LIVE:?}.target"
    printf 'split=8 log=1\njunk\n' > "$LIVE"; broken "a word"
    printf 'split=8\nlog=1\n' > "$LIVE"; broken "the keys on two lines"
    printf 'junk=1 every 4\nsplit=8 log=1\n' > "$LIVE"; broken "a word in the first line"
    printf 'split=8 log=1 every=x4\n' > "$LIVE"; broken "a value that is no number"
    printf 'split=8 log=1 live=\n' > "$LIVE"; broken "a number left out"
    printf 'split=8 log=1' > "$LIVE"; broken "no line end"
    printf 'split=8 log=1 \001\n' > "$LIVE"; broken "a control character"
    { printf 'split=8 log=1 #'; head -c 497 /dev/zero | tr '\0' '.'; printf '\n'; } > "$LIVE"; size=$(wc -c < "$LIVE"); broken "$size bytes"
    : > "$LIVE"; broken "empty"
    printf '# split=8 log=1\n' > "$LIVE"; broken "only a comment"
    mkdir "$LIVE"; broken "a directory"
    mkfifo "$LIVE"; broken "a pipe"
    # a pipe that holds a whole good line, its writer still there: not read, so the line is still in it afterwards
    mkfifo "$LIVE"; exec 9<> "$LIVE"; printf 'split=8 log=1\n' >&9; broken "a pipe that holds a good line"
    left=""; IFS= read -r -t 2 left <&9; exec 9>&-; [[ "$left" == "split=8 log=1" ]] || wrong+=" [the layer read the pipe: '$left' is left in it]"
    printf 'split=8 log=1\n' > "$LIVE.target"; ln -s "$LIVE.target" "$LIVE"; broken "a symbolic link to a good file"
    want="a word: it holds a token that is not key=value;
the keys on two lines: it holds key=value on more than one line;
a word in the first line: it holds a token that is not key=value;
a value that is no number: the value of every is not a decimal number;
a number left out: the value of live is not a decimal number;
no line end: its last line has no line end;
a control character: it holds a byte that is not printable text;
513 bytes: it is longer than 512 bytes;
empty: it is empty;
only a comment: it sets none of every, split, budget, live, log, proc, notproc;
a directory: it is not a plain file;
a pipe: it is not a plain file;
a pipe that holds a good line: it is not a plain file;
a symbolic link to a good file: it is a symbolic link;
"
    if [[ "$got" == "$want" && -z "$wrong" ]]; then ok host-conf-broken "$n files that do not parse or are no plain file: each ignored whole with one line that says why, the layer off, image as without the layer; the line in the pipe was not read"
    else bad host-conf-broken "$wrong$(diff <(echo "$want") <(echo "$got") | grep '^[<>]' | tr '\n' ' ')"; fi
    # 512 bytes are read: a file of exactly that size is taken (one byte more is in the list above)
    { printf 'split=8 log=1 #'; head -c 496 /dev/zero | tr '\0' '.'; printf '\n'; } > "$LIVE"
    out=$(conf "" --case one); echo "== 512 bytes"$'\n'"$out" >> "$RES/host.txt"
    check host-conf-512-bytes "$(wc -c < "$LIVE") bytes: $(created "$out") / $(cuts "$out")" "512 bytes: active, every=0 split=8 budget=32 live=0 controls: file CONF (split log) / split_draws=4 strips=32 unstamped: none uncut: none"
    # A device at the file's name is not read either (before the layer looked at what it had opened, /dev/zero was
    # read and called "longer than 512 bytes").
    out=$(conf "GO_YIELD_CONF=/dev/zero" --case one); echo "== a device"$'\n'"$out" >> "$RES/host.txt"
    check host-conf-device "$(grep -o 'control file .*' <<< "$out") / $(created "$out")" "control file /dev/zero ignored: it is not a plain file / inactive (controls off)"
    # A path longer than a log line has room for (here 8 directories of 100 characters) is shown as "..." and its last
    # 197 characters, so the line keeps what follows the path: the lists of keys, and the reason of a refusal.
    long="$RES/long"; rm -rf "${long:?}"; deep=$long; for d in a b c d e f g h; do deep+="/$(head -c 100 /dev/zero | tr '\0' "$d")"; done; mkdir -p "$deep"
    shown() { grep -o "$1" <<< "$2" | head -1 | sed "s|$3||" | awk '{ print length($1) " characters, " substr($1, 1, 3) " first, ends in " substr($1, length($1) - 16) }'; }
    printf 'split=8 log=1\n' > "$deep/goyield.conf"; out=$(conf "GO_YIELD_CONF=$deep/goyield.conf" --case one); echo "== long path"$'\n'"$out" >> "$RES/host.txt"
    r="path of $((${#deep} + 13)) characters: $(grep -o 'device created: active, every=0 split=8 budget=32 live=0' <<< "$out" | head -1) $(grep -o 'controls: file [^ ]* (split log)$' <<< "$out" | sed 's/file [^ ]* /file PATH /'), PATH shown as $(shown 'controls: file [^ ]*' "$out" 'controls: file ')"
    printf 'split=8 log=1' > "$deep/goyield.conf"; out=$(conf "GO_YIELD_CONF=$deep/goyield.conf" --case one); echo "== long path, broken file"$'\n'"$out" >> "$RES/host.txt"
    r+=" / $(grep -o 'control file [^ ]* ignored: .*' <<< "$out" | sed 's/file [^ ]* /file PATH /'), PATH shown as $(shown 'control file [^ ]*' "$out" 'control file ')"
    rm -rf "${long:?}"
    check host-conf-long-path "$r" "path of $((${#RES} + 826)) characters: device created: active, every=0 split=8 budget=32 live=0 controls: file PATH (split log), PATH shown as 200 characters, ... first, ends in hhhh/goyield.conf / control file PATH ignored: its last line has no line end, PATH shown as 200 characters, ... first, ends in hhhh/goyield.conf"
    # The file is not opened through a symbolic link (O_NOFOLLOW): the link is refused, the file it points to is taken
    # when the same name is that file.
    rm -rf "${LIVE:?}"; ln -s "$LIVE.target" "$LIVE"; out=$(conf "" --case one); echo "== symbolic link"$'\n'"$out" >> "$RES/host.txt"
    r="link: $(grep -o 'ignored: .*' <<< "$out") / $(created "$out")"
    rm -f "${LIVE:?}"; mv "$LIVE.target" "$LIVE"; out=$(conf "" --case one)
    check host-conf-symlink "$r; file: $(grep -c 'control file' <<< "$out") refusals / $(created "$out")" \
        "link: ignored: it is a symbolic link / inactive (controls off); file: 0 refusals / active, every=0 split=8 budget=32 live=0 controls: file CONF (split log)"
    # no file at that name: no line about it, and the layer is as without GO_YIELD_CONF
    rm -rf "${LIVE:?}"; out=$(conf "GO_YIELD_LOG=1 GO_YIELD_SPLIT=8" --case one); echo "== no file"$'\n'"$out" >> "$RES/host.txt"
    check host-conf-absent "$(grep -c 'control file' <<< "$out") lines about the file / $(created "$out") / $(hashof "$out") $(cuts "$out")" \
        "0 lines about the file / active, every=0 split=8 budget=32 live=0 / $one split_draws=4 strips=32 unstamped: none uncut: none"
    # A rewrite that is not atomic, racing the readings: a fifth thread empties the file, writes half of the next text,
    # then the rest, every 2 ms, while four threads record and the layer reads every millisecond. Every value the layer
    # takes is one of the four that were written whole: never part of a number, never 0 from the empty file. With
    # strace the readings that met the file empty or half written are counted.
    wrong=""; n=0; torn=0; emptied=0; whole=0
    sets="every=3 split=64 budget=128|every=1 split=8 budget=32|every=2 split=16 budget=32|every=4 split=32 budget=64"
    tracer=(); command -v strace > /dev/null && strace -f -qq -e trace=openat,read -o /dev/null true 2> /dev/null && tracer=(strace -f -qq -e "trace=openat,read" -o "$RES/torn.strace")
    for a in "--n 4" "--n 32"; do
        # shellcheck disable=SC2086
        base=$("$H/yieldtest" --case threads $a --frames 16 2>&1 | grep -o 'hash=[0-9a-f]*')
        rm -rf "${LIVE:?}" "${RES:?}/torn.strace"
        # shellcheck disable=SC2086
        out=$(env VK_LAYER_PATH="$H:$SYS_LAYERS" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield:VK_LAYER_KHRONOS_validation GO_YIELD_LOG=1 GO_YIELD_LIVE=1 GO_YIELD_LIVE_MS=1 GO_YIELD_CONF="$LIVE" \
            "${tracer[@]}" "$H/yieldtest" --conf "$LIVE" --case threads $a --frames 16 --churn --torn --at 0=3,64 --at 0=1,8,32 --at 0=2,16 --at 0=4,32,64 2>&1)
        echo "== live, torn rewrites, threads $a"$'\n'"$out" >> "$RES/host.txt"
        k=$(grep -c ': changed every=' <<< "$out"); n=$((n+k))
        other=$(grep -o ': changed every=[0-9]* split=[0-9]* budget=[0-9]*' <<< "$out" | sed 's/: changed //' | grep -v -x -E "$sets" | sort -u | tr '\n' ',')
        [[ -z "$other" ]] || wrong+=" [$a: took values that were never written: $other]"
        [[ -n "$base" && "$(hashof "$out")" == "$base" ]] || wrong+=" [$a: image $(hashof "$out"), without the layer $base]"
        [[ $k -gt 0 ]] || wrong+=" [$a: no change was read]"
        grep -q 'VUID\|Validation Error' <<< "$out" && wrong+=" [$a: validation message]"
        grep -q 'teardown done' <<< "$out" || wrong+=" [$a: did not finish]"
        if [[ -s "$RES/torn.strace" ]]; then   # the read that follows each of the layer's opens of the file, in the same thread
            r=$(awk -v f="$LIVE\"" 'index($0, f) && /O_RDONLY/ { fd[$1] = 1; next } fd[$1] && / read\(/ { fd[$1] = 0; n = $NF; if (n == 0) e++; else if ($0 ~ /\\n", 513\)/) w++; else t++ } END { print e + 0, t + 0, w + 0 }' "$RES/torn.strace")
            # shellcheck disable=SC2086
            set -- $r; emptied=$((emptied+$1)); torn=$((torn+$2)); whole=$((whole+$3))
            cat "$RES/torn.strace" >> "$RES/torn-all.strace"
        fi
    done
    seen="strace not here: the readings were not counted"; [[ ${#tracer[@]} == 0 ]] || seen="the layer read the file empty $emptied times, half written $torn times, whole $whole times"
    [[ ${#tracer[@]} == 0 || $((emptied+torn)) -gt 0 ]] || wrong+=" [no reading met the file empty or half written: the check did not test what it is for]"
    if [[ -z "$wrong" ]]; then ok host-live-torn "2 runs, $n changes taken while a thread rewrote the file in place: each one of the four value sets written, image as without the layer; $seen"; else bad host-live-torn "$wrong ($seen)"; fi
    # How often the file is opened, with strace: once when a device is created, whether the file is there or not and
    # whether the device is live or not; once per reading of a live device (here two, 600 ms after each rewrite, at the
    # default interval of 500 ms); never when no variable names a file (off Android).
    if command -v strace > /dev/null && strace -f -qq -e trace=openat -o /dev/null true 2> /dev/null; then
        opens() {   # opens "VAR=value ..." yieldtest arguments... -> "<opens of the file by the layer> <of them failed>"
            local vars=$1; shift
            # shellcheck disable=SC2086
            env VK_LAYER_PATH="$H" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield $vars strace -f -qq -e trace=openat -o "$RES/opens.strace" "$H/yieldtest" "$@" > "$RES/opens.out" 2>&1
            { echo "== opens: $vars $*"; cat "$RES/opens.out"; grep -F "goyield.conf" "$RES/opens.strace"; } >> "$RES/host.txt"
            echo "$(grep -F "goyield.conf\"" "$RES/opens.strace" | grep -c 'O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC') $(grep -F "goyield.conf\"" "$RES/opens.strace" | grep -c 'O_RDONLY.* = -1 ENOENT')"
        }
        rm -rf "${LIVE:?}"; r="absent: $(opens "GO_YIELD_CONF=$LIVE" --case one)"
        printf 'every=0 split=8\n' > "$LIVE"; r+=" / present, not live: $(opens "GO_YIELD_CONF=$LIVE" --case one)"
        r+=" / live, 2 readings: $(opens "GO_YIELD_CONF=$LIVE GO_YIELD_LIVE=1" --case one --frames 3 --conf "$LIVE" --settle-ms 600 --at 1=0,16 --at 2=0,8,64) $(grep -c ': changed every=' "$RES/opens.out") changed"
        r+=" / no file named: $(opens "GO_YIELD_SPLIT=8 GO_YIELD_LIVE=1" --case one | cut -d' ' -f1) $(grep -c 'openat' "$RES/opens.strace" | sed 's/^[1-9][0-9]*$/traced/')"
        check host-conf-opens "$r" "absent: 1 1 / present, not live: 1 0 / live, 2 readings: 3 0 2 changed / no file named: 0 traced"
    else echo "SKIP host-conf-opens: strace is not here or cannot trace"; fi

    # ---- yieldtest --all and --layer, as the headset runs them: once without the layer, then the layer by name at three settings
    wrong=""; first=""
    for cfg in "none" "0 8" "4 0" "1 8"; do
        if [[ $cfg == none ]]; then out=$("$H/yieldtest" --all 2>&1); rc=$?
        else out=$(VK_LAYER_PATH="$H" GO_YIELD_EVERY=${cfg% *} GO_YIELD_SPLIT=${cfg#* } "$H/yieldtest" --all --layer 2>&1); rc=$?; fi
        echo "== all, $cfg (exit status $rc)"$'\n'"$out" >> "$RES/host.txt"
        col=$(grep -o '^case=[a-z0-9]* hash=[0-9a-f-]*' <<< "$out" | tr '\n' ' ')
        [[ -n "$first" ]] || first=$col
        [[ $rc == 0 && $(wc -l <<< "$out") == 17 && $(grep -c '^case=[a-z0-9]* hash=[0-9a-f]\{8\} .*ok$\|^case=[a-z0-9]* hash=[0-9a-f]\{8\} ok$' <<< "$out") == 17 ]] || wrong+=" [$cfg: exit status $rc, $(grep -c ' ok$' <<< "$out") of 17 lines ok]"
        [[ "$col" == "$first" ]] || wrong+=" [$cfg: hashes differ from the run without the layer]"
        [[ $cfg == none ]] || [[ $(grep -c "^case=[a-z0-9]* hash=[0-9a-f]* every=${cfg% *} split=${cfg#* } budget=32 submits=" <<< "$out") == 17 ]] || wrong+=" [$cfg: lines without the layer's counters]"
    done
    if [[ -z "$wrong" ]]; then ok host-all "4 runs of 17 cases (no layer; --layer at 0/8, 4/0, 1/8): one line per case, same hash per case, the layer's counters on its lines"; else bad host-all "$wrong"; fi
    check host-all-one-line "$(VK_LAYER_PATH="$H" GO_YIELD_SPLIT=8 "$H/yieldtest" --all --layer 2>&1 | grep '^case=eyes ')" \
        "case=eyes $eyes every=0 split=8 budget=32 submits=6 presents=0 draws=8 stamps=60 queries=60 split_draws=8 strips=64 unstamped: none uncut: none ok"
    # --layer with a layer that does nothing: each line says so in place of the counters
    out=$(VK_LAYER_PATH="$H" GO_YIELD_SPLIT=8 GO_YIELD_PROC=org.chromium.chrome "$H/yieldtest" --all --layer 2>&1); rc=$?; echo "== all, layer inactive (exit status $rc)"$'\n'"$out" >> "$RES/host.txt"
    check host-all-inactive "exit status $rc, $(grep -c '^case=[a-z0-9]* hash=[0-9a-f]\{8\} layer inactive (process filter: the process name does not contain debug.go.yield.proc "org.chromium.chrome"), every=0 split=8 were asked for ok$' <<< "$out") of $(wc -l <<< "$out") lines say inactive / $(VK_LAYER_PATH="$H" "$H/yieldtest" --all --layer 2>&1 | grep '^case=one ')" \
        "exit status 0, 17 of 17 lines say inactive / case=one $one layer inactive (controls off) ok"
    # --layer where the loader does not have the layer: every case fails and the exit status says so
    out=$("$H/yieldtest" --all --layer 2>&1); rc=$?; echo "== all, layer not there (exit status $rc)"$'\n'"$out" >> "$RES/host.txt"
    check host-all-no-layer "exit status $rc, $(grep -c '^case=[a-z0-9]* hash=-------- FAILED the loader does not list VK_LAYER_GOREVIVAL_yield' <<< "$out") of $(wc -l <<< "$out") lines FAILED" "exit status 1, 17 of 17 lines FAILED"

    # The exit status of yieldtest: 0 for --help, 2 for wrong arguments (with the usage), 1 for a run that failed (here: no
    # driver to create an instance with), 0 for a run that finished.
    st=""
    "$H/yieldtest" --help > "$RES/usage.txt" 2>&1; st+="help:$? "
    "$H/yieldtest" --bogus >> "$RES/usage.txt" 2>&1; st+="bogus:$? "
    "$H/yieldtest" --case nosuch >> "$RES/usage.txt" 2>&1; st+="nosuch:$? "
    "$H/yieldtest" --case >> "$RES/usage.txt" 2>&1; st+="novalue:$? "
    VK_ICD_FILENAMES=/nonexistent/icd.json "$H/yieldtest" --case one >> "$RES/usage.txt" 2>&1; st+="nodriver:$? "
    "$H/yieldtest" --case one >> "$RES/usage.txt" 2>&1; st+="one:$? "
    check host-exit-status "$st/ $(grep -c '^usage: yieldtest' "$RES/usage.txt") usage texts, $(grep -c '^error ' "$RES/usage.txt") error lines" "help:0 bogus:2 nosuch:2 novalue:2 nodriver:1 one:0 / 4 usage texts, 4 error lines"
    # A device the layer is inactive for writes its creation line, and with the log control set a "device destroyed" line
    # whose counters are all 0.
    out=$(VK_LAYER_PATH="$H" VK_INSTANCE_LAYERS=VK_LAYER_GOREVIVAL_yield GO_YIELD_LOG=1 "$H/yieldtest" --case one 2>&1); echo "== inactive, log on"$'\n'"$out" >> "$RES/host.txt"
    check host-inactive-lines "$(grep -o 'device created: .*\|device destroyed.*' <<< "$out" | sed 's/ t=[0-9]*//' | tr '\n' ';')" \
        "device created: inactive (controls off);device destroyed every=0 split=0 budget=32 submits=0 presents=0 draws=0 $zero;"
    # The README's blocks for the headset, taken from the file as it is (test/readme_blocks.py).
    README="$T/../README.md"; RB="$T/readme_blocks.py"
    # Every block says where it runs, and every command for the headset is a full path to a program that side has.
    if r=$(python3 -I "$RB" check "$README"); then ok host-readme-blocks "$r"; else bad host-readme-blocks "$r"; fi
    # STEER's line that writes the control file and CLEAR's line that removes it, run here with this machine's chmod,
    # mv and rm and the file's path replaced: the layer takes the file the line writes, and CLEAR leaves nothing.
    setline=$(python3 -I "$RB" block "$README" STEER "# outer adb shell" 0 | grep '^echo "every=' | sed "s|/system/bin/toybox ||g; s|/data/local/tmp/goyield.conf|$LIVE|g")
    clearline=$(python3 -I "$RB" block "$README" STEER "# outer adb shell" 1 | grep 'toybox rm -f' | sed "s|/system/bin/toybox ||g; s|/data/local/tmp/goyield.conf|$LIVE|g")
    rm -rf "${LIVE:?}" "${LIVE:?}.new"
    if [[ "$setline" == echo*"$LIVE.new"*"$LIVE" && "$clearline" == "rm -f $LIVE $LIVE.new" ]]; then
        sh -c "$setline"; out=$(conf "" --case one); echo "== README SET line: $setline"$'\n'"$out" >> "$RES/host.txt"
        r="$(stat -c %a "$LIVE") $(cat "$LIVE") / $(created "$out") / $(ls "$LIVE.new" 2> /dev/null | wc -l) left beside it"
        sh -c "$clearline"; r+=" / after CLEAR $(ls "$LIVE" "$LIVE.new" 2> /dev/null | wc -l) files"
        check host-readme-set-clear "$r" "644 every=0 split=8 budget=0 live=1 log=1 / active, every=0 split=8 budget=32 live=1 controls: file CONF (every split budget live log) / 0 left beside it / after CLEAR 0 files"
    else bad host-readme-set-clear "the README's SET or CLEAR line was not found: '$setline' '$clearline'"; fi
    # The README lets a line of an outer-shell block be run as  adb shell '<line>' . CLEAR, PROVE and REMOVE's outer
    # block run that way here, line by line: adb is a function that hands its arguments, joined by blanks, to sh -c, as
    # adb does; toolbox is a stand-in that records how many arguments it got; toybox runs this machine's tool of that
    # name; /data/local is a directory here. Every setprop must arrive with a name and a value, the empty value
    # included (a line with '' inside the quotes arrives with one argument fewer, and setprop then prints its usage and
    # sets nothing), and PROVE's grep must print the lines of its table, each starting with its tag.
    A="$RES/adb-form"; rm -rf "${A:?}"; mkdir -p "$A/bin" "$A/data/local/tmp" "$A/data/local/debug/vulkan"
    printf '%s\n' '#!/bin/sh' "echo \"\$# [\$1] [\$2] [\$3]\" >> '$A/toolbox.log'" > "$A/bin/toolbox"
    printf '%s\n' '#!/bin/sh' 'tool=$1; shift; exec "$tool" "$@"' > "$A/bin/toybox"; chmod 755 "$A/bin/toolbox" "$A/bin/toybox"
    adb() { shift; sh -c "$*"; }   # adb shell ARGS...
    asadb() {   # asadb HEADING INDEX : every line of that outer-shell block as adb shell '<line>'
        local line
        python3 -I "$RB" block "$README" "$1" "# outer adb shell" "$2" | sed "s|/system/bin/|$A/bin/|g; s|/data/local/|$A/data/local/|g" | while IFS= read -r line; do
            [[ -z "$line" ]] || eval "adb shell '$line'"
        done
    }
    printf '%s\n' 'every=0 split=8 budget=0 live=1 log=1' > "$A/data/local/tmp/goyield.conf"
    printf '%s\n' 'ActivityManager Start proc 4321:org.chromium.chrome/u0a77 for top-activity' 'GraphicsEnvironment GPU debug layers enabled for org.chromium.chrome' \
        'GraphicsEnvironment Vulkan debug layer list: VK_LAYER_GOREVIVAL_yield' "vulkan failed to open layer directory '/data/local/debug/vulkan': Permission denied" \
        "vulkan failed to open apk '/data/app/x/base.apk': -5" "vulkan failed to load layer library '/data/app/x/lib/arm64/libVkLayer_GOREVIVAL_yield.so': dlopen failed" \
        'vulkan Loaded layer VK_LAYER_GOREVIVAL_yield' 'SurfaceFlinger layer directory of nothing' \
        'GoYield org.chromium.chrome:privileged_process0(4400): device created: active, every=0 split=8 budget=32 live=1 t=1 controls: file /data/local/tmp/goyield.conf (every split budget live log)' \
        'chromium the last line' > "$A/data/local/tmp/fw-start"
    : > "$A/toolbox.log"; asadb STEER 1 > "$A/clear.out" 2>&1
    r="CLEAR: $(grep -c '^3 \[setprop\] \[debug\.go\.yield\.[a-z]*\] \[\]$' "$A/toolbox.log") of $(wc -l < "$A/toolbox.log") setprop lines arrived with a name and an empty value, $(ls "$A/data/local/tmp" | grep -c goyield) control files left"
    prove=$(asadb PROVE 0 2>&1 | grep -v "^-.* $A/data/local/tmp/fw-start\$")
    r+=" / PROVE: $(grep -c . <<< "$prove") lines, $(grep -c '^GoYield \|^GraphicsEnvironment \|^vulkan \|^SurfaceFlinger ' <<< "$prove") start with their tag, $(grep -c 'Loaded layer\|failed to' <<< "$prove") of the loader"
    : > "$A/toolbox.log"; asadb REMOVE 0 > "$A/remove.out" 2>&1
    r+=" / REMOVE: $(grep -c '^3 \[setprop\] \[debug\.[a-z.]*\] \[\]$' "$A/toolbox.log") of $(wc -l < "$A/toolbox.log") setprop lines arrived with a name and an empty value"
    { echo "== README outer-shell lines as adb shell '<line>'"; cat "$A/clear.out"; echo "$prove"; cat "$A/remove.out" "$A/toolbox.log"; } >> "$RES/host.txt"
    check host-readme-adb-form "$r" "CLEAR: 7 of 7 setprop lines arrived with a name and an empty value, 0 control files left / PROVE: 8 lines, 8 start with their tag, 4 of the loader / REMOVE: 2 of 2 setprop lines arrived with a name and an empty value"
    # PICTURE-HASH: the guest launcher script run by sh, with the program's path and the output directory replaced,
    # then the PC's two comparison lines. With a driver: four files of 17 lines ok and three verdicts. Without one
    # (every run fails the same way, so the hash columns are equal): no verdict. A control file with other values in
    # every key is in place during the good run and changes nothing, because the script sets every control.
    guest=$(python3 -I "$RB" block "$README" PICTURE-HASH "# guest launcher script" | sed "s|/data/local/tmp/yieldtest-arm64|$H/yieldtest|g; s|/data/local/tmp/hash-|hash-|g")
    pc=$(python3 -I "$RB" block "$README" PICTURE-HASH "# on the PC" 1 | grep '^for f in')
    rm -rf "${RES:?}/readme-hash"; mkdir -p "$RES/readme-hash/good" "$RES/readme-hash/bad"
    printf 'every=9 split=64 budget=7 live=1 log=0 proc=no-such-process notproc=yieldtest\n' > "$LIVE"
    good=$(cd "$RES/readme-hash/good" && GO_YIELD_CONF="$LIVE" VK_LAYER_PATH="$H" sh -c "$guest" 2>&1 && bash -c "$pc" 2>&1 | grep 'lines ok$\|same pictures$')
    bad=$(cd "$RES/readme-hash/bad" && VK_ICD_FILENAMES=/nonexistent/icd.json VK_LAYER_PATH="$H" sh -c "$guest" 2>&1 && bash -c "$pc" 2>&1 | grep 'lines ok$\|same pictures$')
    rm -rf "${LIVE:?}"
    { echo "== README picture-hash blocks"; echo "$guest"; echo "$pc"; echo "-- with a driver"; echo "$good"; echo "-- without"; echo "$bad"; } >> "$RES/host.txt"
    check host-readme-hash-block "$(grep -c -- '--all' <<< "$guest") runs, $(grep -c 'picture-hash runs done' <<< "$good") done / with a driver: $(grep -c ': 17 of 17 lines ok$' <<< "$good") files of 17 ok, $(grep -c 'same pictures$' <<< "$good") verdicts / without: $(grep -c ': 0 of 17 lines ok$' <<< "$bad") files of 0 ok, $(grep -c 'same pictures$' <<< "$bad") verdicts / first counters: $(grep -o '^case=one hash=[0-9a-f]* every=0 split=8 budget=[0-9]*' "$RES/readme-hash/good/hash-0-8.txt" | grep -o 'every.*')" \
        "4 runs, 1 done / with a driver: 4 files of 17 ok, 3 verdicts / without: 4 files of 0 ok, 0 verdicts / first counters: every=0 split=8 budget=32"
    # every line the layer logs starts with the process name and the pid
    n=$(grep -c '^GoYield: ' "$RES/host.txt"); m=$(grep -c "^GoYield: $H/yieldtest([0-9]*): " "$RES/host.txt")
    if [[ $n -gt 0 && $n == "$m" ]]; then ok host-log-identity "$n log lines, all start with the process name and pid"; else bad host-log-identity "$m of $n log lines start with the process name and pid"; fi
    check host-device-line "$(layered "$H" 0 0 "$H/yieldtest" --case one | grep -o 'device created: .*')" "device created: inactive (controls off)"
    neg=$(layered "$H/negative" 0 8 "$H/yieldtest" --case one | grep -c 'VUID')
    if [[ "$neg" -gt 0 ]]; then ok host-negative-control "the layer without its query reset draws $neg validation messages"; else bad host-negative-control "no validation message: the validation layers do not see the layer's calls"; fi
    a=$("$H/gpuchunk" --shape one --seconds 0.3 --fps 0 --iters 8 2>&1 | grep -o 'centre=[0-9a-f]*')
    b=$(layered "$H" 0 8 "$H/gpuchunk" --shape one --seconds 0.3 --fps 0 --iters 8 | grep -o 'centre=[0-9a-f]*')
    check host-gpuchunk-pixel "$b" "$a"
fi

if [[ -x "$O/rig/yieldtest" ]]; then
    RUN="$T/../../driver-tests/offdevice/run.sh"; DUMP="$T/dump.py"
    : "${BLOB:?directory holding the driver files copied from your own headset}" "${ROOT:?Android root of the off-device rig}"
    LAYER=libVkLayer_GOREVIVAL_yield.so
    # The rig's layer and test program are the ones of out/android: build.sh copies them, and a build without RIG_OUT
    # leaves an out/rig of an earlier build as it was.
    if cmp -s "$O/rig/lib/$LAYER" "$O/android/$LAYER" && cmp -s "$O/rig/yieldtest" "$O/android/yieldtest"; then ok rig-same-build "out/rig holds the layer and the test program of out/android"
    else bad rig-same-build "out/rig holds another layer or test program than out/android: build again with RIG_OUT"; fi
    rig() {   # rig NAME "ENV=..." program args... ; writes NAME.ib (command stream), NAME.trace (calls the driver got), NAME.out
        local name=$1 vars=$2; shift 2
        rm -f "${RES:?}/$name.ib" "${RES:?}/$name.trace"
        # shellcheck disable=SC2086
        env $vars GO_YIELD_LOG=1 OUT="$O/rig" QUIET=1 FAKE_KGSL_DUMP="$RES/$name.ib" KLOG="$RES/$name.klog" CHAIN_TRACE="$RES/$name.trace" \
            timeout 600 bash "$RUN" "$@" > "$RES/$name.out" 2>&1
    }
    waits() { python3 -I "$DUMP" waits "$RES/$1.ib" "${2:-2}"; }
    words() { python3 -I "$DUMP" words "$RES/$1.ib" "${2:-1}" ${3:-}; }
    eachwaits() { local name=$1 i out=""; shift; for i in "$@"; do out+="$(waits "$name" "$i"); "; done; echo "$out"; }   # waits of several submissions
    scissors() { python3 -I "$DUMP" scissors "$RES/$1.ib" "${2:-2}"; }
    finished() { grep -q 'teardown done' "$RES/$1.out" && ! grep -qi 'signal\|unresolved\|^error' "$RES/$1.out"; }
    log() { grep -o "device destroyed.*" "$RES/$1.out" | tail -1; }
    G="--seconds 0.4 --fps 0 --iters 4"

    # (i) controls off: the same command stream as with no layer in the chain (the library mapped in both runs)
    # shellcheck disable=SC2086
    rig g-one-none "CHAIN_MAP=$LAYER" gpuchunk --shape one $G
    # shellcheck disable=SC2086
    rig g-one-off "CHAIN_LAYER=$LAYER" gpuchunk --shape one $G
    if r=$(python3 -I "$DUMP" same "$RES/g-one-none.ib" "$RES/g-one-off.ib" 100); then ok rig-passthrough-one "$r"; else bad rig-passthrough-one "$r"; fi
    check rig-passthrough-hooks "$(grep -o 'device: .*' "$RES/g-one-off.out" | sort -u)" "device: 138 commands, 1 of them answered by the layer"
    # gpuchunk creates its device in two processes; each logs its line
    check rig-device-line-off "$(grep -o 'gpuchunk([0-9]*): device created: .*' "$RES/g-one-off.out" | sed 's/([0-9]*)//' | sort -u)" "gpuchunk: device created: inactive (controls off)"
    # shellcheck disable=SC2086
    rig g-strips-none "CHAIN_MAP=$LAYER" gpuchunk --shape strips --n 32 $G
    # shellcheck disable=SC2086
    rig g-strips-off "CHAIN_LAYER=$LAYER" gpuchunk --shape strips --n 32 $G
    if r=$(python3 -I "$DUMP" same "$RES/g-strips-none.ib" "$RES/g-strips-off.ib" 100); then ok rig-passthrough-strips "$r"; else bad rig-passthrough-strips "$r"; fi

    # (ii) one full-screen draw, split=8: eight draws with a wait between them
    check rig-one-plain "$(waits g-one-none)" "draws=1 waits_after=[]"
    # shellcheck disable=SC2086
    rig g-one-split8 "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" gpuchunk --shape one --seconds 3 --fps 0 --iters 4
    check rig-one-split8 "$(waits g-one-split8)" "draws=8 waits_after=[1,2,3,4,5,6,7]"
    check rig-one-split8-strips "$(awk '/^begin/{n++} n==5 && /scissor/' "$RES/g-one-split8.trace" | tr -s ' ' | tr '\n' ';')" \
        " scissor 0,0 1024x1024; scissor 0,0 1024x128; scissor 0,128 1024x128; scissor 0,256 1024x128; scissor 0,384 1024x128; scissor 0,512 1024x128; scissor 0,640 1024x128; scissor 0,768 1024x128; scissor 0,896 1024x128; scissor 0,0 1024x1024;"
    check rig-one-split8-pools "$(grep -c 'createquerypool type=2 count=64' "$RES/g-one-split8.trace") pool(s) for $(grep -c '^submit' "$RES/g-one-split8.trace") submits" \
        "1 pool(s) for $(grep -c '^submit' "$RES/g-one-split8.trace") submits"
    if grep -q 'GoYield\] [^ ]*/gpuchunk([0-9]*): running every=0 split=8 budget=32 t=[0-9]* submits=120 ' "$RES/g-one-split8.out"; then ok rig-log-line "$(grep -o 'running every=0 split=8 budget=32 t=[0-9]* submits=120 .*' "$RES/g-one-split8.out" | head -1)"; else bad rig-log-line "no summary at 120 submits"; fi
    check rig-log-cadence "$(grep -o 'running every=0 split=8 budget=32 t=[0-9]* submits=[0-9]* ' "$RES/g-one-split8.out" | sed 's/.*submits=//' | head -5 | tr -d '\n')" "120 240 360 480 600 "
    check rig-device-line-on "$(grep -o 'gpuchunk([0-9]*): device created: .*' "$RES/g-one-split8.out" | sed 's/([0-9]*)//; s/ t=[0-9]*//' | sort -u)" "gpuchunk: device created: active, every=0 split=8 budget=32 live=0"

    # the per-process switch (under qemu the process name is the path of the program): in a process it rules out, the
    # command stream is the one without the layer and the layer answers one device command, as with the controls off
    # shellcheck disable=SC2086
    rig g-proc-other "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8 GO_YIELD_PROC=org.chromium.chrome" gpuchunk --shape one $G
    if r=$(python3 -I "$DUMP" same "$RES/g-one-none.ib" "$RES/g-proc-other.ib" 100); then ok rig-proc-other "$r"; else bad rig-proc-other "$r"; fi
    check rig-proc-other-hooks "$(grep -o 'device: .*' "$RES/g-proc-other.out" | sort -u) / $(grep -o 'device created: [a-z]* (process filter' "$RES/g-proc-other.out" | sort -u)" \
        "device: 138 commands, 1 of them answered by the layer / device created: inactive (process filter"
    # shellcheck disable=SC2086
    rig g-notproc-named "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8 GO_YIELD_NOTPROC=rig/gpuchunk" gpuchunk --shape one $G
    if r=$(python3 -I "$DUMP" same "$RES/g-one-none.ib" "$RES/g-notproc-named.ib" 100); then ok rig-notproc-named "$r"; else bad rig-notproc-named "$r"; fi
    # shellcheck disable=SC2086
    rig g-proc-named "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8 GO_YIELD_PROC=rig/gpuchunk GO_YIELD_NOTPROC=monado" gpuchunk --shape one $G
    check rig-proc-named "$(waits g-proc-named)" "draws=8 waits_after=[1,2,3,4,5,6,7]"

    # (iii) 32 scissored draws, every=4: a wait after every fourth draw
    check rig-strips-plain "$(waits g-strips-none)" "draws=32 waits_after=[]"
    # shellcheck disable=SC2086
    rig g-strips-every4 "CHAIN_LAYER=$LAYER GO_YIELD_EVERY=4" gpuchunk --shape strips --n 32 $G
    check rig-strips-every4 "$(waits g-strips-every4)" "draws=32 waits_after=[4,8,12,16,20,24,28]"

    # (iv) multiview: does not crash, two queries per timestamp. The driver runs the pass's draws once per view.
    rig y-mv-split8 "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case multiview --n 1
    if finished y-mv-split8; then ok rig-multiview-split8-runs "$(log y-mv-split8)"; else bad rig-multiview-split8-runs "$(tail -2 "$RES/y-mv-split8.out" | tr '\n' ' ')"; fi
    check rig-multiview-split8 "$(waits y-mv-split8)" "draws=8 waits_after=[1,2,3,4,5,6,7] | draws=8 waits_after=[1,2,3,4,5,6,7]"
    check rig-multiview-queries "$(awk '/^begin/{n++} n==3 && /timestamp/{printf "%s ", $2}' "$RES/y-mv-split8.trace")" "query=0 query=2 query=4 query=6 query=8 query=10 query=12 "
    rig y-mv-every4 "CHAIN_LAYER=$LAYER GO_YIELD_EVERY=4" yieldtest --case multiview --n 32
    if finished y-mv-every4; then ok rig-multiview-every4-runs "$(log y-mv-every4)"; else bad rig-multiview-every4-runs "$(tail -2 "$RES/y-mv-every4.out" | tr '\n' ' ')"; fi
    check rig-multiview-every4 "$(waits y-mv-every4)" "draws=32 waits_after=[4,8,12,16,20,24,28] | draws=32 waits_after=[4,8,12,16,20,24,28]"

    # (v) a blended pipeline is not split: the opaque draw before it is. The driver tiles a pass that blends (two bins
    # here, with its own yield before each, and a binning run once the pass has nine draws); the waits are in every bin.
    rig y-blended-none "CHAIN_MAP=$LAYER" yieldtest --case blended
    check rig-blended-plain "$(waits y-blended-none)" "yield draws=2 waits_after=[] | yield draws=2 waits_after=[]"
    rig y-blended "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case blended
    check rig-blended "$(waits y-blended)" "binning draws=9 waits_after=[] | yield draws=9 waits_after=[1,2,3,4,5,6,7] | yield draws=9 waits_after=[1,2,3,4,5,6,7]"
    check rig-blended-log "$(log y-blended | grep -o 'split_draws.*')" "split_draws=4 strips=32 unstamped: none uncut: blend=4"

    # a static scissor is made dynamic and set by the layer; other shapes run to the end
    rig y-static-none "CHAIN_MAP=$LAYER" yieldtest --case static
    rig y-static "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case static
    check rig-static-pipelines "$(grep -c 'dynamic_scissor=1' "$RES/y-static-none.trace") of 4 dynamic without the layer, $(grep -c 'dynamic_scissor=1' "$RES/y-static.trace") with" \
        "2 of 4 dynamic without the layer, 4 with"
    check rig-static-split8 "$(waits y-static)" "draws=8 waits_after=[1,2,3,4,5,6,7]"
    # a static-scissor pipeline the layer left alone overwrites the scissor: the layer writes its own again (the pass
    # blends, so the driver runs its three draws three times: binning and two bins)
    for c in clobber clobbersec; do
        rig y-$c-none "CHAIN_MAP=$LAYER" yieldtest --case $c
        rig y-$c "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case $c
        check rig-$c "$(scissors y-$c)" "$(scissors y-$c-none)"
        check rig-$c-first-run "$(scissors y-$c | cut -d';' -f1-3)" "0,0 512x512; 0,256 512x256; 0,0 512x512"
    done
    # forty full-screen draws in one pass, K=8. With the default budget, 32 at this K, four are cut, the pass has 68 draws
    # and the driver does not tile it. With a budget of 64 eight are cut, the pass has 96 draws and the driver tiles it: a
    # binning run and tiled runs, each with the driver's own yield before it.
    rig y-many-none "CHAIN_MAP=$LAYER" yieldtest --case many --n 40 --size 1024x1024
    rig y-many "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case many --n 40 --size 1024x1024
    check rig-strip-budget "$(waits y-many) $(log y-many | grep -o 'split_draws.*')" "draws=68 waits_after=[$(seq -s, 1 31)] split_draws=16 strips=128 unstamped: none uncut: budget=144"
    rig y-many-64 "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8 GO_YIELD_BUDGET=64" yieldtest --case many --n 40 --size 1024x1024
    check rig-strip-budget-64 "$(waits y-many-64 | cut -d'|' -f1,2 | sed 's/ *$//') $(log y-many-64 | grep -o 'split_draws.*')" \
        "binning draws=96 waits_after=[] | yield draws=89 waits_after=[$(seq -s, 1 63)] split_draws=32 strips=256 unstamped: none uncut: budget=128"
    check rig-strip-budget-words "none: $(words y-many-none 2 1) / budget 32: $(words y-many 2 1) / budget 64: $(words y-many-64 2 1)" \
        "none: submissions=1 words=1618 buffers=95 words_per_submission=1618 / budget 32: submissions=1 words=3966 buffers=129 words_per_submission=3966 / budget 64: submissions=1 words=28385 buffers=919 words_per_submission=28385"
    # the price of the default above K=16: forty full-screen draws in one pass at K=32. The default (64) cuts two, the pass
    # has 102 draws and the driver tiles it; with a budget of 32 one is cut, 71 draws, one run.
    rig y-many-k32 "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=32" yieldtest --case many --n 40 --size 1024x1024
    rig y-many-k32-32 "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=32 GO_YIELD_BUDGET=32" yieldtest --case many --n 40 --size 1024x1024
    check rig-strip-budget-k32 "default: $(waits y-many-k32 | cut -d'|' -f1 | sed 's/ *$//') $(log y-many-k32 | grep -o 'split_draws.*') $(words y-many-k32 2 1 | grep -o 'words=[0-9]*') / budget 32: $(waits y-many-k32-32) $(log y-many-k32-32 | grep -o 'split_draws.*') $(words y-many-k32-32 2 1 | grep -o 'words=[0-9]*')" \
        "default: binning draws=102 waits_after=[] split_draws=8 strips=256 unstamped: none uncut: budget=152 words=28559 / budget 32: draws=71 waits_after=[$(seq -s, 1 31)] split_draws=4 strips=128 unstamped: none uncut: budget=156 words=3981"
    # two full-screen draws in one pass (the two eyes), K=32: both cut by default, which is 64 at this K (64 draws, one run),
    # the second refused with a budget of 32
    rig y-eyes-none "CHAIN_MAP=$LAYER" yieldtest --case eyes --size 1024x1024
    rig y-eyes "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=32" yieldtest --case eyes --size 1024x1024
    check rig-eyes-split32 "$(waits y-eyes) $(log y-eyes | grep -o 'split_draws.*')" "draws=64 waits_after=[$(seq -s, 1 63)] split_draws=8 strips=256 unstamped: none uncut: none"
    rig y-eyes-32 "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=32 GO_YIELD_BUDGET=32" yieldtest --case eyes --size 1024x1024
    check rig-eyes-budget32 "$(waits y-eyes-32) $(log y-eyes-32 | grep -o 'split_draws.*')" "draws=33 waits_after=[$(seq -s, 1 31)] split_draws=4 strips=128 unstamped: none uncut: budget=4"
    check rig-eyes-words "none: $(waits y-eyes-none) $(words y-eyes-none 2 1) / budget 32: $(words y-eyes-32 2 1) / budget 64: $(words y-eyes 2 1)" \
        "none: draws=2 waits_after=[] submissions=1 words=876 buffers=20 words_per_submission=876 / budget 32: submissions=1 words=3233 buffers=53 words_per_submission=3233 / budget 64: submissions=1 words=5146 buffers=85 words_per_submission=5146"

    # ---- a live layer (GO_YIELD_LIVE=1). Both values 0: the hooks of split mode are in place, nothing is stamped or cut,
    # no query pool is made, and the command stream of a program that sets its own scissor is the one without the layer.
    # shellcheck disable=SC2086
    rig g-one-live0 "CHAIN_LAYER=$LAYER GO_YIELD_LIVE=1" gpuchunk --shape one $G
    if r=$(python3 -I "$DUMP" same "$RES/g-one-none.ib" "$RES/g-one-live0.ib" 100); then ok rig-live-idle-one "$r"; else bad rig-live-idle-one "$r"; fi
    check rig-live-hooks "live: $(grep -o 'device: .*' "$RES/g-one-live0.out" | sort -u) / split: $(grep -o 'device: .*' "$RES/g-one-split8.out" | sort -u)" \
        "live: device: 138 commands, 27 of them answered by the layer / split: device: 138 commands, 27 of them answered by the layer"
    check rig-live-device-line "$(grep -o 'gpuchunk([0-9]*): device created: .*' "$RES/g-one-live0.out" | sed 's/([0-9]*)//; s/ t=[0-9]*//' | sort -u)" "gpuchunk: device created: active, every=0 split=0 budget=32 live=1"
    # a pipeline with a static scissor is made dynamic and gets its scissor from the layer: the same number of command words
    rig y-static-live0 "CHAIN_LAYER=$LAYER GO_YIELD_LIVE=1" yieldtest --case static
    check rig-live-idle-static "$(words y-static-live0) / $(grep -c 'dynamic_scissor=1' "$RES/y-static-live0.trace") pipelines dynamic / $(grep -c 'timestamp\|resetqueries\|createquerypool type=2' "$RES/y-static-live0.trace") query commands / $(waits y-static-live0)" \
        "$(words y-static-none) / 4 pipelines dynamic / 0 query commands / draws=1 waits_after=[]"
    # values changed while the program draws: submission f+1 is frame f (0 is the program's set-up; a submit of nothing gives none)
    LIVE="$RES/goyield.conf"; LV="GO_YIELD_LIVE=1 GO_YIELD_LIVE_MS=1 GO_YIELD_CONF=$LIVE"; rm -rf "${LIVE:?}"; lone="draws=1 waits_after=[]; "; l8="draws=8 waits_after=[1,2,3,4,5,6,7]; "
    rig y-live-one "CHAIN_LAYER=$LAYER $LV" yieldtest --case one --frames 6 --conf "$LIVE" --at -1=0,0 --at 2=0,8 --at 4=0,0 --at 5=4,0
    check rig-live-sweep-one "$(eachwaits y-live-one 1 2 3 4 5 6)" "$lone$lone$l8$l8$lone$lone"
    check rig-live-lines "$(grep -o 'device created: .*\|changed every.*\|device destroyed.*' "$RES/y-live-one.out" | sed "s/ t=[0-9]*//; s| file $LIVE | file CONF |" | tr '\n' ';')" \
        "device created: active, every=0 split=0 budget=32 live=1 controls: environment (live log), file CONF (every split);changed every=0 split=8 budget=32 from=file submits=4 presents=0 draws=2 stamps=0 queries=0 split_draws=0 strips=0 unstamped: none uncut: none;changed every=0 split=0 budget=32 from=file submits=7 presents=0 draws=4 stamps=14 queries=14 split_draws=2 strips=16 unstamped: none uncut: none;changed every=4 split=0 budget=32 from=file submits=9 presents=0 draws=5 stamps=14 queries=14 split_draws=2 strips=16 unstamped: none uncut: none;device destroyed every=4 split=0 budget=32 submits=11 presents=0 draws=6 stamps=14 queries=14 split_draws=2 strips=16 unstamped: none uncut: none;"
    # the query pool is made when the first recording with a value on begins its render pass, and is reset in such recordings
    # only: frames 2 and 3 (K=8) and 5 (N=4), not frame 4 (both 0)
    check rig-live-pool "pool made after $(awk '/^submit cbs=1/{n++} /createquerypool type=2/{print n; exit}' "$RES/y-live-one.trace") submits, $(grep -c 'createquerypool type=2 count=64' "$RES/y-live-one.trace") pool, $(grep -c 'resetqueries' "$RES/y-live-one.trace") resets" \
        "pool made after 3 submits, 1 pool, 3 resets"
    rig y-live-strips "CHAIN_LAYER=$LAYER $LV" yieldtest --case strips --n 16 --frames 5 --conf "$LIVE" --at -1=0,0 --at 1=4,0 --at 2=1,0 --at 3=0,0
    check rig-live-sweep-strips "$(eachwaits y-live-strips 1 2 3 4 5)" "draws=16 waits_after=[]; draws=16 waits_after=[4,8,12]; draws=16 waits_after=[$(seq -s, 1 15)]; draws=16 waits_after=[]; draws=16 waits_after=[]; "
    # a frame recorded before the change and submitted after it keeps the values it began with
    rig y-live-late "CHAIN_LAYER=$LAYER $LV" yieldtest --case one --conf "$LIVE" --at -1=0,0 --at 2=0,8 --late
    check rig-live-late "$(eachwaits y-live-late 1 2 3 4)" "$lone$lone$lone$l8"
    # a pipeline created while K was 0 (its static scissor made dynamic then) is cut once K is 8
    rig y-live-static "CHAIN_LAYER=$LAYER $LV" yieldtest --case static --conf "$LIVE" --at -1=0,0 --at 2=0,8
    check rig-live-static "$(eachwaits y-live-static 1 2 3 4)" "$lone$lone$l8$l8"
    # command buffers freed after every frame: the second frame's starts with the size the first one asked for
    rig y-fresh "CHAIN_LAYER=$LAYER GO_YIELD_EVERY=1" yieldtest --case strips --n 100 --frames 3
    check rig-grow-fresh "$(grep 'createquerypool type=2' "$RES/y-fresh.trace" | awk '{printf "%s ", $3}') $(log y-fresh | grep -o 'stamps=[0-9]*') $(log y-fresh | grep -o 'unstamped.*uncut')" \
        "count=64 count=256  stamps=262 unstamped: exhausted=35 uncut"
    # Vulkan torn down from an exit handler registered before the layer was loaded (bionic aborts on a destroyed lock)
    rig y-exit-off "CHAIN_LAYER=$LAYER" yieldtest --case one --atexit
    rig y-exit-split8 "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case one --atexit
    if finished y-exit-off && finished y-exit-split8; then ok rig-exit-handler "controls off and K=8: teardown from an exit handler ran to the end"
    else bad rig-exit-handler "$(tail -2 "$RES/y-exit-off.out" "$RES/y-exit-split8.out" | tr '\n' ' ')"; fi
    rig y-secondary "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8 GO_YIELD_EVERY=1" yieldtest --case secondary
    check rig-secondary "$(waits y-secondary) $(log y-secondary | grep -o 'unstamped.*')" "draws=1 waits_after=[] unstamped: secondary=4 uncut: secondary=4"
    check rig-secondary-scissor "$(grep -B1 -m1 'draw vertices' "$RES/y-secondary.trace" | head -1 | tr -s ' ')" " scissor 0,0 512x512"
    rig y-mixed "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case mixed
    check rig-mixed "$(waits y-mixed)" "draws=32 waits_after=[$(seq -s, 1 31)]"
    rig y-query "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case query
    check rig-query "$(waits y-query) $(log y-query | grep -o 'uncut.*')" "draws=1 waits_after=[] uncut: query=4"
    rig y-twopass "CHAIN_LAYER=$LAYER GO_YIELD_EVERY=4" yieldtest --case twopass --n 16
    check rig-twopass "$(waits y-twopass)" "draws=16 waits_after=[4,8,12] | draws=16 waits_after=[4,8,12]"
    rig y-indexed "CHAIN_LAYER=$LAYER GO_YIELD_EVERY=4" yieldtest --case indexed --n 16
    check rig-indexed "$(waits y-indexed)" "draws=16 waits_after=[4,8,12]"
    rig y-reuse "CHAIN_LAYER=$LAYER GO_YIELD_EVERY=1" yieldtest --case reuse --n 100 --frames 3
    check rig-reuse-grow "$(grep 'createquerypool type=2' "$RES/y-reuse.trace" | awk '{printf "%s ", $3}') $(log y-reuse | grep -o 'stamps=[0-9]*') $(log y-reuse | grep -o 'unstamped.*uncut')" \
        "count=64 count=256  stamps=262 unstamped: exhausted=35 uncut"

    # The same code as a driver module in front of the real one (vulkan.goyield.so), with no layer in the chain. The
    # stand-in loader overwrites the first word of the driver's objects after the wrapper has seen them, as Android's does.
    HALW="VKSHIM_HAL=vulkan.goyield.so GO_YIELD_NEXT_HAL=vulkan.msm8996.so"
    # shellcheck disable=SC2086
    rig h-one-none "CHAIN_MAP=vulkan.goyield.so" gpuchunk --shape one $G
    # shellcheck disable=SC2086
    rig h-one-off "$HALW" gpuchunk --shape one $G
    if r=$(python3 -I "$DUMP" same "$RES/h-one-none.ib" "$RES/h-one-off.ib" 100); then ok rig-hal-passthrough "$r"; else bad rig-hal-passthrough "$r"; fi
    # shellcheck disable=SC2086
    rig h-one-split8 "$HALW GO_YIELD_SPLIT=8" gpuchunk --shape one $G
    check rig-hal-one-split8 "$(waits h-one-split8)" "draws=8 waits_after=[1,2,3,4,5,6,7]"
    # shellcheck disable=SC2086
    rig h-strips-every4 "$HALW GO_YIELD_EVERY=4" gpuchunk --shape strips --n 32 $G
    check rig-hal-strips-every4 "$(waits h-strips-every4)" "draws=32 waits_after=[4,8,12,16,20,24,28]"
    rig h-mv "$HALW GO_YIELD_SPLIT=8" yieldtest --case multiview --n 1
    check rig-hal-multiview "$(waits h-mv) $(log h-mv | grep -o 'stamps=[0-9]* queries=[0-9]*')" "draws=8 waits_after=[1,2,3,4,5,6,7] | draws=8 waits_after=[1,2,3,4,5,6,7] stamps=28 queries=56"
    rig h-blended "$HALW GO_YIELD_SPLIT=8" yieldtest --case blended
    check rig-hal-blended "$(log h-blended | grep -o 'split_draws.*')" "split_draws=4 strips=32 unstamped: none uncut: blend=4"
    # shellcheck disable=SC2086
    rig h-proc-other "$HALW GO_YIELD_SPLIT=8 GO_YIELD_PROC=org.chromium.chrome" gpuchunk --shape one $G
    check rig-hal-proc-other "$(waits h-proc-other) / $(grep -o 'device created: [a-z]* (process filter' "$RES/h-proc-other.out" | sort -u)" "draws=1 waits_after=[] / device created: inactive (process filter"
    rig h-clobber "$HALW GO_YIELD_SPLIT=8" yieldtest --case clobber
    check rig-hal-clobber "$(scissors h-clobber)" "$(scissors y-clobber-none)"
    rig h-exit-off "$HALW" yieldtest --case one --atexit
    rig h-exit-split8 "$HALW GO_YIELD_SPLIT=8" yieldtest --case one --atexit
    if finished h-exit-off && finished h-exit-split8; then ok rig-hal-exit-handler "controls off and K=8: teardown from an exit handler ran to the end"
    else bad rig-hal-exit-handler "$(tail -2 "$RES/h-exit-off.out" "$RES/h-exit-split8.out" | tr '\n' ' ')"; fi
    rig h-reuse "$HALW GO_YIELD_EVERY=1" yieldtest --case reuse --n 100 --frames 3
    check rig-hal-reuse "$(log h-reuse | grep -o 'stamps=[0-9]*') $(log h-reuse | grep -o 'unstamped.*uncut')" "stamps=262 unstamped: exhausted=35 uncut"
    # shellcheck disable=SC2086
    rig h-one-live0 "$HALW GO_YIELD_LIVE=1" gpuchunk --shape one $G
    if r=$(python3 -I "$DUMP" same "$RES/h-one-none.ib" "$RES/h-one-live0.ib" 100); then ok rig-hal-live-idle "$r"; else bad rig-hal-live-idle "$r"; fi
    rig h-live "$HALW $LV" yieldtest --case one --conf "$LIVE" --at -1=0,0 --at 2=0,8
    check rig-hal-live "$(eachwaits h-live 1 2 3 4) $(grep -c 'changed every=0 split=8 budget=32 from=file t=[0-9]* submits=4 ' "$RES/h-live.out") change" "$lone$lone$l8$l8 1 change"

    # ---- the three control sources on the Android build. A stand-in for Android's properties is preloaded
    # (test/propshim.c: debug.go.yield.<key> from the file $PROPS, every call written to the output) and qemu writes
    # the system calls to NAME.sys. Under qemu the path of the control file is the machine's own, so GO_YIELD_CONF
    # names it, except where a copy of the rig's root holds /data/local/tmp/goyield.conf.
    if [[ -f "$O/rig/shim/libpropshim.so" ]]; then
    PROPS="$RES/props.txt"; FIXED=/data/local/tmp/goyield.conf
    prig() {   # prig NAME "ENV=..." program args... ; as rig without GO_YIELD_LOG; the root is $ROOT2 when that is set
        local name=$1 vars=$2 prog=$3; shift 3
        rm -f "${RES:?}/${name:?}.ib" "${RES:?}/${name:?}.trace" "${RES:?}/${name:?}.sys"
        # shellcheck disable=SC2086
        env $vars CHAIN_TRACE="$RES/$name.trace" timeout 600 qemu-aarch64 -strace -D "$RES/$name.sys" -L "${ROOT2:-$ROOT}" \
            -E "LD_LIBRARY_PATH=$O/rig/lib:$O/rig/shim:$BLOB" -E LD_PRELOAD=libfakekgsl.so:libpropshim.so -E "FAKE_KGSL_LOG=$RES/$name.klog" \
            -E "FAKE_KGSL_DUMP=$RES/$name.ib" -E "PROPSHIM_FILE=$PROPS" "$O/rig/$prog" "$@" > "$RES/$name.out" 2>&1
    }
    gets() { local k out=""; for k in every split budget live log proc notproc; do out+="$k=$(grep -a -c "get debug.go.yield.$k " "$RES/$1.out") "; done; echo "${out% }"; }   # property reads per control
    opens() { grep -a -F "$2\"" "$RES/$1.sys" | grep -a -c 'O_RDONLY'; }                      # the layer's opens of the file $2
    failed() { grep -a -F "$2\"" "$RES/$1.sys" | grep -a 'O_RDONLY' | grep -a -c 'No such file'; }
    pcreated() { grep -a -o 'device created: .*' "$RES/$1.out" | head -1 | sed "s/ t=[0-9]*//; s| file $LIVE | file CONF |; s/^device created: //"; }
    changes() { grep -a -o ': changed every=[0-9]* split=[0-9]* budget=[0-9]* from=[a-z+]*' "$RES/$1.out" | sed 's/: changed //' | tr '\n' ';'; }
    # Every control unset, no file: the command stream is the one without the layer, and creating a device costs one
    # open that fails and one property read for each of every, split, budget, live and log (gpuchunk creates its device
    # in two processes).
    rm -rf "${LIVE:?}"; : > "$PROPS"; : > "$RES/rig-conf.txt"
    # These three runs are compared over their first 100 submissions. Under qemu's system call trace the 0.4 s of $G
    # gave about 125 on an idle machine and 85 on a busy one, so they run for 2 s.
    GP="--seconds 2 --fps 0 --iters 4"
    # The run it is compared with has no layer in the chain and is made the same way, stand-in and system call trace
    # included, with the layer's file mapped and unused (CHAIN_MAP) so that the driver's addresses are the same.
    # shellcheck disable=SC2086
    prig p-one-map "CHAIN_MAP=$LAYER" gpuchunk --shape one $GP
    # shellcheck disable=SC2086
    prig p-one-off "CHAIN_LAYER=$LAYER" gpuchunk --shape one $GP
    if r=$(python3 -I "$DUMP" same "$RES/p-one-map.ib" "$RES/p-one-off.ib" 100); then ok rig-conf-passthrough "$r"; else bad rig-conf-passthrough "$r"; fi
    check rig-conf-passthrough-cost "$(grep -a -c 'device created: inactive (controls off)$' "$RES/p-one-off.out") devices: $(opens p-one-off $FIXED) opens of $FIXED, $(failed p-one-off $FIXED) of them found no file, $(grep -a -c 'goyield' "$RES/p-one-off.sys") system calls name the file; property reads $(gets p-one-off)" \
        "2 devices: 2 opens of $FIXED, 2 of them found no file, 2 system calls name the file; property reads every=2 split=2 budget=2 live=2 log=2 proc=0 notproc=0"
    # a file that turns nothing on: the same stream, and the line says what the file gave
    printf 'log=1 budget=64\n' > "$LIVE"
    # shellcheck disable=SC2086
    prig p-one-logonly "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE" gpuchunk --shape one $GP
    if r=$(python3 -I "$DUMP" same "$RES/p-one-map.ib" "$RES/p-one-logonly.ib" 100); then ok rig-conf-passthrough-file "$r"; else bad rig-conf-passthrough-file "$r"; fi
    check rig-conf-passthrough-file-line "$(pcreated p-one-logonly) / property reads $(gets p-one-logonly)" "inactive (controls off) controls: file CONF (budget log) / property reads every=2 split=2 budget=0 live=2 log=0 proc=0 notproc=0"
    # The fixed path: a copy of the rig's root with /data/local/tmp/goyield.conf in it, no variable set. Then
    # GO_YIELD_CONF names another file: that one is read and the fixed one is not opened.
    ROOT2="$RES/root-conf"; rm -rf "${ROOT2:?}"; cp -a "$ROOT" "$ROOT2"; mkdir -p "$ROOT2/data/local/tmp"; printf 'every=0 split=8 log=1\n' > "$ROOT2$FIXED"; chmod 644 "$ROOT2$FIXED"
    prig p-fixed "CHAIN_LAYER=$LAYER" yieldtest --case one
    printf 'split=16 log=1\n' > "$LIVE"
    prig p-fixed-named "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE" yieldtest --case one
    unset ROOT2
    check rig-conf-fixed-path "$(pcreated p-fixed) / $(waits p-fixed) / $(opens p-fixed $FIXED) open" "active, every=0 split=8 budget=32 live=0 controls: file $FIXED (every split log) / draws=8 waits_after=[1,2,3,4,5,6,7] / 1 open"
    check rig-conf-named-path "$(pcreated p-fixed-named) / $(opens p-fixed-named $FIXED) opens of $FIXED, $(opens p-fixed-named "$LIVE") of the named file" \
        "active, every=0 split=16 budget=32 live=0 controls: file CONF (split log) / 0 opens of $FIXED, 1 of the named file"
    # For each control the file wins over the property, and a control the file gives is not asked of the properties.
    # The properties set all seven; the file sets one at a time.
    printf 'every=4 split=8 budget=64 live=1 log=1 proc=yieldtest notproc=nosuch\n' > "$PROPS"
    got=""; wrong=""
    for v in "" every=2 split=16 budget=16 live=0 log=0 proc=other notproc=yieldtest; do
        rm -rf "${LIVE:?}"; [[ -z "$v" ]] || printf '%s\n' "$v" > "$LIVE"
        prig p-prec "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE" yieldtest --case one
        { echo "== file over property: ${v:-no file}"; grep -a 'GoYield\|propshim' "$RES/p-prec.out"; } >> "$RES/rig-conf.txt"
        got+="[${v:-no file}] $(pcreated p-prec | sed 's/ (process filter[^)]*)//'), $(grep -a -c 'device destroyed' "$RES/p-prec.out") destroyed"$'\n'
        k=${v%%=*}; g=" $(gets p-prec) "
        [[ -z "$k" || "$g" == *" $k=0 "* ]] || wrong+=" [$v: the property was read all the same:$g]"
        [[ $(grep -o '=0 ' <<< "$g" | wc -l) == $([[ -z "$k" ]] && echo 0 || echo 1) ]] || wrong+=" [$v: property reads$g]"
        finished p-prec || wrong+=" [$v: did not finish]"
    done
    want="[no file] active, every=4 split=8 budget=64 live=1, 1 destroyed
[every=2] active, every=2 split=8 budget=64 live=1 controls: file CONF (every), property (split budget live log proc notproc), 1 destroyed
[split=16] active, every=4 split=16 budget=64 live=1 controls: file CONF (split), property (every budget live log proc notproc), 1 destroyed
[budget=16] active, every=4 split=8 budget=16 live=1 controls: file CONF (budget), property (every split live log proc notproc), 1 destroyed
[live=0] active, every=4 split=8 budget=64 live=0 controls: file CONF (live), property (every split budget log proc notproc), 1 destroyed
[log=0] active, every=4 split=8 budget=64 live=1 controls: file CONF (log), property (every split budget live proc notproc), 0 destroyed
[proc=other] inactive, every=4 split=8 live=1 were asked for controls: file CONF (proc), property (every split budget live log notproc), 1 destroyed
[notproc=yieldtest] inactive, every=4 split=8 live=1 were asked for controls: file CONF (notproc), property (every split budget live log proc), 1 destroyed
"
    if [[ "$got" == "$want" && -z "$wrong" ]]; then ok rig-conf-over-property "each of the 7 controls set by a property and by the file: the file wins, that property is not read, the properties give the other six, the line names both"
    else bad rig-conf-over-property "$wrong$(diff <(echo "$want") <(echo "$got") | grep '^[<>]' | tr '\n' ' ')"; fi
    # all three at once, a different control from each
    printf 'split=16 proc=yieldtest\n' > "$LIVE"
    prig p-three "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE GO_YIELD_EVERY=1" yieldtest --case one
    check rig-conf-three-sources "$(pcreated p-three) / property reads $(gets p-three | sed 's/=[1-9][0-9]*/=n/g')" \
        "active, every=1 split=16 budget=64 live=1 controls: environment (every), file CONF (split proc), property (budget live log notproc) / property reads every=0 split=0 budget=n live=n log=n proc=0 notproc=n"
    # a file that does not parse, a symbolic link to one that does, a file with its keys on two lines and a pipe that
    # holds a good line are ignored whole: the properties rule, and the line is still in the pipe afterwards. Each
    # device is live here (the properties say so) and names its file once, not at every reading.
    printf 'split=16 log=0 every=x\n' > "$LIVE"
    prig p-broken "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE" yieldtest --case one
    rm -rf "${LIVE:?}" "${LIVE:?}.target"; printf 'split=16 log=0\n' > "$LIVE.target"; ln -s "$LIVE.target" "$LIVE"
    prig p-symlink "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE" yieldtest --case one
    rm -f "${LIVE:?}" "${LIVE:?}.target"; printf 'split=16\nlog=0\n' > "$LIVE"
    prig p-twolines "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE" yieldtest --case one
    rm -f "${LIVE:?}"; mkfifo "$LIVE"; exec 9<> "$LIVE"; printf 'split=16 log=0\n' >&9
    prig p-pipe "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE" yieldtest --case one
    left=""; IFS= read -r -t 2 left <&9; exec 9>&-; rm -f "${LIVE:?}"
    check rig-conf-broken "$(grep -a -o 'ignored: .*' "$RES/p-broken.out" | tr '\n' ';') $(pcreated p-broken) / link: $(grep -a -o 'ignored: .*' "$RES/p-symlink.out" | tr '\n' ';') $(pcreated p-symlink) / two lines: $(grep -a -o 'ignored: .*' "$RES/p-twolines.out" | tr '\n' ';') $(pcreated p-twolines) / pipe: $(grep -a -o 'ignored: .*' "$RES/p-pipe.out" | tr '\n' ';') $(pcreated p-pipe), left in the pipe: $left" \
        "ignored: the value of every is not a decimal number; active, every=4 split=8 budget=64 live=1 / link: ignored: it is a symbolic link; active, every=4 split=8 budget=64 live=1 / two lines: ignored: it holds key=value on more than one line; active, every=4 split=8 budget=64 live=1 / pipe: ignored: it is not a plain file; active, every=4 split=8 budget=64 live=1, left in the pipe: split=16 log=0"
    # What creating a device and one reading cost. Here the file gives every and split, the environment live and log,
    # the properties the budget and proc. Creation: one open, one property read each for budget, proc and notproc.
    # Each later reading: one open and one property read (the budget). The interval is the default; the two rewrites
    # are read 600 ms after they were made.
    printf 'budget=48 proc=yieldtest\n' > "$PROPS"
    prig p-counts "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE GO_YIELD_LIVE=1 GO_YIELD_LOG=1" yieldtest --case one --frames 3 --conf "$LIVE" --settle-ms 600 --at -1=0,8 --at 1=0,16 --at 2=4,0
    n=$(opens p-counts "$LIVE"); p=$((n-1)); before=$(sed '/device created/q' "$RES/p-counts.out" | grep -a -c 'propshim')
    check rig-conf-counts "at creation $before property reads; in all $(gets p-counts | sed "s/budget=$((p+1)) /budget=1+readings /"); $(changes p-counts)" \
        "at creation 3 property reads; in all every=0 split=0 budget=1+readings live=0 log=0 proc=1 notproc=1; every=0 split=16 budget=48 from=file+property;every=4 split=0 budget=48 from=file+property;"
    if [[ $p -ge 2 ]]; then ok rig-conf-counts-readings "$n opens of the file: 1 at creation and 1 in each of $p readings, each reading with 1 property read"; else bad rig-conf-counts-readings "$n opens of the file"; fi
    # A live sweep steered by the properties alone: no file. The stand-in's file is rewritten as the control file is elsewhere.
    rm -rf "${LIVE:?}"
    prig p-live-prop "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE GO_YIELD_LIVE_MS=1" yieldtest --case one --frames 6 --conf "$PROPS" --at -1=every=0,split=0,live=1,log=1 --at 2=0,8 --at 4=0,0 --at 5=4,0
    check rig-live-property-sweep "$(eachwaits p-live-prop 1 2 3 4 5 6)/ $(pcreated p-live-prop) / $(changes p-live-prop)" \
        "$lone$lone$l8$l8$lone$lone/ active, every=0 split=0 budget=32 live=1 / every=0 split=8 budget=32 from=property;every=0 split=0 budget=32 from=property;every=4 split=0 budget=32 from=property;"
    # Both written, as the README tells the operator to: the properties say K=16 throughout, the file steers. Frames 0-1
    # the file's 0/0, 2-3 its K=8, 4 the same after the file was removed (not the properties' 16; one line says that the
    # file is gone and what the device keeps), 5 a file that gives only the budget: every and split are the properties'
    # again.
    printf 'every=0 split=16 live=1 log=1\n' > "$PROPS"
    prig p-live-both "CHAIN_LAYER=$LAYER GO_YIELD_CONF=$LIVE GO_YIELD_LIVE_MS=1" yieldtest --case one --frames 6 --conf "$LIVE" --at -1=0,0 --at 2=0,8 --at 4=@rm --at 5=budget=64
    check rig-live-file-over-property "$(eachwaits p-live-both 1 2 3 4 5 6)/ $(pcreated p-live-both) / $(changes p-live-both) / $(grep -a -o 'control file .*' "$RES/p-live-both.out" | sed "s|control file $LIVE |control file CONF |" | tr '\n' ';')" \
        "$lone$lone$l8$l8${l8}draws=16 waits_after=[$(seq -s, 1 15)]; / active, every=0 split=0 budget=32 live=1 controls: file CONF (every split), property (live log) / every=0 split=8 budget=32 from=file;every=0 split=16 budget=64 from=file+property; / control file CONF ignored: it is not there any more; this device keeps every=0 split=8 budget=32;"
    for n in p-fixed p-fixed-named p-three p-broken p-symlink p-twolines p-pipe p-counts p-live-prop p-live-both; do
        finished $n || bad "rig-finished $n" "$(tail -2 "$RES/$n.out" | tr '\n' ' ')"
    done
    else echo "SKIP rig-conf-*: out/rig/shim/libpropshim.so was not built"; fi

    # ---- yieldtest --all and --layer: the stand-in loader finds the layer (CHAIN_FIND) and loads it when the program names it
    rig a-none "" yieldtest --all; rc0=$?
    rig a-layer "CHAIN_FIND=$LAYER GO_YIELD_SPLIT=8" yieldtest --all --layer --verbose; rc1=$?
    rig a-missing "" yieldtest --all --layer; rc2=$?
    col() { grep -o '^case=[a-z0-9]* hash=[0-9a-f-]*' "$RES/$1.out" | tr '\n' ' '; }
    wrong=""
    [[ $rc0 == 0 && $(grep -c '^case=[a-z0-9]* hash=[0-9a-f]\{8\} ok$' "$RES/a-none.out") == 17 ]] || wrong+=" [no layer: exit status $rc0, $(grep -c ' ok$' "$RES/a-none.out") of 17 ok]"
    [[ $rc1 == 0 && $(grep -c '^case=[a-z0-9]* hash=[0-9a-f]\{8\} every=0 split=8 budget=32 submits=.* ok$' "$RES/a-layer.out") == 17 ]] || wrong+=" [--layer: exit status $rc1, $(grep -c '^case=.* ok$' "$RES/a-layer.out") of 17 ok]"
    [[ "$(col a-none)" == "$(col a-layer)" ]] || wrong+=" [hashes differ]"
    [[ $(grep -c "loaded layer VK_LAYER_GOREVIVAL_yield at the application's request" "$RES/a-layer.out") == 17 ]] || wrong+=" [the loader did not load the layer by name in every case]"
    [[ $(grep -c 'device created: active, every=0 split=8 budget=32 live=0' "$RES/a-layer.out") == 17 ]] || wrong+=" [the layer was not active in every case]"
    if [[ -z "$wrong" ]]; then ok rig-all "17 cases without the layer and 17 with --layer at K=8: every line ok, the layer loaded by name and active, its counters on each line"; else bad rig-all "$wrong"; fi
    check rig-all-one-line "$(grep '^case=many40 ' "$RES/a-layer.out" | sed 's/hash=[0-9a-f]*/hash=?/')" \
        "case=many40 hash=? every=0 split=8 budget=32 submits=6 presents=0 draws=160 stamps=124 queries=124 split_draws=16 strips=128 unstamped: none uncut: budget=144 ok"
    check rig-all-no-layer "exit status $rc2, $(grep -c '^case=[a-z0-9]* hash=-------- FAILED the loader does not list VK_LAYER_GOREVIVAL_yield' "$RES/a-missing.out") lines FAILED" "exit status 1, 17 lines FAILED"
    for n in y-static y-secondary y-mixed y-query y-twopass y-indexed y-reuse y-blended y-clobber y-clobbersec y-many y-many-64 y-many-k32 y-many-k32-32 y-eyes y-eyes-32 y-fresh h-mv h-blended h-reuse h-clobber \
             y-static-live0 y-live-one y-live-strips y-live-late y-live-static h-live; do
        finished $n || bad "rig-finished $n" "$(tail -2 "$RES/$n.out" | tr '\n' ' ')"
    done
fi

# What the Android libraries export: the names the loader looks up and nothing else (the C++ library is linked in
# statically and must not show), for arm64-v8a and, when it was built, armeabi-v7a.
if command -v readelf > /dev/null; then
    exports() { readelf --dyn-syms -W "$1" | awk '$7 != "UND" && ($5 == "GLOBAL" || $5 == "WEAK") {print $8}' | sort | tr '\n' ' '; }
    names="vkEnumerateDeviceExtensionProperties vkEnumerateDeviceLayerProperties vkEnumerateInstanceExtensionProperties vkEnumerateInstanceLayerProperties vkGetDeviceProcAddr vkGetInstanceProcAddr vkNegotiateLoaderLayerInterfaceVersion "
    for abi in "android ELF64 AArch64" "android32 ELF32 ARM"; do
        # shellcheck disable=SC2086
        set -- $abi
        [[ -f "$O/$1/libVkLayer_GOREVIVAL_yield.so" ]] || continue
        for f in libVkLayer_GOREVIVAL_yield.so vulkan.goyield.so; do
            head=$(readelf -h "$O/$1/$f")
            want=$names; [[ $f == vulkan.goyield.so ]] && want="HMI "
            if grep -q "Class: *$2" <<< "$head" && grep -q "Machine: *$3" <<< "$head" && [[ "$(exports "$O/$1/$f")" == "$want" ]]; then
                ok "build-$1 $f" "$2 $3, exports: $want"
            else bad "build-$1 $f" "$(grep -o 'Class:.*\|Machine:.*' <<< "$head" | tr -s ' ' | tr '\n' ' ') exports: $(exports "$O/$1/$f" | cut -c1-300)"; fi
        done
    done
    # The test program for the headset: an arm64 position-independent executable for Android's own linker that asks for
    # Android's Vulkan loader and the C library and for nothing a shell on the headset does not have (no libc++_shared).
    if [[ -f "$O/android/yieldtest" ]]; then
        y="$O/android/yieldtest"; head=$(readelf -h "$y"); dyn=$(readelf -d "$y")
        needed=$(grep -o 'Shared library: \[[^]]*' <<< "$dyn" | sed 's/.*\[//' | sort | tr '\n' ' ')
        kind="$(grep -o 'Class: *[A-Z0-9]*' <<< "$head" | tr -s ' ') $(grep -o 'Machine: *[A-Za-z0-9]*' <<< "$head" | tr -s ' ') $(grep -o 'Type: *[A-Z]*' <<< "$head" | tr -s ' ') $(grep -o 'FLAGS_1.*' <<< "$dyn" | grep -o 'PIE') $(readelf -l "$y" | grep -o 'interpreter: [^]]*')"
        check "build-android yieldtest" "$kind, needs: $needed" "Class: ELF64 Machine: AArch64 Type: DYN PIE interpreter: /system/bin/linker64, needs: libc.so libdl.so libm.so libvulkan.so "
    fi
fi
# The helper package, when build.sh made it: what it holds (unzip), that its signature verifies and by which key
# (apksigner), what the package manager will read from it (aapt2) and that its libraries can be mapped from the APK
# (zipalign). The three tools come from BUILD_TOOLS, as in build.sh.
APK="$O/android/yield-layer-helper.apk"
if [[ -f "$APK" ]]; then
    BT="${BUILD_TOOLS:-}"; L32=""; [[ -f "$O/android32/libVkLayer_GOREVIVAL_yield.so" ]] && L32=1
    if command -v unzip > /dev/null; then
        list=$(unzip -lv "$APK" | awk '$NF ~ /^lib\// {print $NF " " $2}' | sort | tr '\n' ';')
        want="lib/arm64-v8a/libVkLayer_GOREVIVAL_yield.so Stored;${L32:+lib/armeabi-v7a/libVkLayer_GOREVIVAL_yield.so Stored;}"
        same="arm64-v8a is the built library"; unzip -p "$APK" lib/arm64-v8a/libVkLayer_GOREVIVAL_yield.so | cmp -s - "$O/android/libVkLayer_GOREVIVAL_yield.so" || same="arm64-v8a is NOT the built library"
        if [[ -n "$L32" ]]; then unzip -p "$APK" lib/armeabi-v7a/libVkLayer_GOREVIVAL_yield.so | cmp -s - "$O/android32/libVkLayer_GOREVIVAL_yield.so" && same+=", armeabi-v7a too" || same+=", armeabi-v7a is NOT"; fi
        check build-apk-contents "$list $(unzip -l "$APK" | grep -c '\.dex$') dex files, $(unzip -l "$APK" | grep -c 'AndroidManifest.xml$') manifest; $same" "$want 0 dex files, 1 manifest; arm64-v8a is the built library${L32:+, armeabi-v7a too}"
    else echo "SKIP build-apk-contents: unzip is not here"; fi
    if [[ -n "$BT" && -x "$BT/apksigner" ]]; then
        if v=$("$BT/apksigner" verify --print-certs "$APK" 2>&1); then
            check build-apk-signature "verifies; $(grep -c 'certificate DN' <<< "$v") signer: $(grep -o 'certificate DN: .*' <<< "$v" | sed 's/certificate DN: //')" "verifies; 1 signer: CN=Yield layer helper throwaway build key"
        else bad build-apk-signature "$(tail -2 <<< "$v" | tr '\n' ' ')"; fi
    else echo "SKIP build-apk-signature: BUILD_TOOLS does not name a directory with apksigner"; fi
    if [[ -n "$BT" && -x "$BT/aapt2" ]]; then
        b=$("$BT/aapt2" dump badging "$APK" 2>&1); x=$("$BT/aapt2" dump xmltree --file AndroidManifest.xml "$APK" 2>&1)
        # The attributes are read from the manifest tree, not from the badging lines: aapt2 2.19 (build-tools 34.0.0)
        # prints the minimum SDK as sdkVersion:'28' there and aapt2 2.20 (37.0.0) as minSdkVersion:'28'.
        attr() { grep -o ":$1([0-9a-fx]*)=[a-z0-9]*" <<< "$x" | sed 's/([0-9a-fx]*)//; s/^://' | head -1; }
        check build-apk-badging "$(grep -o "^package: name='[^']*'" <<< "$b") $(grep -o "^native-code: .*" <<< "$b")$(grep -o "^alt-native-code: .*" <<< "$b" | sed 's/^/ /') $(attr hasCode) $(attr extractNativeLibs) $(attr multiArch) $(attr minSdkVersion)" \
            "package: name='org.gorevival.yieldlayer' native-code: 'arm64-v8a'${L32:+ alt-native-code: 'armeabi-v7a'} hasCode=false extractNativeLibs=true multiArch=true minSdkVersion=28"
    else echo "SKIP build-apk-badging: BUILD_TOOLS does not name a directory with aapt2"; fi
    if [[ -n "$BT" && -x "$BT/zipalign" ]]; then
        if z=$("$BT/zipalign" -c -v -p 4 "$APK" 2>&1); then ok build-apk-aligned "$(grep -c 'lib/.*\.so (OK)' <<< "$z") libraries stored on a page boundary"; else bad build-apk-aligned "$(grep -v '(OK' <<< "$z" | tail -3 | tr '\n' ' ')"; fi
    else echo "SKIP build-apk-aligned: BUILD_TOOLS does not name a directory with zipalign"; fi
fi
# The build script itself, with stand-ins: each compiler and SDK tool here is a script that writes its output file and
# does nothing else, so the run needs no NDK and no SDK and takes two key generations. What is checked is what
# build.sh leaves in its output directory.
if command -v keytool > /dev/null && command -v zip > /dev/null && command -v unzip > /dev/null; then
    B="$RES/buildsh"; rm -rf "${B:?}"; TCB="$B/ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"; mkdir -p "$TCB" "$B/bt"; : > "$B/android.jar"
    # a compiler: writes the file named after -o
    printf '%s\n' '#!/bin/sh' 'while [ $# -gt 1 ]; do [ "$1" = -o ] && { echo "stand-in output of $0" > "$2"; exit 0; }; shift; done; exit 1' > "$TCB/aarch64-linux-android28-clang++"
    cp "$TCB/aarch64-linux-android28-clang++" "$TCB/armv7a-linux-androideabi28-clang++"
    printf '%s\n' '#!/bin/sh' 'exit 0' > "$B/bt/aapt2"                         # makes no file: zip then makes the archive
    printf '%s\n' '#!/bin/sh' 'cp "$4" "$5"' > "$B/bt/zipalign"                 # zipalign -f -p 4 IN OUT
    # apksigner sign ... --out OUT IN copies; apksigner verify FILE ends with the status in STUB_VERIFY
    printf '%s\n' '#!/bin/sh' 'if [ "$1" = verify ]; then exit "${STUB_VERIFY:-0}"; fi' 'while [ $# -gt 2 ]; do [ "$1" = --out ] && out=$2; shift; done; cp "$2" "$out"' > "$B/bt/apksigner"
    chmod 755 "$TCB"/* "$B/bt"/*
    buildsh() {   # buildsh OUTDIR [VAR=value] ; the NDK here has no 32-bit libraries
        env -u HOST -u RIG_OUT -u API -u NEXT_HAL -u NEXT_HAL32 -u CXX ANDROID_NDK_HOME="$B/ndk" BUILD_TOOLS="$B/bt" ANDROID_JAR="$B/android.jar" HELPER_APK=1 OUT="$1" ${2:+"$2"} \
            bash "$T/../build.sh" > "$1.log" 2>&1
    }
    # An output directory that holds an armeabi-v7a library of an earlier build, and an NDK without 32-bit libraries:
    # the directory is gone afterwards and the helper package holds the arm64 library alone.
    mkdir -p "$B/stale/android32"; echo "a library of an earlier build" > "$B/stale/android32/libVkLayer_GOREVIVAL_yield.so"
    buildsh "$B/stale"; rc=$?
    check build-script-stale-32bit "build status $rc, $(grep -c '^android32 not built' "$B/stale.log") message, $(find "$B/stale/android32" -type f 2> /dev/null | wc -l) files left in android32, package: $(unzip -l "$B/stale/android/yield-layer-helper.apk" 2> /dev/null | awk '$NF ~ /^lib\// {print $NF}' | sort | tr '\n' ' ')" \
        "build status 0, 1 message, 0 files left in android32, package: lib/arm64-v8a/libVkLayer_GOREVIVAL_yield.so "
    # The signing key of a build does not outlive it. After a build that worked: no key, no work directory. After a
    # build whose signature did not verify: the same, and no package either.
    left() { echo "$(find "$1" -name '*.keystore' | wc -l) keys, $(find "$1" -name helper-work | wc -l) work directories, $(find "$1" -name '*.apk' | wc -l) packages"; }
    r="built: $(left "$B/stale")"
    mkdir -p "$B/unverified/android"; echo "a package of an earlier build" > "$B/unverified/android/yield-layer-helper.apk"
    buildsh "$B/unverified" STUB_VERIFY=1; rc=$?
    check build-script-key-removed "$r / signature not verified: build status $rc, $(left "$B/unverified")" "built: 0 keys, 0 work directories, 1 packages / signature not verified: build status 1, 0 keys, 0 work directories, 0 packages"
else echo "SKIP build-script-*: keytool, zip or unzip is not here"; fi
echo "$pass passed, $fail failed; details in $RES"
exit $((fail > 0))
