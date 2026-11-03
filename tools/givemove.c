// givemove in.state out.state move slot badgeflag: that party slot gets the move as its 4th (re-encrypted, checksum fixed), and the badge
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!frLoadState(fr, argv[1])) return 1;
    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
    uint32_t mon = frSym(fr, "gPlayerParty") + 100 * atoi(argv[4]), personality = frRead(fr, mon, 4), key = personality ^ frRead(fr, mon + 4, 4), data[12];
    for (int i = 0; i < 12; i++) data[i] = frRead(fr, mon + 32 + 4 * i, 4) ^ key;
    int a = (int)(strchr(orders[personality % 24], 'A') - orders[personality % 24]);
    data[a * 3 + 1] = (data[a * 3 + 1] & 0xFFFF) | ((uint32_t)atoi(argv[3]) << 16);
    data[a * 3 + 2] = (data[a * 3 + 2] & 0x00FFFFFF) | (15u << 24);
    uint16_t sum = 0;
    for (int i = 0; i < 12; i++) sum += (data[i] & 0xFFFF) + (data[i] >> 16);
    for (int i = 0; i < 12; i++) frWrite(fr, mon + 32 + 4 * i, data[i] ^ key, 4);
    frWrite(fr, mon + 28, sum, 2);
    uint32_t sb1 = frRead(fr, frSym(fr, "gSaveBlock1Ptr"), 4);
    frWrite(fr, sb1 + 0xEE0 + strtol(argv[5], NULL, 0) / 8, frRead(fr, sb1 + 0xEE0 + strtol(argv[5], NULL, 0) / 8, 1) | 1 << (strtol(argv[5], NULL, 0) % 8), 1);
    FRState s; frState(fr, &s);
    printf("%s moves %d %d %d %d, badges 0x%x, on %s (%d,%d)\n", s.party[0].species, s.party[0].moves[0], s.party[0].moves[1], s.party[0].moves[2], s.party[0].moves[3], s.badges, frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y);
    frSaveState(fr, argv[2]);
}
