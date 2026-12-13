// cards folder: what the fleet's cards say, from a folder of its saves (run-NN.state and run-NN.txt): each run's game, Hall of
// Fame and Pokédex, then each Kanto species some Champion lacks: how many the runs hold to lend (party, and after the Hall of
// Fame the PC and the Day Care, but not its Ditto; of Kadabra, Machoke, Graveler and Haunter only what a loan could take: see fleetCopies), and whose.
// "none held" is what no loan can deliver: what the fleet has to make or catch.
// ALL=1: every species, lacked or not.
#include "fleet.h"
#include "living.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    static const char *roms[2] = {"1636 - Pokemon Fire Red (U)(Squirrels).gba", "Pokemon - Leaf Green Version (U) (V1.1).gba"};
    if (argc < 2) return fprintf(stderr, "cards folder\n"), 1;
    static uint8_t copies[FLEET_MAX][DEX_KANTO + 1];
    static bool owned[FLEET_MAX][DEX_KANTO + 1], champion[FLEET_MAX], here[FLEET_MAX];
    int game[FLEET_MAX] = {0};
    char names[DEX_KANTO + 1][13] = {{0}};
    for (int j = 0; j < FLEET_MAX; j++) {
        char path[600];
        int attempt, starter;
        unsigned seed;
        snprintf(path, sizeof path, "%s/run-%02d.txt", argv[1], j + 1);
        FILE *file = fopen(path, "r");
        bool ok = file && fscanf(file, "%d %d %u %d", &attempt, &starter, &seed, &game[j]) >= 4;
        if (file) fclose(file);
        if (!ok) continue;
        FR *fr = frOpen(roms[game[j] & 1], GAMES[game[j] & 1].symbols);
        snprintf(path, sizeof path, "%s/run-%02d.state", argv[1], j + 1);
        if (!fr || !frLoadState(fr, path)) continue;
        here[j] = true, champion[j] = frFlag(fr, 0x82C);
        dexForget(fr), livingForget(fr); /* (frOpen may hand back the last run's address, at frame 0 again: what's cached for it is not this game's) */
        fleetCopies(fr, copies[j]);
        int count = 0;
        for (int n = 1; n <= DEX_KANTO; n++) count += owned[j][n] = frOwned(fr, n);
        for (int n = 1; n <= DEX_KANTO && !names[DEX_KANTO][0]; n++) frSpeciesName(fr, n, names[n]);
        printf("run %d: %s, %s, Pokédex %d\n", j + 1, GAMES[game[j] & 1].name, champion[j] ? "Champion" : "before the Hall of Fame", count);
        dexForget(fr), livingForget(fr);
        frClose(fr);
    }
    int unheld = 0;
    for (int n = 1; n < DEX_KANTO; n++) {
        char lackers[64] = "", holders[96] = "";
        int held = 0, l = 0, h = 0;
        for (int j = 0; j < FLEET_MAX; j++) {
            if (!here[j]) continue;
            if (champion[j] && !owned[j][n]) l += snprintf(lackers + l, sizeof lackers - l, "%s%d", l ? "," : "", j + 1);
            if (copies[j][n]) h += snprintf(holders + h, sizeof holders - h, copies[j][n] > 1 ? "%s%d (%d)" : "%s%d", h ? ", " : "", j + 1, copies[j][n]), held += copies[j][n];
        }
        if (!lackers[0] && !getenv("ALL")) continue; /* ALL=1: every species */
        printf("#%03d %-10s lacked by %-10s %s%s\n", n, names[n], lackers, held ? "held by " : "none held", holders);
        unheld += !held;
    }
    printf("%d lacked with none held\n", unheld);
    return 0;
}
