// tiles state x0 y0 x1 y1: the live map's tiles there (wall W, water ~, else elevation), behaviors after
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 6 || !frLoadState(fr, argv[1])) return 1;
    static FRMap m; frMap(fr, &m);
    int x0 = atoi(argv[2]), y0 = atoi(argv[3]), x1 = atoi(argv[4]), y1 = atoi(argv[5]);
    for (int y = y0; y <= y1; y++) {
        printf("%2d ", y);
        for (int x = x0; x <= x1; x++) { int i = y * m.width + x; printf(" %c%X:%02x", m.wall[i] ? 'W' : m.water[i] ? '~' : '.', m.elevation[i], m.behavior[i]); }
        printf("\n");
    }
    return 0;
}
