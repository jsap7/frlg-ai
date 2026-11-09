// warp in.state label x y out.state: puts the player on that map's tile, as a warp would (the save's location, then the
// game's own map load, CB2_LoadMap), and saves once the field's back (LG=1)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    int g, n;
    if (argc < 6 || !fr || !frLoadState(fr, argv[1]) || !frFindMap(fr, argv[2], &g, &n)) return fprintf(stderr, "warp in.state label x y out.state\n"), 1;
    int x = atoi(argv[3]), y = atoi(argv[4]);
    uint32_t sb1 = frRead(fr, frSym(fr, "gSaveBlock1Ptr"), 4), dest = frSym(fr, "sWarpDestination");
    for (uint32_t at = sb1 + 4; at; at = at == sb1 + 4 ? dest : 0) /* location, and the warp destination */
        frWrite(fr, at, g, 1), frWrite(fr, at + 1, n, 1), frWrite(fr, at + 2, 0xFF, 1), frWrite(fr, at + 4, x, 2), frWrite(fr, at + 6, y, 2);
    frWrite(fr, sb1, x, 2), frWrite(fr, sb1 + 2, y, 2);
    frWrite(fr, frSym(fr, "gMain") + 4, frSym(fr, "CB2_LoadMap") | 1, 4);
    for (int f = 0; f < 600; f++) frRun(fr, 0, 1);
    FRState s;
    frState(fr, &s);
    printf("%s (%d,%d) overworld %d\n", frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y, s.overworld);
    return frSaveState(fr, argv[5]) ? 0 : 1;
}
