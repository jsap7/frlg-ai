#!/bin/sh
# tools/suite.sh [name...]: the regression suite (tools/suite.txt), every scenario in parallel, then a PASS/FAIL table.
# Each is a save that once showed a bug (states/suite/) and what must hold from it now. Logs go to out/suite/<name>.log.
#   tools/suite.sh                  all of them, here
#   MINI=host tools/suite.sh        on another Mac (the mini): copies the code and saves to ~/Development/frlg-test there,
#                                   builds, runs, and prints the table here (never touches the fleet's own folder)
#   JOBS=n                          how many at once (default 6)
cd "$(dirname "$0")/.."
if [ -n "$MINI" ]; then
    rsync -a --exclude /.git --exclude /out --exclude /fr --exclude /fleet.sock --exclude /states/fleet --exclude /tools/bin --exclude /exams \
        --exclude '/states/old*' --exclude /build/mgba/CMakeFiles --include '/third_party/mgba/include/***' --exclude '/third_party/mgba/*' \
        ./ "$MINI:Development/frlg-test/" || exit 1
    exec ssh "$MINI" "cd Development/frlg-test && JOBS=${JOBS:-6} tools/suite.sh $*"
fi
tools/mk.sh play e4 >/dev/null || exit 1
mkdir -p out/suite
rm -f out/suite/*.log
grep -v '^#' tools/suite.txt | grep -v '^ *$' | while IFS='|' read -r name how save env frames checks; do
    name=$(echo $name) how=$(echo $how) save=$(echo $save) frames=$(echo $frames)
    [ $# -gt 0 ] && ! echo " $* " | grep -q " $name " && continue
    case $how in
    new) echo "env $env tools/bin/play new $frames > out/suite/$name.log 2>&1" ;;
    e4:*) echo "env $env tools/bin/e4 states/suite/$save ${how#e4:} $frames > out/suite/$name.log 2>&1" ;;
    *) echo "env $env tools/bin/play states/suite/$save $frames > out/suite/$name.log 2>&1" ;;
    esac
done > out/suite/commands.txt
started=$(date +%s)
tr '\n' '\0' < out/suite/commands.txt | xargs -0 -P "${JOBS:-6}" -I{} sh -c '{}'
pass=0 fail=0
grep -v '^#' tools/suite.txt | grep -v '^ *$' | while IFS='|' read -r name how save env frames checks; do
    name=$(echo $name); [ -f out/suite/$name.log ] || continue
    log=out/suite/$name.log bad=""
    for c in $checks; do
        case $c in
        noblack) grep -q 'blacked 1' $log && bad="$bad blackout" ;;
        nostall) n=$(grep -c '^STALL' $log); [ "$n" -gt 0 ] && bad="$bad $n-stalls" ;;
        reach) grep -q '^REACHED' $log || bad="$bad not-reached" ;;
        badge:*) grep -q "^BADGE ${c#badge:} at" $log || bad="$bad no-badge-${c#badge:}" ;;
        win) grep -q 'blacked 0' $log || bad="$bad lost" ;;
        nogoal:*) t=${c#nogoal:}; max=0
            case $t in *:[0-9]*) max=${t##*:}; t=${t%:*} ;; esac
            t=$(echo "$t" | tr '_' ' '); n=$(grep -v -e '^STALL' -e '^END' -e '^REACHED' $log | grep -c -F "$t")
            [ "$n" -gt "$max" ] && bad="$bad '$t'x$n" ;;
        esac
    done
    if [ -z "$bad" ]; then echo "PASS  $name"; else echo "FAIL  $name:$bad"; fi
done | tee out/suite/results.txt
echo "$(grep -c '^PASS' out/suite/results.txt) passed, $(grep -c '^FAIL' out/suite/results.txt) failed, in $(( $(date +%s) - started )) s"
