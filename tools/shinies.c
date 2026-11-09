// shinies folder: every game's shinies in a stats folder (states/fleet/stats): run, attempt, species, caught, where
#include "fr.h"
#include "stats.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    if (argc < 2) return 1;
    FR *fr = frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    int *ids, count = statsList(argv[1], &ids);
    static StatsGame g;
    for (int i = 0; i < count; i++) {
        if (!statsRead(argv[1], ids[i], &g)) continue;
        for (int k = 0; k < g.shinyCount && k < STATS_SHINIES; k++) {
            char name[16] = "?";
            if (fr) frSpeciesName(fr, g.shinies[k].species, name);
            printf("game %d run %d attempt %d end %d: %s (#%d) %s on map %d.%d\n", g.id, g.slot + 1, g.attempt, g.end, name, g.shinies[k].species,
                   g.shinies[k].caught ? "caught" : "got away", g.shinies[k].map >> 8, g.shinies[k].map & 255);
        }
    }
    return 0;
}
