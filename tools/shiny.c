// shiny in.state out.state (STARTER=0/1/2, LG=1): plays the bot until it's in a wild battle, then makes the wild one
// shiny (a new personality with the same substructure order, its data re-encrypted under it) and saves there
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 3 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "shiny in.state out.state\n"), 1;
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    FRBattle bt;
    long f = 0;
    for (; f < 60 * 3600 && !(frBattle(fr, &bt) && !bt.trainer && bt.phase == FR_CHOOSE_ACTION); f++) frRun(fr, botStep(&b, fr), 1);
    if (!bt.active) return printf("no wild battle in an hour of play\n"), 1;
    uint32_t mon = frSym(fr, "gEnemyParty"), personality = frRead(fr, mon, 4), otId = frRead(fr, mon + 4, 4), shiny = personality;
    for (uint32_t high = 0; high < 0x10000 && shiny == personality; high++) /* low half: whatever makes it shiny */
        for (uint32_t v = 0; v < 8; v++) {
            uint32_t p = high << 16 | ((otId >> 16 ^ (otId & 0xFFFF) ^ high ^ v) & 0xFFFF);
            if (p != personality && p % 24 == personality % 24) { shiny = p; break; }
        }
    uint32_t oldKey = personality ^ otId, newKey = shiny ^ otId;
    for (int i = 0; i < 12; i++) frWrite(fr, mon + 32 + 4 * i, frRead(fr, mon + 32 + 4 * i, 4) ^ oldKey ^ newKey, 4);
    frWrite(fr, mon, shiny, 4);
    FRMonData d;
    printf("after %ld frames: wild %s, personality %08x -> %08x, shiny %d, intact %d\n", f, bt.mon[1].name, personality, shiny, frShiny(shiny, otId), frEnemyData(fr, 0, &d));
    return frSaveState(fr, argv[2]) ? 0 : 1;
}
