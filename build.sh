#!/bin/sh
# Builds ./fr: mGBA (third_party/mgba, as a static library, once) and the FireRed driver in src/.
# Needs Xcode's command line tools and CMake (brew install cmake).
set -e
cd "$(dirname "$0")"
mkdir -p build
if [ ! -f build/mgba/libmgba.a ]; then
    # Just the GBA core: no frontends, audio or video outputs, scripting or debuggers.
    cmake -S third_party/mgba -B build/mgba -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DBUILD_STATIC=ON -DBUILD_SHARED=OFF -DBUILD_QT=OFF -DBUILD_SDL=OFF -DBUILD_GL=OFF -DBUILD_GLES2=OFF -DBUILD_GLES3=OFF \
        -DBUILD_LIBRETRO=OFF -DBUILD_PERF=OFF -DBUILD_TEST=OFF -DBUILD_SUITE=OFF -DBUILD_EXAMPLE=OFF -DBUILD_PYTHON=OFF -DBUILD_DOCGEN=OFF \
        -DUSE_FFMPEG=OFF -DUSE_LIBZIP=OFF -DUSE_MINIZIP=OFF -DUSE_PNG=OFF -DUSE_SQLITE3=OFF -DUSE_ELF=OFF -DUSE_LUA=OFF -DUSE_JSON_C=OFF \
        -DUSE_EPOXY=OFF -DUSE_DISCORD_RPC=OFF -DUSE_EDITLINE=OFF -DUSE_DEBUGGERS=OFF -DUSE_GDB_STUB=OFF -DENABLE_SCRIPTING=OFF \
        -DM_CORE_GB=OFF -DUSE_ZLIB=ON > build/mgba-config.log 2>&1 || { mkdir -p build; cat build/mgba-config.log; exit 1; }
    cmake --build build/mgba -j "$(sysctl -n hw.ncpu)" > build/mgba.log
fi
# mGBA's headers change shape with its build options, so its generated flags.h comes first.
clang -O2 -Wall -fobjc-arc -include build/mgba/include/mgba/flags.h -Ithird_party/mgba/include -Ibuild/mgba/include \
    src/fr.c src/link.c src/trade.c src/world.c src/dex.c src/living.c src/frontier.c src/team.c src/bot.c src/stats.c src/ledger.c src/fleet.c src/serve.c src/watch.m src/main.c build/mgba/libmgba.a -lz \
    -framework Cocoa -framework QuartzCore -framework CoreGraphics -framework CoreText -framework ImageIO -o fr
echo "Built ./fr"
