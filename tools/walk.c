// walk in.state frames [out.state]: plays the bot (LG=1 STARTER=n), printing map, tile, goal and press whenever they change;
// RUSH=1 straight on with the story, as in play
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    Bot b; botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    b.rush = getenv("RUSH") != NULL;
    char last[256] = "";
    for (long f = 0; f < atol(argv[2]); f++) {
        frRun(fr, botStep(&b, fr), 1);
        FRState s; frState(fr, &s);
        char line[256]; snprintf(line, sizeof line, "%d.%d (%d,%d) %s | %s | tgt (%d,%d) avoid %d same %d", s.mapGroup, s.mapNum, s.x, s.y, b.goal, b.action, b.targetX, b.targetY, b.avoidCount, b.sameSpot);
        if (strcmp(line, last)) printf("%6ld %s\n", f, line), strcpy(last, line);
    }
    if (argc > 3) frSaveState(fr, argv[3]);
}
