// evotest in.state slot species [out.state]: makes a party Pokémon the given species (0: as it is) at the level below its
// evolution, one EXP short of it, puts it first, then plays the bot: to see its evolution happen, or be stopped by B
// (LG=1 STARTER=n FRAMES=n; FR_KEEPALL=1: every evolution is stopped, as the living dex stops a last specimen)
#include "fleet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 4 || !fr || !frLoadState(fr, argv[1])) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    int slot = atoi(argv[2]), want = atoi(argv[3]);
    uint32_t base = frSym(fr, "gPlayerParty");
    uint8_t a[100], b[100];
    for (int i = 0; i < 100; i++) a[i] = frRead(fr, base + i, 1), b[i] = frRead(fr, base + 100 * slot + i, 1);
    for (int i = 0; i < 100; i++) frWrite(fr, base + i, b[i], 1), frWrite(fr, base + 100 * slot + i, a[i], 1);
    uint32_t mon = base;
    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
    uint32_t personality = frRead(fr, mon, 4), key = personality ^ frRead(fr, mon + 4, 4);
    int at = (int)(strchr(orders[personality % 24], 'G') - orders[personality % 24]);
    uint32_t sa = mon + 32 + at * 12, ea = sa + 4, old = frRead(fr, ea, 4) ^ key, oldSpecies = frRead(fr, sa, 4) ^ key;
    int species = want ? want : (int)(oldSpecies & 0xFFFF), into, level = frRead(fr, mon + 84, 1);
    int need = frEvolution(fr, species, &into);
    if (!need) return printf("species %d doesn't evolve by level\n", species), 1;
    FRSpecies sp;
    frSpeciesInfo(fr, species, &sp);
    uint32_t exp = frExperience(fr, sp.growth, need) - 1;
    uint16_t sum = frRead(fr, mon + 28, 2);
    uint32_t speciesWord = (oldSpecies & 0xFFFF0000) | (uint32_t)species;
    sum += (uint16_t)((speciesWord & 0xFFFF) - (oldSpecies & 0xFFFF)); /* (the sum of the substructures' 16-bit words) */
    sum += (uint16_t)((exp & 0xFFFF) - (old & 0xFFFF)) + (uint16_t)((exp >> 16) - (old >> 16));
    frWrite(fr, sa, speciesWord ^ key, 4), frWrite(fr, ea, exp ^ key, 4), frWrite(fr, mon + 28, sum, 2);
    frWrite(fr, mon + 84, need - 1, 1);
    printf("species %d -> %d (was Lv %d) evolves at %d into %d: exp %u -> %u\n", (int)(oldSpecies & 0xFFFF), species, level, need, into, old, exp);
    Bot bot;
    botInit(&bot, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    long frames = getenv("FRAMES") ? atol(getenv("FRAMES")) : 60000;
    char last[200] = "";
    int evolved = 0;
    for (long f = 0; f < frames; f++) {
        frRun(fr, botStep(&bot, fr), 1);
        if (strncmp(bot.goal, last, 40)) printf("%8ld %s\n", f, bot.goal), snprintf(last, sizeof last, "%s", bot.goal);
        FRState s;
        frState(fr, &s);
        if (s.partyCount && s.party[0].speciesId == into && !evolved) evolved = 1, printf("%8ld EVOLVED: party 0 is now %s Lv %d\n", f, s.party[0].species, s.party[0].level);
        if (s.partyCount && s.party[0].speciesId == species && s.party[0].level >= need && !s.evolving && !evolved && f % 1200 == 0)
            printf("%8ld Lv %d and not evolved: %s\n", f, s.party[0].level, bot.goal);
    }
    if (argc > 4) frSaveState(fr, argv[4]);
    return 0;
}
