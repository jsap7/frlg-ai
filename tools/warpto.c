// warpto state label: a map's warps: where each lands (the target map's warp, its tile and behavior)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 3 || !frLoadState(fr, argv[1])) return 1;
    int g, n; static FRMap m, t;
    if (!frFindMap(fr, argv[2], &g, &n) || !frMapAt(fr, g, n, &m)) return 1;
    for (int i = 0; i < m.warpCount; i++) {
        int k = m.warps[i].warp;
        frMapAt(fr, m.warps[i].group, m.warps[i].num, &t);
        printf("(%d,%d) b%02x -> %s warp %d", m.warps[i].x, m.warps[i].y, m.behavior[m.warps[i].y * m.width + m.warps[i].x], frMapLabel(fr, m.warps[i].group, m.warps[i].num), k);
        if (k >= 0 && k < t.warpCount) printf(" at (%d,%d) b%02x", t.warps[k].x, t.warps[k].y, t.behavior[t.warps[k].y * t.width + t.warps[k].x]);
        printf("\n");
    }
    return 0;
}
