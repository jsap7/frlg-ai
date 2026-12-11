#!/bin/sh
# Builds the test tools against the current sources, into tools/bin: tools/mk.sh walk e4 (or every tool, with no
# names). Run the tools from the repo root: they open the ROMs and data/ by relative path. LG=1 picks LeafGreen,
# STARTER=0/1/2 the bot's starter (Bulbasaur, Squirtle, Charmander), as the runs do.
cd "$(dirname "$0")/.."
mkdir -p tools/bin
for x in ${@:-$(cd tools && ls *.c | sed 's/\.c$//')}; do
    clang -O2 -include build/mgba/include/mgba/flags.h -Ithird_party/mgba/include -Ibuild/mgba/include -Isrc tools/$x.c src/fr.c src/link.c src/trade.c \
        src/world.c src/dex.c src/living.c src/frontier.c src/team.c src/bot.c src/stats.c src/ledger.c src/fleet.c src/serve.c build/mgba/libmgba.a -lz -framework CoreGraphics -framework ImageIO \
        -framework CoreFoundation -o tools/bin/$x 2>&1 | grep error && echo "tools/$x.c didn't build"
done
exit 0
