// holes state map [behavior]: a map's boulders (local ids) and the tiles with a behavior (default: VictoryRoad_3F (34,18)'s, a hole)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 3 || !frLoadState(fr, argv[1])) return 1;
    static FRMap m;
    int g, n, want;
    frFindMap(fr, "VictoryRoad_3F", &g, &n);
    frMapAt(fr, g, n, &m);
    want = argc > 3 ? strtol(argv[3], NULL, 0) : m.behavior[18 * m.width + 34];
    if (!frFindMap(fr, argv[2], &g, &n) || !frMapAt(fr, g, n, &m)) return 1;
    printf("behavior %#x on %s (%dx%d):", want, argv[2], m.width, m.height);
    for (int y = 0; y < m.height; y++)
        for (int x = 0; x < m.width; x++)
            if (m.behavior[y * m.width + x] == want) printf(" (%d,%d)", x, y);
    printf("\n");
    for (int i = 0; i < m.templateCount; i++)
        printf("  id %d at (%d,%d) flag %#x\n", m.templates[i].localId, m.templates[i].x, m.templates[i].y, m.templates[i].flag);
    return 0;
}
