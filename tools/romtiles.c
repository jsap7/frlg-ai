// romtiles state label x0 y0 x1 y1: a map's tiles as the planner builds it (the ROM's, with its on-load changes)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 7 || !frLoadState(fr, argv[1])) return 1;
    int g, n; static FRMap m;
    if (!frFindMap(fr, argv[2], &g, &n) || !frMapAt(fr, g, n, &m)) return 1;
    frMapOnLoad(fr, &m, ^(int flag) { (void)flag; });
    int x0 = atoi(argv[3]), y0 = atoi(argv[4]), x1 = atoi(argv[5]), y1 = atoi(argv[6]);
    for (int y = y0; y <= y1; y++) {
        printf("%2d ", y);
        for (int x = x0; x <= x1; x++) { int i = y * m.width + x; printf(" %c%X:%02x", m.wall[i] ? 'W' : m.water[i] ? '~' : '.', m.elevation[i], m.behavior[i]); }
        printf("\n");
    }
    return 0;
}
