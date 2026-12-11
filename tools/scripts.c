// scripts [state]: the commands of each gift's and in-game trade's script (and a few one-offs'), as the table has them, with the flags they
// check and set (0x2B checkflag, 0x29 setflag), so what says one's been done can be told. With a state (LG=1), whether the game would
// still give it (frScriptGives) as the flags stand. LG=1 for LeafGreen.
#include "fleet.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr) return 1;
    if (argc > 1 && !frLoadState(fr, argv[1])) return 1;
    if (getenv("SYM")) { /* SYM=CeladonCity_GameCorner_PrizeRoom_EventScript_ChoosePrizeMon: every command of that script and what it jumps to */
        uint32_t a0 = frSym(fr, getenv("SYM"));
        frScriptEach(fr, a0, ^(uint32_t a, int op) {
            const char *sym = op >= 0x04 && op <= 0x07 ? frSymName(fr, frRead(fr, a + (op >= 0x06 ? 2 : 1), 4)) : NULL;
            printf("%08X op %02X  %02X %02X %02X %02X %02X %02X %s\n", a, op, (unsigned)frRead(fr, a + 1, 1), (unsigned)frRead(fr, a + 2, 1), (unsigned)frRead(fr, a + 3, 1),
                   (unsigned)frRead(fr, a + 4, 1), (unsigned)frRead(fr, a + 5, 1), (unsigned)frRead(fr, a + 6, 1), sym ? sym : "");
        });
        return 0;
    }
    const DexTable *t = dexTable(fr);
    for (int i = 0; i < t->count; i++) {
        const DexSource *s = &t->sources[i];
        if ((s->how != DEX_GIFT && s->how != DEX_TRADE && s->how != DEX_FOSSIL && s->how != DEX_STATIC) || !s->script) continue;
        char name[13], from[13] = "", where[64] = "";
        frSpeciesName(fr, s->species, name);
        if (s->from) frSpeciesName(fr, s->from, from);
        if (s->map >= 0) worldPretty(frMapLabel(fr, s->map >> 8, s->map & 255), where, sizeof where);
        printf("#%03d %-10s %-6s %s%s%s  script %08X (%s)", s->species, name, dexHowName(s->how), where, s->how == DEX_TRADE ? " for " : "", from, s->script,
               frSymName(fr, s->script) ? frSymName(fr, s->script) : "?");
        if (argc > 1) printf("  gives now: %d", frScriptGives(fr, s->script));
        printf("\n");
        if (getenv("OPS")) {
            frScriptEach(fr, s->script, ^(uint32_t a, int op) {
                if (op == 0x2B || op == 0x29 || op == 0x2A || op == 0x79 || op == 0x04 || op == 0x05 || op == 0x06 || op == 0x07 || op == 0x16 || op == 0x21 || op == 0x25 || op == 0x26) {
                    const char *sym = frSymName(fr, frRead(fr, a + (op >= 0x06 && op <= 0x07 ? 2 : 1), 4));
                    printf("      %08X op %02X  %04X %04X %s\n", a, op, (unsigned)frRead(fr, a + 1, 2), (unsigned)frRead(fr, a + 3, 2),
                           (op >= 0x04 && op <= 0x07 && sym) ? sym : "");
                }
            });
        }
    }
    return 0;
}
