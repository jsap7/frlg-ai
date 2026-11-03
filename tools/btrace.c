// btrace state frames fromMap: plays the bot; once on map g.n (fromMap), prints battle HP/status/moves as they change
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    if (getenv("DELAY")) frRun(fr, 0, atoi(getenv("DELAY")));
    Bot b; botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    uint32_t mons = frSym(fr, "gBattleMons"), cur = frSym(fr, "gCurrentMove");
    char last[300] = "";
    for (long f = 0; f < atol(argv[2]); f++) {
        frRun(fr, botStep(&b, fr), 1);
        FRState s; frState(fr, &s);
        char here[16]; snprintf(here, sizeof here, "%d.%d", s.mapGroup, s.mapNum);
        if (strcmp(here, argv[3]) || !s.battle) continue;
        char line[300]; int n = 0;
        for (int i = 0; i < 2; i++) {
            uint32_t a = mons + i * 0x58;
            char sp[16]; frSpeciesName(fr, frRead(fr, a, 2), sp);
            n += snprintf(line + n, sizeof line - n, "%s %s hp %d st %x | ", i ? "FOE" : "ME", sp, frRead(fr, a + 0x28, 2), frRead(fr, a + 0x4C, 4));
        }
        FRMove m; int mv = frRead(fr, cur, 2);
        snprintf(line + n, sizeof line - n, "move %s | %s", mv && frMoveInfo(fr, mv, &m) ? m.name : "-", b.goal);
        if (strcmp(line, last)) printf("%6ld %s\n", f, line), strcpy(last, line);
    }
}
