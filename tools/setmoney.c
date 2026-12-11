// setmoney in.state amount out.state (LG=1): the wallet's money (XOR the save's key), to test what's bought with it: a rich run's ₽60,000 at an
// island's Mart, where a visit spent ₽49,000 of it on balls and healing items
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 4 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "setmoney in.state amount out.state\n"), 1;
    uint32_t sb1 = frRead(fr, frSym(fr, "gSaveBlock1Ptr"), 4), key = frRead(fr, frRead(fr, frSym(fr, "gSaveBlock2Ptr"), 4) + 0xF20, 4);
    frWrite(fr, sb1 + 0x290, (uint32_t)atoi(argv[2]) ^ key, 4);
    printf("money %d\n", frMoney(fr));
    return frSaveState(fr, argv[3]) ? 0 : 1;
}
