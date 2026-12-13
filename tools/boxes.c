// boxes state: every Pokémon in the PC (box, slot, species name, level) and how many of each species the party and PC hold; LG=1 for LeafGreen
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 2 || !frLoadState(fr, argv[1])) return 1;
    static FRStored st[420];
    int n = frStored(fr, st, 420), held[500] = {0};
    for (int i = 0; i < n; i++) held[frNational(fr, st[i].speciesId) % 500]++;
    for (int i = 0; i < n; i++) {
        int nat = frNational(fr, st[i].speciesId);
        printf("box %d slot %d: #%03d %s Lv %d%s\n", st[i].box, st[i].slot, nat, st[i].species, st[i].level, held[nat % 500] > 1 ? " (a spare)" : "");
    }
    printf("%d stored\n", n);
    return 0;
}
