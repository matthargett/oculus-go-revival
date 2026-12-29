#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Run what ../build.sh built and print one PASS or FAIL line per check.
#   OUT=/abs/out test/run-tests.sh            (default ../out)
# Host part (out/host): the logic tests, then yieldtest on Mesa lavapipe through the real Vulkan
#   loader, with this layer above the Khronos validation layers. Every case must give the same
#   image hash as without the layer and no validation message; a build of the layer without its
#   query reset must give a message. The exit-handler check runs without the validation layers,
#   which themselves crash when Vulkan is torn down from an exit handler.
# Rig part (out/rig; needs BLOB and ROOT as ../../driver-tests/offdevice/run.sh does): the Android
#   arm64 layer under the headset's own driver. Nothing is drawn there; the checks read the
#   driver's command stream (test/dump.py) and the calls the driver received (CHAIN_TRACE).
# Build part (out/android, out/android32; needs readelf): what the Android libraries export.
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
    for c in "one" "strips --n 32" "static" "mixed" "blended" "multiview --n 1" "multiview --n 32" "secondary" "indexed --n 32" \
             "twopass --n 16" "reuse --n 600 --size 512x2048" "query" "threads --n 32" "clobber" "clobbersec" "many --n 40"; do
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
    # a pass of many candidate draws: the subpass gets its 32 strips and no more (4 of 40 draws cut, in each of 4 frames)
    check host-strip-budget "$(grep -A9 '== case many --n 40 every/split 0 8' "$RES/host.txt" | grep -o 'split_draws=[0-9]*.*' | head -1)" "split_draws=16 strips=128 unstamped: none uncut: budget=144"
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
        echo "$(grep -o 'device created: [a-z]*[^"]*' <<< "$out" | head -1 | sed 's/[ ,(]*$//') / $(grep -o 'submits=[0-9]*' <<< "$out" | tail -1) $(grep -o 'split_draws=[0-9]*' <<< "$out" | tail -1) / $(grep -o 'hash=[0-9a-f]*' <<< "$out")"
    }
    one=$("$H/yieldtest" --case one 2>&1 | grep -o 'hash=[0-9a-f]*')
    check host-proc-named "$(proc GO_YIELD_PROC=host/yieldtest)" "device created: active, every=0 split=8 / submits=6 split_draws=4 / $one"
    check host-proc-other "$(proc GO_YIELD_PROC=org.chromium.chrome)" "device created: inactive (process filter: the process name does not contain debug.go.yield.proc / submits=0 split_draws=0 / $one"
    check host-notproc-named "$(proc GO_YIELD_NOTPROC=yieldtest)" "device created: inactive (process filter: the process name contains debug.go.yield.notproc / submits=0 split_draws=0 / $one"
    check host-notproc-other "$(proc GO_YIELD_NOTPROC=monado)" "device created: active, every=0 split=8 / submits=6 split_draws=4 / $one"
    check host-proc-both "$(proc "GO_YIELD_PROC=yieldtest GO_YIELD_NOTPROC=host/")" "device created: inactive (process filter: the process name contains debug.go.yield.notproc / submits=0 split_draws=0 / $one"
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
    rig() {   # rig NAME "ENV=..." program args... ; writes NAME.ib (command stream), NAME.trace (calls the driver got), NAME.out
        local name=$1 vars=$2; shift 2
        rm -f "$RES/$name.ib" "$RES/$name.trace"
        # shellcheck disable=SC2086
        env $vars GO_YIELD_LOG=1 OUT="$O/rig" QUIET=1 FAKE_KGSL_DUMP="$RES/$name.ib" KLOG="$RES/$name.klog" CHAIN_TRACE="$RES/$name.trace" \
            timeout 600 bash "$RUN" "$@" > "$RES/$name.out" 2>&1
    }
    waits() { python3 -I "$DUMP" waits "$RES/$1.ib" "${2:-2}"; }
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
    if grep -q 'GoYield\] [^ ]*/gpuchunk([0-9]*): running every=0 split=8 submits=600 ' "$RES/g-one-split8.out"; then ok rig-log-line "$(grep -o 'running every=0 split=8 submits=600 .*' "$RES/g-one-split8.out")"; else bad rig-log-line "no summary at 600 submits"; fi
    check rig-device-line-on "$(grep -o 'gpuchunk([0-9]*): device created: .*' "$RES/g-one-split8.out" | sed 's/([0-9]*)//' | sort -u)" "gpuchunk: device created: active, every=0 split=8"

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
    # forty full-screen draws in one pass, K=8: four are cut, the pass has 68 draws and the driver does not tile it
    rig y-many "CHAIN_LAYER=$LAYER GO_YIELD_SPLIT=8" yieldtest --case many --n 40 --size 1024x1024
    check rig-strip-budget "$(waits y-many) $(log y-many | grep -o 'split_draws.*')" "draws=68 waits_after=[$(seq -s, 1 31)] split_draws=16 strips=128 unstamped: none uncut: budget=144"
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
    for n in y-static y-secondary y-mixed y-query y-twopass y-indexed y-reuse y-blended y-clobber y-clobbersec y-many y-fresh h-mv h-blended h-reuse h-clobber; do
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
fi
echo "$pass passed, $fail failed; details in $RES"
exit $((fail > 0))
