// wild state label...: each map's land encounters with odds
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    for (int a = 2; a < argc; a++) {
        int g, n; if (!frFindMap(fr, argv[a], &g, &n)) continue;
        FRWild w[16]; int k = frWild(fr, g, n, FR_LAND, w, 16);
        printf("%s:", argv[a]);
        for (int i = 0; i < k; i++) { char name[16]; frSpeciesName(fr, w[i].species, name); printf(" %s %d%%", name, w[i].percent); }
        printf("\n");
    }
}
