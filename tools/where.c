// where state: the player's map and tile, and the live objects there
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 2 || !frLoadState(fr, argv[1])) return 1;
    FRState s; frState(fr, &s);
    static FRMap m; frMap(fr, &m);
    printf("%s (%d,%d)\n", frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y);
    for (int i = 0; i < m.liveCount; i++) printf("  live id %d at (%d,%d)\n", m.live[i].localId, m.live[i].x, m.live[i].y);
    return 0;
}
