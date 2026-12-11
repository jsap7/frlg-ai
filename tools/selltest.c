// selltest in.state frames [out.state]: the bot at a Mart's counter as if it had just talked to the clerk to sell (shopping, talking, sellNow): plays
// that many frames and prints each goal and the money, to test the sale on its own. LG=1 STARTER=n SLOT=n as play's.
#include "fleet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 3 || !fr || !frLoadState(fr, argv[1])) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    dexSlot(getenv("SLOT") ? atoi(getenv("SLOT")) - 1 : (getenv("LG") ? 3 : 0) + b.starter);
    b.shopping = b.talking = b.sellNow = true;
    b.sellWorth = 1 << 30, b.sellSince = frFrames(fr);
    char last[200] = "";
    long frames = atol(argv[2]);
    for (long f = 0; f < frames && !b.done; f++) {
        frRun(fr, botStep(&b, fr), 1);
        char line[200];
        snprintf(line, sizeof line, "%s", b.goal);
        if (strcmp(line, last)) printf("%7ld %s | money %d\n", f, line, frMoney(fr)), strcpy(last, line);
    }
    printf("END money %d\n", frMoney(fr));
    if (argc > 3) frSaveState(fr, argv[3]);
    return 0;
}
