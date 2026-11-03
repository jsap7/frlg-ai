// setexp in.state slot level out.state: gives a party Pokémon one EXP short of a level (fixing the checksum)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    uint32_t mon = frSym(fr, "gPlayerParty") + 100 * atoi(argv[2]);
    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
    uint32_t personality = frRead(fr, mon, 4), key = personality ^ frRead(fr, mon + 4, 4);
    int at = (int)(strchr(orders[personality % 24], 'G') - orders[personality % 24]);
    uint32_t a = mon + 32 + at * 12 + 4, old = frRead(fr, a, 4) ^ key;
    int species = (frRead(fr, mon + 32 + at * 12, 4) ^ key) & 0xFFFF;
    FRSpecies sp; frSpeciesInfo(fr, species, &sp);
    uint32_t exp = frExperience(fr, sp.growth, atoi(argv[3])) - 1;
    uint16_t sum = frRead(fr, mon + 28, 2);
    sum += (uint16_t)((exp & 0xFFFF) - (old & 0xFFFF)) + (uint16_t)((exp >> 16) - (old >> 16));
    frWrite(fr, a, exp ^ key, 4);
    frWrite(fr, mon + 28, sum, 2);
    printf("species %d exp %u -> %u\n", species, old, exp);
    frSaveState(fr, argv[4]);
}
