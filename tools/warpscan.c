// warpscan <state>: every map's warps by tile behavior; the odd ones (not 0x60-0x6F, 0x71) listed
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || !frLoadState(fr, argv[1])) return 1;
    static FRMap m; int count[512] = {0};
    for (int g = 0; g < 43; g++) for (int n = 0; n < 256; n++) {
        if (!frMapAt(fr, g, n, &m)) break;
        for (int i = 0; i < m.warpCount; i++) {
            int x = m.warps[i].x, y = m.warps[i].y;
            if (x < 0 || y < 0 || x >= m.width || y >= m.height) { count[511]++; continue; }
            int b = m.behavior[y * m.width + x]; count[b]++;
            if (!(b >= 0x60 && b <= 0x6F) && b != 0x71) printf("%s (%d,%d) behavior 0x%02x -> %d.%d\n", frMapLabel(fr, g, n), x, y, b, m.warps[i].group, m.warps[i].num);
        }
    }
    for (int b = 0; b < 512; b++) if (count[b]) printf("behavior 0x%02x: %d warps\n", b, count[b]);
}
