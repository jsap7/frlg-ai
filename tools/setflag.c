// setflag in.state flag out.state (LG=1): sets one of the game's flags (SaveBlock1's, at 0xEE0), such as 0x82C, the game
// beaten (FLAG_SYS_GAME_CLEAR), to test what follows from it. CLEAR=1 clears it instead (the Dojo's 0x278 and its ball's
// 0x60: a save from before the Dojo's choice)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 4 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "setflag in.state flag out.state\n"), 1;
    int flag = (int)strtol(argv[2], NULL, 0);
    uint32_t at = frRead(fr, frSym(fr, "gSaveBlock1Ptr"), 4) + 0xEE0 + flag / 8;
    frWrite(fr, at, getenv("CLEAR") ? frRead(fr, at, 1) & ~(1 << flag % 8) : frRead(fr, at, 1) | 1 << flag % 8, 1);
    printf("flag 0x%X: %d\n", flag, frFlag(fr, flag));
    return frSaveState(fr, argv[3]) ? 0 : 1;
}
