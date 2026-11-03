// shot state frames out.png: plays the bot (LG=1 STARTER=n) that many frames, then saves the screen and prints the state
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    Bot b; botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    for (long f = 0; f < atol(argv[2]); f++) frRun(fr, botStep(&b, fr), 1);
    frScreenshot(fr, argv[3]);
    FRState s; frState(fr, &s);
    printf("map %d.%d (%d,%d) locked %d overworld %d party %d mission %d goal %s | %s\n", s.mapGroup, s.mapNum, s.x, s.y, s.locked, s.overworld, s.partyCount, b.mission, b.goal, b.action);
}
