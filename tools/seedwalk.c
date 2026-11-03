// seedwalk a.state framesA b.state framesB: plays the bot from a (so it remembers what it saw there), then carries the
// same bot over to b and prints map, tile and goal whenever they change
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    Bot b; botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    for (long f = 0; f < atol(argv[2]); f++) frRun(fr, botStep(&b, fr), 1);
    int kept = 0;
    for (int i = 0; i < b.todo.count; i++) if (!b.todo.items[i].done && b.todo.items[i].kind == FRONTIER_TRAINER) printf("kept: %s @%x\n", b.todo.items[i].name, b.todo.items[i].map), kept++;
    frLoadState(fr, argv[3]);
    char last[256] = "";
    for (long f = 0; f < atol(argv[4]); f++) {
        frRun(fr, botStep(&b, fr), 1);
        FRState s; frState(fr, &s);
        char line[256]; snprintf(line, sizeof line, "%d.%d %s | %s", s.mapGroup, s.mapNum, b.goal, b.action);
        if (strcmp(line, last)) printf("%6ld %s (%d,%d)\n", f, line, s.x, s.y), strcpy(last, line);
        if (getenv("SHOTS") && f >= atol(getenv("SHOTS")) && f % 40 == 0 && f < atol(getenv("SHOTS")) + 800) { char p[300]; snprintf(p, sizeof p, "%s/shop-%ld.png", getenv("SHOTDIR"), f); frScreenshot(fr, p); }
    }
}
