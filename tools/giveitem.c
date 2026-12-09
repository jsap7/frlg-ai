// giveitem in.state ITEM count out.state (LG=1): puts that many of an item in the bag (in its pocket's slot for it, or the
// first empty one, the count under the save's key), to test what follows from having it: a HELIX FOSSIL for Cinnabar's lab
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 5 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "giveitem in.state ITEM count out.state\n"), 1;
    int item = frItemId(fr, argv[2]), count = atoi(argv[3]), pocket = item > 0 ? frItemPocket(fr, item) - 1 : -1;
    if (pocket < 0 || pocket > 4) return fprintf(stderr, "no item %s\n", argv[2]), 1;
    int slot = frBagSlot(fr, pocket, item);
    if (slot < 0) slot = frBagSlot(fr, pocket, 0);
    if (slot < 0) return fprintf(stderr, "pocket %d is full\n", pocket + 1), 1;
    uint32_t slots = frRead(fr, frSym(fr, "gBagPockets") + 8 * pocket, 4); /* (each pocket: its slots, then how many; a slot's an item
                                                                               and its count, XOR the key's low half) */
    uint32_t key = frRead(fr, frRead(fr, frSym(fr, "gSaveBlock2Ptr"), 4) + 0xF20, 4) & 0xFFFF;
    frWrite(fr, slots + 4 * slot, item, 2);
    frWrite(fr, slots + 4 * slot + 2, (count ^ key) & 0xFFFF, 2);
    printf("%s: %d in pocket %d\n", argv[2], frItemCount(fr, item), pocket + 1);
    return frSaveState(fr, argv[4]) ? 0 : 1;
}
