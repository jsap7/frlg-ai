// unshiny folder id...: clears the shinies kept in those games' records (ones counted from data that wasn't a wild
// Pokémon's: see stats.c's battleStart). Stop the fleet first.
#include "stats.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    static StatsGame g;
    for (int i = 2; i < argc; i++) {
        if (!statsRead(argv[1], atoi(argv[i]), &g)) return printf("game %s: couldn't read\n", argv[i]), 1;
        printf("game %d: %d shin%s cleared\n", g.id, g.shinyCount, g.shinyCount == 1 ? "y" : "ies");
        g.shinyCount = 0;
        if (!statsSave(&g, argv[1])) return printf("game %d: couldn't save\n", g.id), 1;
    }
    return 0;
}
