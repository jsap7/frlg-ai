// party: prints a save's party, with HP, and the money. tools/bin/party file.state (LG=1 for LeafGreen; PC=1 the boxes too, BAG=1 the bag,
// OWNED=1 the Pokédex's caught by national number)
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
    if (getenv("PC")) { /* PC=1: the boxes too */
        static FRStored st[420];
        for (int i = 0, n = frStored(fr, st, 420); i < n; i++) printf("  box %d slot %d: %s Lv %d\n", st[i].box, st[i].slot, st[i].species, st[i].level);
    }
    printf("money %d, coins %d\n", frMoney(fr), frCoins(fr));
    if (getenv("BAG")) { /* BAG=1: what's in the bag, by item */
        uint16_t counts[400];
        frBagCounts(fr, counts);
        for (int i = 1; i < 400; i++) {
            char name[16];
            if (counts[i]) frItemName(fr, i, name), printf("  %s x%d (pocket %d)\n", name, counts[i], frItemPocket(fr, i));
        }
    }
    if (getenv("OWNED")) { /* OWNED=1: the Pokédex's caught, by national number (for play's FLEET=list) */
        printf("owned");
        for (int n = 1; n <= 386; n++)
            if (frOwned(fr, n)) printf(" %d", n);
        printf("\n");
    }
    FRMenu mu;
    bool menu = frMenu(fr, &mu);
    printf("menu %d (%d), overworld %d, locked %d, bag %d, battle %d\n", menu, menu ? mu.menu : -1, s.overworld, s.locked, s.bag, s.battle);
    return 0;
}
