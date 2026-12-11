// living folder: what each run of a folder of the fleet's saves (run-NN.state, run-NN.txt) holds of the living dex (living.h): every Kanto
// species (not Mew) in the party or the PC, one each. Per run: how many are held, then each species still to get and how the plan gets it
// (caught in the wild with its odds, hatched from a family member held, evolved from the one before, a seed from another run, a
// one-off), and each spare held. ALL=1: every species. Also CARDS-free: the plan for a run alone.
#include "fleet.h"
#include "living.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    static const char *roms[2] = {"1636 - Pokemon Fire Red (U)(Squirrels).gba", "Pokemon - Leaf Green Version (U) (V1.1).gba"};
    static const char *HOW[] = {"", "catch", "hatch", "evolve", "seed", "one-off", "GONE"};
    if (argc < 2) return fprintf(stderr, "living folder\n"), 1;
    static int union_[DEX_SPECIES], runs = 0;
    for (int j = 0; j < FLEET_MAX; j++) {
        char path[600];
        int attempt, starter, game = 0;
        unsigned seed;
        snprintf(path, sizeof path, "%s/run-%02d.txt", argv[1], j + 1);
        FILE *file = fopen(path, "r");
        bool ok = file && fscanf(file, "%d %d %u %d", &attempt, &starter, &seed, &game) >= 4;
        if (file) fclose(file);
        if (!ok) continue;
        FR *fr = frOpen(roms[game & 1], GAMES[game & 1].symbols);
        snprintf(path, sizeof path, "%s/run-%02d.state", argv[1], j + 1);
        if (!fr || !frLoadState(fr, path)) continue;
        frRun(fr, 0, 2);
        const DexTable *t = dexTable(fr);
        int held[DEX_SPECIES];
        uint8_t wild[DEX_SPECIES];
        livingHeld(fr, held);
        dexWildOdds(fr, wild);
        (void)t;
        dexForget(fr), livingForget(fr); /* (frOpen may hand back the last run's address: its plan isn't this one's) */
        dexNow(fr); /* (the plan stores the living one, with the one-off ways) */
        const Living *plan = livingNow(fr);
        static Living lv;
        lv = *plan;
        if (getenv("EMPTY")) { /* EMPTY=1: as if it held nothing but two Dittos (what a Champion with a bare PC would plan, with what's open as it is) */
            memset(held, 0, sizeof held);
            held[t->ditto] = 2;
            static uint8_t none[DEX_SPECIES];
            livingPlan(t, held, wild, none, none, &lv);
        }
        int owned = 0, kinds[8] = {0};
        for (int s = 1; s <= 150; s++) owned += frOwned(fr, s);
        for (int s = 1; s < DEX_SPECIES; s++)
            if (lv.make[s] > 0) kinds[lv.how[s]] += lv.make[s];
        printf("run %d: %s, Hall of Fame %d, Pokédex %d/150, living %d/150 (%s)\n", j + 1, GAMES[game & 1].name, frFlag(fr, 0x82C), owned, lv.have,
               livingOn(fr) ? "on" : "off");
        printf("  to get: %d catches, %d eggs, %d evolutions, %d seeds, %d one-offs, %d gone\n", kinds[LV_CATCH], kinds[LV_HATCH], kinds[LV_EVOLVE], kinds[LV_SEED], kinds[LV_ONEOFF],
               kinds[LV_GONE]);
        for (int s = 1; s < DEX_SPECIES; s++) {
            if (lv.make[s] <= 0 && !getenv("ALL")) continue;
            if (lv.keep[s] == 0 && lv.held[s] == 0) continue;
            char name[13], from[13] = "";
            frSpeciesName(fr, s, name);
            if (lv.from[s]) frSpeciesName(fr, lv.from[s], from);
            printf("  #%03d %-10s held %d keep %d  %s%s%s%s", s, name, lv.held[s], lv.keep[s], lv.make[s] > 0 ? HOW[lv.how[s]] : "", lv.from[s] ? " from " : "", from, "");
            if (lv.how[s] == LV_CATCH && lv.make[s] > 0) printf(" (%d%%)", wild[s]);
            printf("\n");
        }
        printf("  legendaries:");
        FRState st;
        frState(fr, &st);
        for (int i = 0; i < 5; i++) {
            static const int L[5] = {144, 145, 146, 150, 143};
            char name[13];
            frSpeciesName(fr, L[i], name);
            printf(" %s held %d, %s;", name, held[L[i]], dexStaticLeft(fr, L[i], st.mapGroup << 8 | st.mapNum) ? "still on its map" : "gone");
        }
        printf("\n");
        for (int s = 1; s < DEX_SPECIES; s++) union_[s] += held[s];
        runs++;
        if (j + 1 == FLEET_MAX || 1) {
            FR *keep = fr;
            (void)keep;
        }
        frClose(fr);
    }
    printf("held by no run at all (of %d):", runs);
    FR *names = frOpen(roms[0], GAMES[0].symbols);
    for (int s = 1; s <= 150; s++)
        if (!union_[s]) {
            char name[13] = "?";
            if (names) frSpeciesName(names, s, name);
            printf(" %s", name);
        }
    printf("\n");
    return 0;
}
