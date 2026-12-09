// unique state: the League's three unique ones the bot would plan now (bot.c's planUnique), how long that took, and the
// League's floor (the level the plan wants everyone at) for the party as it stands and for the party with them in place of
// those that aren't free. TAKEN=party: as if the fleet's other runs carried this party's every family; TAKENNAT=21,102,1:
// those families too. LG=1 STARTER=n as for play.
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int floorOf(FR *fr, const FRState *s, const int *trainers, int count) {
    int tough[5] = {0}, bag[3] = {1999, 1999, 1999};
    int top = 0, species[6], levels[6];
    for (int i = 0, n = frTrainerParty(fr, trainers[count - 1], species, levels); i < n; i++) top = levels[i] > top ? levels[i] : top;
    return teamFloor(fr, s, trainers, tough, count, top + 5, 0, bag, 3);
}

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 2 || !frLoadState(fr, argv[1])) return 1;
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    FRState s;
    frState(fr, &s);
    if (getenv("TAKEN"))
        for (int i = 0; i < s.partyCount; i++) {
            int fam = dexFamily(fr, frNational(fr, s.party[i].speciesId));
            if (fam > 0 && fam < 387) b.taken[fam >> 3] |= 1 << (fam & 7);
        }
    for (char *n = getenv("TAKENNAT"), *end; n && *n; n = *end ? end + 1 : end) {
        int fam = dexFamily(fr, (int)strtol(n, &end, 10));
        if (fam > 0 && fam < 387) b.taken[fam >> 3] |= 1 << (fam & 7);
        if (end == n) break;
    }
    clock_t t0 = clock();
    botPlanUnique(&b, fr);
    printf("planned in %.2f s:", (double)(clock() - t0) / CLOCKS_PER_SEC);
    for (int k = 0; k < 3; k++) {
        char name[16] = "";
        if (b.claim[k]) frSpeciesName(fr, b.uniqueSpecies[k], name), printf(" %s Lv %d%s", name, b.uniqueLevel[k], b.uniqueWild >> k & 1 ? " (wild)" : "");
    }
    printf("; the plan's League floor for the six: %d\n", b.uniqueFloor);
    /* the League's floor: the party, then with the planned ones in for those that aren't free (lowest first) */
    int trainers[5], count = 0;
    const char *E4[4] = {"PokemonLeague_LoreleisRoom_EventScript_Lorelei", "PokemonLeague_BrunosRoom_EventScript_Bruno",
                         "PokemonLeague_AgathasRoom_EventScript_Agatha", "PokemonLeague_LancesRoom_EventScript_Lance"};
    for (int k = 0; k < 4; k++) trainers[count++] = frTrainerId(fr, frSym(fr, E4[k]));
    static const int ACE[3] = {6, 3, 9};
    trainers[count] = 438;
    for (int id = 438; id < 441; id++) {
        int species[6], levels[6];
        for (int i = 0, n = frTrainerParty(fr, id, species, levels); i < n; i++)
            if (species[i] == ACE[b.starter % 3]) trainers[count] = id;
    }
    count++;
    printf("party:");
    for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
    t0 = clock();
    printf("; League floor %d (%.2f s)\n", floorOf(fr, &s, trainers, count), (double)(clock() - t0) / CLOCKS_PER_SEC);
    FRState with = s;
    for (int k = 0; k < 3; k++) {
        if (!b.claim[k]) continue;
        bool in = false;
        for (int i = 0; i < with.partyCount; i++) in |= dexFamily(fr, frNational(fr, with.party[i].speciesId)) == b.claim[k];
        if (in) continue;
        int out = -1; /* the lowest that isn't planned or free */
        for (int i = 0; i < with.partyCount; i++) {
            int fam = dexFamily(fr, frNational(fr, with.party[i].speciesId));
            bool planned = fam == b.claim[0] || fam == b.claim[1] || fam == b.claim[2];
            if (!planned && (out < 0 || with.party[i].level < with.party[out].level)) out = i;
        }
        if (out < 0) continue;
        FRMon m = {0};
        m.speciesId = b.uniqueSpecies[k], m.level = b.uniqueLevel[k];
        teamWildMoves(fr, m.speciesId, m.level, m.moves);
        frSpeciesName(fr, m.speciesId, m.species);
        with.party[out] = m;
    }
    printf("with them:");
    for (int i = 0; i < with.partyCount; i++) printf(" %s %d", with.party[i].species, with.party[i].level);
    printf("; League floor %d\n", floorOf(fr, &with, trainers, count));
}
