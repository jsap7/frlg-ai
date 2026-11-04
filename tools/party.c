// party: prints a save's party, with HP. tools/bin/party file.state (LG=1 for LeafGreen)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 2 || !frLoadState(fr, argv[1])) return 1;
    frRun(fr, 0, 2);
    FRState s;
    frState(fr, &s);
    for (int i = 0; i < s.partyCount; i++) printf("%s Lv %d, HP %d/%d, status %x\n", s.party[i].species, s.party[i].level, s.party[i].hp, s.party[i].maxHp, s.party[i].status);
    FRMenu mu;
    bool menu = frMenu(fr, &mu);
    printf("menu %d (%d), overworld %d, locked %d, bag %d, battle %d\n", menu, menu ? mu.menu : -1, s.overworld, s.locked, s.bag, s.battle);
    return 0;
}
