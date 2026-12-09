// floor state: the party (healed, as the plan sizes it up) and the League floor the bot would want before its first go
// (bot.c's leagueFloor: everyone at that level wins each of the Elite Four and the Champion with margin, luck against it
// too). LG=1 for LeafGreen, STARTER=n (the Champion's team follows it).
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 2 || !fr || !frLoadState(fr, argv[1])) return 1;
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    FRState s;
    frState(fr, &s);
    printf("party:");
    for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
    printf("\nleague floor: %d\n", botLeagueFloor(&b, fr));
    return 0;
}
