#!/bin/sh
# tools/remote.sh 'command': runs a command on the Mac mini, in a test folder of its own, from this checkout (a git worktree
# too: its links to build/, third_party/, the ROMs and states/ are copied as what they point to). Copies the code, data,
# saves (not the fleet's) and mGBA's built library to $MINI:$MINIDIR, builds the tools named in TOOLS there, then runs the
# command in that folder. Emulator runs belong on the mini, not this Mac.
#   MINIDIR=Development/frlg-test-mine tools/remote.sh 'LG=1 STARTER=2 tools/bin/play states/suite/vr3f-lg2.state 80000 | tail -3'
#   TOOLS="play e4 walk exam" (default), MINI=host (default Joshs-Mac-Mini.local)
cd "$(dirname "$0")/.."
MINI=${MINI:-Joshs-Mac-Mini.local}
MINIDIR=${MINIDIR:-Development/frlg-test}
case "$MINIDIR" in Development/pokemonfireredai|Development/pokemonfireredai/*) echo "not the fleet's own folder"; exit 1 ;; esac
ssh -o BatchMode=yes "$MINI" "mkdir -p $MINIDIR" || exit 1
rsync -aL --exclude /.git --exclude /.claude --exclude /out --exclude /fr --exclude /fleet.sock --exclude /states/fleet --exclude /tools/bin \
    --exclude /exams --exclude '/states/old*' --exclude /build/mgba/CMakeFiles --include '/third_party/mgba/include/***' \
    --exclude '/third_party/mgba/*' -e 'ssh -o BatchMode=yes' ./ "$MINI:$MINIDIR/" || exit 1
exec ssh -o BatchMode=yes "$MINI" "cd $MINIDIR && tools/mk.sh ${TOOLS:-play e4 walk exam} >/dev/null && $*"
