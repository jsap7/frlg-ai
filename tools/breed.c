// breed in.state frames [out.state]: plays the bot (LG=1 STARTER=n) and follows its breeding at Four Island's Day Care:
// what it's breeding and from what, the Day Care's two, the egg waiting, the party's eggs and their cycles left, its goal
// as they change, and the Pokédex before and after. LACK=4,1: as if another run of the fleet lacked those (and none held
// one to lend; the other runs hold one of everything else, but NOHELD=133's), so this one breeds for it too; FLEET=all: the fleet's Pokédex
// has everything (loans after the Hall of Fame), FLEET="1 4 7": those (as play's). UNOWN=4: as if this game's Pokédex lacked
// those. HATCH=n: an egg received has n cycles left (a test's shortcut; 0 hatches at the next 256 steps). STOP=hatched: stop
// once one's hatched and the parent's back. SAVEAT=n SAVETO=file: a save then too. CARDS=folder SLOT=n: what the fleet's
// cards would say, from the other runs' saves there (as play's), in place of LACK and FLEET.
#include "fleet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 3 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "breed in.state frames [out.state]\n"), 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    static bool owned[DEX_SPECIES], none[DEX_SPECIES];
    static uint8_t lack[DEX_SPECIES], held[DEX_SPECIES];
    if (getenv("FLEET")) {
        bool all = !strcmp(getenv("FLEET"), "all");
        for (int i = 1; i < DEX_SPECIES; i++) owned[i] = all;
        for (char *p = getenv("FLEET"), *end; !all && *p; p = end) {
            long n = strtol(p, &end, 10);
            if (end == p) end = p + 1;
            else if (n > 0 && n < DEX_SPECIES) owned[n] = true;
        }
        dexFleet(owned);
    }
    if (getenv("LACK")) {
        for (char *p = getenv("LACK"); *p;) {
            int n = (int)strtol(p, &p, 10);
            if (n > 0 && n < DEX_SPECIES) lack[n] = 3; /* (a run of each game) */
            while (*p == ',') p++;
        }
        for (int i = 1; i < DEX_SPECIES; i++) held[i] = !lack[i]; /* (what's lacked, no one holds) */
        for (char *p = getenv("NOHELD"); p && *p;) { /* NOHELD=133: nor those, though no run lacks them (every Eevee evolved) */
            int n = (int)strtol(p, &p, 10);
            if (n > 0 && n < DEX_SPECIES) held[n] = 0;
            while (*p == ',') p++;
        }
        dexFleetHeld(held, lack, none);
    }
    for (char *p = getenv("UNOWN"); p && *p;) { /* UNOWN=4: as if the Pokédex lacked that one (owned, at SaveBlock2 0x28, cleared) */
        int n = (int)strtol(p, &p, 10) - 1;
        uint32_t sb2 = frRead(fr, frSym(fr, "gSaveBlock2Ptr"), 4);
        if (n >= 0 && n < 386) frWrite(fr, sb2 + 0x28 + n / 8, frRead(fr, sb2 + 0x28 + n / 8, 1) & ~(1 << n % 8), 1);
        while (*p == ',') p++;
    }
    if (getenv("CARDS")) /* CARDS=states/live SLOT=n: the fleet's cards from the other runs' saves there, as play's */
        printf("cards: %d runs\n", fleetShareFrom(fr, getenv("CARDS"), getenv("SLOT") ? atoi(getenv("SLOT")) - 1 : (getenv("LG") ? 3 : 0) + b.starter));
    if (getenv("SLOT")) dexSlot(atoi(getenv("SLOT")) - 1);
    int hatch = getenv("HATCH") ? atoi(getenv("HATCH")) : -1;
    bool stopHatched = getenv("STOP") && !strcmp(getenv("STOP"), "hatched");
    int start = 0;
    for (int n = 1; n <= DEX_KANTO; n++) start += frOwned(fr, n);
    printf("Pokédex (Kanto): %d\n", start);
    char last[256] = "", lastGoal[200] = "";
    bool hadEgg = false, hatched = false;
    long hatchedAt = 0;
    long frames = atol(argv[2]);
    long saveAt = getenv("SAVEAT") ? atol(getenv("SAVEAT")) : -1; /* SAVEAT=n SAVETO=file.state: a save at that frame too */
    for (long f = 0; f < frames && !b.done; f++) {
        frRun(fr, botStep(&b, fr), 1);
        if (f == saveAt && getenv("SAVETO")) frSaveState(fr, getenv("SAVETO")), printf("%8ld saved %s\n", f, getenv("SAVETO"));
        if (f % 30) continue;
        FRState s;
        frState(fr, &s);
        FRDaycare dc;
        frDaycare(fr, &dc);
        int eggs = 0, cycles = -1;
        for (int i = 0; i < s.partyCount; i++) {
            FRMonData d;
            if (frPartyData(fr, i, &d) && d.egg) {
                eggs++, cycles = d.friendship;
                if (hatch >= 0 && d.friendship > hatch) { /* (re-encrypting is givemove's; the friendship byte alone: XOR in place,
                                                              and the checksum by the difference) */
                    uint32_t key = d.personality ^ d.otId, party = frSym(fr, "gPlayerParty") + 100 * i;
                    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
                    int at = (int)(strchr(orders[d.personality % 24], 'G') - orders[d.personality % 24]);
                    uint32_t word = party + 32 + at * 12 + 8, plain = frRead(fr, word, 4) ^ key;
                    uint32_t changed = (plain & ~0xFF00u) | (uint32_t)hatch << 8;
                    uint16_t sum = frRead(fr, party + 28, 2);
                    sum = sum - (plain & 0xFFFF) - (plain >> 16) + (changed & 0xFFFF) + (changed >> 16);
                    frWrite(fr, word, changed ^ key, 4), frWrite(fr, party + 28, sum, 2);
                }
            }
        }
        char sp[2][13] = {"-", "-"}, line[256], want[13] = "-", parent[13] = "-";
        for (int k = 0; k < 2; k++)
            if (dc.species[k]) frSpeciesName(fr, dc.species[k], sp[k]);
        if (b.breedFor) frSpeciesName(fr, b.breedFor, want), frSpeciesName(fr, b.breedParent, parent);
        snprintf(line, sizeof line, "breed %s from %s, step %d%s | Day Care: %s, %s%s | party %d, eggs %d", want, parent, b.breedStep,
                 b.breedActive ? " (under way)" : "", sp[0], sp[1], dc.egg ? ", egg waiting" : "", s.partyCount, eggs);
        if (strcmp(line, last)) printf("%8ld %s\n", f, line), strcpy(last, line);
        if (cycles >= 0 && f % 3600 == 0) printf("%8ld   egg cycles left %d, at %s (%d,%d)\n", f, cycles, frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y);
        char goal[200];
        snprintf(goal, sizeof goal, "%s · %s", b.goal, b.why);
        if (strncmp(goal, lastGoal, 50) && !strstr(goal, "Read on")) printf("%8ld   %s [%s (%d,%d)]\n", f, goal, frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y), strcpy(lastGoal, goal);
        if (eggs) hadEgg = true;
        if (hadEgg && !eggs && !hatched) {
            hatched = true, hatchedAt = f;
            int now = 0;
            for (int n = 1; n <= DEX_KANTO; n++) now += frOwned(fr, n);
            printf("%8ld HATCHED: party", f);
            for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
            printf("; Pokédex %d -> %d\n", start, now);
        }
        bool parentThere = false;
        for (int k = 0; k < 2; k++) parentThere |= dc.species[k] && frNational(fr, dc.species[k]) != dexTable(fr)->ditto;
        if (stopHatched && hatched && !parentThere && f - hatchedAt > 1200 && s.overworld && !s.locked) break; /* (the scene over) */
    }
    FRState s;
    frState(fr, &s);
    int end = 0;
    for (int n = 1; n <= DEX_KANTO; n++) end += frOwned(fr, n);
    printf("END on %s (%d,%d): Pokédex (Kanto) %d -> %d; party:", frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y, start, end);
    for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
    printf("\n");
    if (argc > 3) frSaveState(fr, argv[3]);
}
