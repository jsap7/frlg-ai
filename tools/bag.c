// bag state: what a save's bag holds, each item's count and Mart price (and what the lot would have cost), money and coins
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 2 || !frLoadState(fr, argv[1])) return 1;
    uint16_t counts[400];
    frBagCounts(fr, counts);
    long worth = 0;
    printf("money %d coins %d\n", frMoney(fr), frCoins(fr));
    for (int i = 1; i < 400; i++) {
        if (!counts[i]) continue;
        char name[16];
        frItemName(fr, i, name);
        int price = frItemPrice(fr, i);
        worth += (long)price * counts[i];
        printf("  %-14s x%-4d @%-6d = %ld\n", name, counts[i], price, (long)price * counts[i]);
    }
    printf("  (bag at Mart prices: %ld)\n", worth);
    return 0;
}
