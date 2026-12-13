#!/bin/sh
# Plays the runs on another Mac (the Mac mini) and watches them from this one.
#   ./mini.sh start     copy the code, ROM, saves and fonts over (with this Mac's built mGBA: the mini has no CMake),
#                       build there and start the runs in the background
#   ./mini.sh watch     open the window here, showing the mini's runs live
#   ./mini.sh status    whether the runs are going, and the end of their log
#   ./mini.sh stop      stop the runs; each saves first, and picks up from there on the next start (the saves and
#                       the lessons stay on the mini, in states/fleet and states/lessons.txt)
#   ./mini.sh restart   stop, copy the latest code over, build and start again where the runs left off
#   ./mini.sh living    each run's living dex count (of the 150 held) and what it still has to get, from a copy of its saves
#   ./mini.sh goals     what each run says it is doing now (where, money, balls, its goal and why, what's put off); WATCH=n stays n seconds and prints the changes
# RUNS=n and SPEED=s (1, 2, 4, 0 for flat out) set how many runs and how fast; MINI=host uses another Mac; ONLY=1,2,3,5 plays
# just those runs (the rest hold where they are, so those get the fast cores).
set -e
cd "$(dirname "$0")"
MINI=${MINI:-Joshs-Mac-Mini.local}
DIR=Development/pokemonfireredai
LOG=Library/Logs/frlg-ai.log
RUNS=${RUNS:-6}
SPEED=${SPEED:-} # (unset: the speed last picked in the viewer, else flat out)

running() { ssh "$MINI" "pgrep -f '^./fr serve' >/dev/null"; }

start() {
    if running; then
        echo "Already playing on $MINI."
        return
    fi
    ssh "$MINI" "mkdir -p $DIR Library/Logs"
    # Everything but this Mac's own output and saves in progress; the mini keeps its own lessons.
    # Of mGBA, the build only needs its headers and the library built here.
    rsync -a --exclude /.git --exclude /out --exclude /fr --exclude /fleet.sock --exclude /states/lessons.txt --exclude /states/fleet --exclude '/states/stuck*' \
        --exclude /build/mgba/CMakeFiles --include '/third_party/mgba/include/***' --exclude '/third_party/mgba/*' ./ "$MINI:$DIR/"
    ssh "$MINI" "cd $DIR && ./build.sh"
    # caffeinate keeps the mini awake while the runs play; nohup lets them outlive this SSH session.
    ssh "$MINI" "cd $DIR && nohup caffeinate -is env ${ONLY:+FR_ONLY=$ONLY} ./fr serve --runs $RUNS ${SPEED:+--speed $SPEED} >> \$HOME/$LOG 2>&1 < /dev/null &"
    sleep 4
    if running; then
        echo "Playing $RUNS runs on $MINI. Watch them with ./mini.sh watch"
    else
        echo "They didn't start; see ~/$LOG on $MINI."
        exit 1
    fi
}

stop() {
    ssh "$MINI" "pkill -f '^./fr serve'" || { echo "Not playing on $MINI."; return; }
    while running; do sleep 1; done
    echo "Stopped the runs on $MINI."
}

case "$1" in
start) start ;;
stop) stop ;;
restart)
    stop
    start
    ;;
living)
    ssh "$MINI" "cd $DIR && tools/mk.sh living > /dev/null && d=\$(mktemp -d) && cp states/fleet/run-0?.state states/fleet/run-0?.txt \$d/ && tools/bin/living \$d | grep -E '^run |to get'; rm -rf \$d"
    ;;
goals)
    ssh "$MINI" "cd $DIR && tools/mk.sh goals > /dev/null && tools/bin/goals fleet.sock ${WATCH:-}" # (the wire must match the fleet's: built there, from what it runs)
    ;;
status)
    if running; then echo "Playing on $MINI:"; else echo "Not playing on $MINI. Last log:"; fi
    ssh "$MINI" "tail -5 $LOG; echo; cat $DIR/states/lessons.txt 2>/dev/null | sed 's/^/lesson: /'"
    ;;
watch) ./build.sh >/dev/null && exec ./fr watch --remote "$MINI" ;; # built from this code: the wire must match the fleet's
*)
    sed -n '2,11p' "$0" | cut -c3-
    exit 2
    ;;
esac
