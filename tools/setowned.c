// setowned in.state out.state national...: marks those species owned and seen in the Pokédex (SaveBlock2 0x28/0x5C) (LG=1)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 4 || !fr || !frLoadState(fr, argv[1])) return 1;
    uint32_t sb2 = frRead(fr, frSym(fr, "gSaveBlock2Ptr"), 4);
    for (int i = 3; i < argc; i++) {
        int n = atoi(argv[i]) - 1;
        for (int off = 0x28; off <= 0x5C; off += 0x34) frWrite(fr, sb2 + off + n / 8, frRead(fr, sb2 + off + n / 8, 1) | 1 << n % 8, 1);
        printf("%d owned %d\n", n + 1, frOwned(fr, n + 1));
    }
    return frSaveState(fr, argv[2]) ? 0 : 1;
}
