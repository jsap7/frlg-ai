// e4 state delay frames: waits `delay` frames without input (the game's randomness moves on), then plays the bot; prints
// battles' ends, items used and the outcome (VERBOSE=1: every goal, with its reason). FAST=1: with the game's options as the bot
// sets them (text FAST, battle scene OFF), written in first
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    if (getenv("FAST")) frSetOptions(fr, 2, true); /* FAST=1: the game's options as the bot sets them (bot.c optionsMenus: text FAST, battle scene OFF): a battle
                                                      from its start has no field to open START on */
    frRun(fr, 0, atoi(argv[2]));
    Bot b; botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    char last[300] = "";
    for (long f = 0; f < atol(argv[3]) && !b.done; f++) {
        frRun(fr, botStep(&b, fr), 1);
        if (getenv("VERBOSE") || strstr(b.goal, "Use a") || strstr(b.goal, "Challenge") || strstr(b.goal, "Blacked") || strstr(b.goal, "Heal ") || strstr(b.goal, "Champion")) {
            FRState s; frState(fr, &s);
            char line[300]; snprintf(line, sizeof line, getenv("VERBOSE") ? "%d.%d %s · %s" : "%d.%d %s", s.mapGroup, s.mapNum, b.goal, b.why);
            if (strcmp(line, last)) printf("%7ld %s\n", f, line), strcpy(last, line);
        }
    }
    FRState s; frState(fr, &s);
    printf("END %s champion-flag %d blacked %d lead %s %d/%d\n", frMapLabel(fr, s.mapGroup, s.mapNum), frFlag(fr, 0x82C), b.blackedOut, s.party[0].species, s.party[0].hp, s.party[0].maxHp);
}
