// moves state: each party member's moves (and PP where the party data has it)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    FRState s; frState(fr, &s);
    for (int i = 0; i < s.partyCount; i++) {
        printf("%s %d %d/%d:", s.party[i].species, s.party[i].level, s.party[i].hp, s.party[i].maxHp);
        for (int k = 0; k < 4; k++) { FRMove m; if (s.party[i].moves[k] && frMoveInfo(fr, s.party[i].moves[k], &m)) printf(" %s(pow %d pp %d)", m.name, m.power, m.pp); }
        printf("\n");
    }
}
