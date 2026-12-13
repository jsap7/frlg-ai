// mkbox in.state box slot species out.state (LG=1): changes the species of the Pokémon in a PC box slot (its EXP, nickname and the rest stay; the checksum's fixed),
// for a scenario where the box holds one kind less.
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 6 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "mkbox in.state box slot species out.state\n"), 1;
    int box = atoi(argv[2]), slot = atoi(argv[3]), species = atoi(argv[4]);
    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
    uint32_t storage = frRead(fr, frSym(fr, "gPokemonStoragePtr"), 4);
    uint32_t mon = storage + 4 + 80 * (box * 30 + slot);
    uint32_t personality = frRead(fr, mon, 4), key = personality ^ frRead(fr, mon + 4, 4);
    if (!personality) return fprintf(stderr, "empty slot\n"), 1;
    uint8_t d[48];
    for (int i = 0; i < 12; i++) {
        uint32_t w = frRead(fr, mon + 32 + 4 * i, 4) ^ key;
        memcpy(d + 4 * i, &w, 4);
    }
    const char *o = orders[personality % 24];
    int g = (int)(strchr(o, 'G') - o);
    uint16_t was, s16 = (uint16_t)species;
    memcpy(&was, d + 12 * g, 2), memcpy(d + 12 * g, &s16, 2);
    uint16_t sum = 0;
    for (int i = 0; i < 24; i++) {
        uint16_t w;
        memcpy(&w, d + 2 * i, 2);
        sum += w;
    }
    for (int i = 0; i < 12; i++) {
        uint32_t w;
        memcpy(&w, d + 4 * i, 4);
        frWrite(fr, mon + 32 + 4 * i, w ^ key, 4);
    }
    frWrite(fr, mon + 28, sum, 2);
    printf("box %d slot %d: species %d -> %d\n", box, slot, was, species);
    return frSaveState(fr, argv[5]) ? 0 : 1;
}
