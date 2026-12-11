// flagval state flag...: each flag's value in a save (hex or decimal), and the map and position
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 3 || !frLoadState(fr, argv[1])) return 1;
    FRState s;
    frState(fr, &s);
    printf("map %s (%d,%d)\n", frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y);
    for (int i = 2; i < argc; i++) printf("flag %s = %d\n", argv[i], frFlag(fr, (int)strtol(argv[i], NULL, 0)));
    return 0;
}
