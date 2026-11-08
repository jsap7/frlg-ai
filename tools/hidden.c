// hidden state [ITEM NAME]: every hidden item in the game (bg events, kind 7): map, tile, item, its flag (0x3E8 + id) and whether found
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 2 || !frLoadState(fr, argv[1])) return 1;
    static FRMap m;
    for (int g = 0; g < 43; g++)
        for (int n = 0; n < 256; n++) {
            const char *label = frMapLabel(fr, g, n);
            if (!label || !label[0] || !strncmp(label, "gMapGroup", 9)) break;
            if (!frMapAt(fr, g, n, &m)) continue;
            for (int i = 0; i < m.signCount; i++) {
                if (getenv("KINDS")) { printf("%s kind %d script %#x\n", label, m.signs[i].kind, m.signs[i].script); continue; }
                if (m.signs[i].kind != 7) continue;
                int item = m.signs[i].script & 0xFFFF, id = (m.signs[i].script >> 16) & 0xFF, under = m.signs[i].script >> 31;
                char name[32] = "?";
                if (item > 0 && item < 375) frItemName(fr, item, name);
                if (argc > 2 && strcmp(name, argv[2])) continue;
                printf("%s (%d,%d) %s flag %#x %s%s\n", label, m.signs[i].x, m.signs[i].y, name, 0x3E8 + id, frFlag(fr, 0x3E8 + id) ? "found" : "there", under ? " underfoot" : "");
            }
        }
    return 0;
}
