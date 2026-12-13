// dex [state]: the Pokédex table (LG=1 for LeafGreen's): every source of each Kanto species and what opens it; with a
// state, the plan for it as that game stands (TABLE=1 prints the table too). CARDS=folder SLOT=n: as the fleet's run n (1-6),
// knowing what the other runs' saves there (run-NN.state) would put on their cards
#include "fleet.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc > 1) frLoadState(fr, argv[1]);
    const DexTable *t = dexTable(fr);
    if (argc < 2 || getenv("TABLE")) {
        printf("%s: %d sources\n", t->game, t->count);
        for (int s = 1; s <= DEX_KANTO; s++) {
            char name[13];
            frSpeciesName(fr, s, name);
            printf("#%03d %s%s\n", s, name, t->breeds[s] ? "" : " (doesn't breed)");
            for (int i = 0; i < t->count; i++) {
                const DexSource *x = &t->sources[i];
                if (x->species != s) continue;
                char where[64] = "", from[13] = "", need[160] = "";
                if (x->map >= 0) worldPretty(frMapLabel(fr, x->map >> 8, x->map & 255), where, sizeof where);
                if (x->from) frSpeciesName(fr, x->from, from);
                for (int b = 0, n = 0; b < DEX_NEEDS; b++)
                    if (x->need >> b & 1) n += snprintf(need + n, sizeof need - n, "%s%s", n ? ", " : "", dexNeedName(b));
                printf("    %-10s %s%s", dexHowName(x->how), where, x->choice ? " (one of a set)" : "");
                if (dexWild(x->how)) printf(" %d%% Lv %d-%d", x->percent, x->minLevel, x->maxLevel);
                if (x->how == DEX_TRADE) printf(" for %s", from);
                if (x->how == DEX_EVOLVE) printf("from %s, method %d (%d)", from, x->method, x->param);
                if (x->how == DEX_PRIZE) printf(" %d coins", x->param);
                if (x->how == DEX_FOSSIL) { char it[16]; frItemName(fr, x->param, it); printf(" from the %s", it); }
                printf("%s%s%s\n", need[0] ? "  [" : "", need, need[0] ? "]" : "");
            }
        }
        const DexTable *o = dexOther(fr);
        printf("the other game's table: %s\n", o ? o->game : "not found");
    }
    if (argc < 2) return 0;
    if (getenv("SLOT")) dexSlot(atoi(getenv("SLOT")) - 1);
    if (getenv("CARDS")) printf("cards: %d runs\n", fleetShareFrom(fr, getenv("CARDS"), getenv("SLOT") ? atoi(getenv("SLOT")) - 1 : 0));
    DexPlan p;
    dexPlan(fr, NULL, &p);
    int from, how, made = dexProvide(fr, &from, &how); /* (what it makes for the fleet: FR_DEBUG_PROVIDE=1 lists what it could) */
    if (getenv("CARDS")) printf("provide #%03d (how %d, from #%03d)\n", made, how, from);
    for (int a = 0; a < DEX_ACTIONS; a++) printf("%s %d%s", dexActionName(a), p.counts[a], a + 1 < DEX_ACTIONS ? ", " : "\n");
    for (int s = 1; s <= DEX_KANTO; s++) {
        char name[13];
        frSpeciesName(fr, s, name);
        if (p.e[s].action == DEX_OWNED && !getenv("ALL")) continue;
        printf("#%03d %-10s %-6s %s", s, name, dexActionName(p.e[s].action), p.e[s].text);
        const DexSource *open = NULL; /* left for later though it's out there now, rarely: what the old rule would have hunted */
        for (int i = 0; i < t->count; i++)
            if (t->sources[i].species == s && dexWild(t->sources[i].how) && t->sources[i].how != DEX_ROCK_SMASH && dexOpen(fr, t->sources[i].need) && (!open || t->sources[i].percent > open->percent))
                open = &t->sources[i];
        if (open && p.e[s].action >= DEX_GET) {
            char where[64];
            worldPretty(frMapLabel(fr, open->map >> 8, open->map & 255), where, sizeof where);
            printf("   [open now: %s %s %d%%]", where, dexHowName(open->how), open->percent);
        }
        printf("\n");
    }
}
