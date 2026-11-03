// reach2 state: the maps (and areas) the planner reaches from the player within 8 doors
#include "fr.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || !frLoadState(fr, argv[1])) return 1;
    FRState s; frState(fr, &s);
    int here = s.mapGroup << 8 | s.mapNum;
    printf("at %s (%d,%d) area %d\n", frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y, worldArea(fr, here, s.x, s.y, true));
    worldReach(fr, here, s.x, s.y, argc > 2 ? atoi(argv[2]) : 8, ^(int m, int a, int d) { printf("  %d %s area %d\n", d, frMapLabel(fr, m >> 8, m & 255), a); });
}
