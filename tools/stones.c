// stones: where each evolution stone (and a few useful items) can be had in this game: item balls on the maps (and what each map
// is), hidden items, and what a Mart sells. LG=1 for LeafGreen.
#include "fleet.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    (void)argc, (void)argv;
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr) return 1;
    static const char *NAMES[] = {"MOON STONE", "FIRE STONE", "WATER STONE", "THUNDERSTONE", "LEAF STONE", "SUN STONE", "EVERSTONE", "RARE CANDY"};
    static int ids[8];
    for (int i = 0; i < 8; i++) ids[i] = frItemId(fr, NAMES[i]);
    static FRMap m;
    for (int g = 0; g < 43; g++)
        for (int n = 0; n < 256; n++) {
            const char *label = frMapLabel(fr, g, n);
            if (!label[0] || !strncmp(label, "gMapGroup", 9)) break;
            if (!frMapAt(fr, g, n, &m)) continue;
            for (int i = 0; i < m.templateCount; i++) {
                int item = frScriptItem(fr, m.templates[i].script);
                for (int k = 0; item > 0 && k < 8; k++)
                    if (item == ids[k]) printf("%-13s ball    %s (%d,%d) flag 0x%X\n", NAMES[k], label, m.templates[i].x, m.templates[i].y, m.templates[i].flag);
            }
            for (int i = 0; i < m.signCount; i++)
                if (m.signs[i].kind == 7)
                    for (int k = 0; k < 8; k++)
                        if ((int)(m.signs[i].script & 0xFFFF) == ids[k]) printf("%-13s hidden  %s (%d,%d)\n", NAMES[k], label, m.signs[i].x, m.signs[i].y);
            uint32_t roots[256];
            int r = 0;
            for (int i = 0; i < m.templateCount; i++) roots[r++] = m.templates[i].script;
            r += frMapScripts(fr, g, n, roots + r, 256 - r);
            for (int i = 0; i < r; i++) {
                uint32_t root = roots[i];
                frScriptEach(fr, root, ^(uint32_t a, int op) {
                    if (op == 0x86) /* pokemart */
                        for (uint32_t p = frRead(fr, a + 1, 4), k = 0; p >> 24 == 8 && k < 32 && frRead(fr, p, 2); p += 2, k++)
                            for (int q = 0; q < 8; q++)
                                if ((int)frRead(fr, p, 2) == ids[q]) printf("%-13s mart    %s\n", NAMES[q], label);
                    if (op == 0x1A && frRead(fr, a + 1, 2) == 0x8000 && root != 0) {
                        int item = frRead(fr, a + 3, 2);
                        for (int q = 0; q < 8; q++)
                            if (item == ids[q] && frScriptItem(fr, root) != item) printf("%-13s script  %s (a gift or a prize)\n", NAMES[q], label);
                    }
                });
            }
        }
    return 0;
}
