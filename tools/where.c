// where state: map label, tile, money, balls, party
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    for (int a = 1; a < argc; a++) {
        if (!frLoadState(fr, argv[a])) continue;
        FRState s; frState(fr, &s);
        printf("%s: %s (%d,%d) badges %d money %d balls %d/%d/%d party", argv[a], frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y, __builtin_popcount(s.badges), frMoney(fr), frItemCount(fr, frItemId(fr, "POKé BALL")), frItemCount(fr, frItemId(fr, "GREAT BALL")), frItemCount(fr, frItemId(fr, "ULTRA BALL")));
        for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
        printf("\n");
    }
}
