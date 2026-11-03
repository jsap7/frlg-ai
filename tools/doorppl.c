// doorppl state: people (not trainers, not obstacles already) standing still right beside a working warp
#include "fr.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || !frLoadState(fr, argv[1])) return 1;
    static FRMap m;
    for (int g = 0; g < 43; g++) for (int n = 0; n < 256; n++) {
        if (!frMapAt(fr, g, n, &m)) break;
        for (int t = 0; t < m.templateCount; t++) {
            int x = m.templates[t].x, y = m.templates[t].y;
            if (m.templates[t].trainerType || !frStanding(m.templates[t].movement) || worldObstacle(fr, m.templates[t].script)) continue;
            for (int i = 0; i < m.warpCount; i++) {
                int wx = m.warps[i].x, wy = m.warps[i].y;
                if (wx < 0 || wy < 0 || wx >= m.width || wy >= m.height || abs(wx - x) + abs(wy - y) != 1) continue;
                int b = m.behavior[wy * m.width + wx];
                if (!(b >= 0x60 && b <= 0x6F) && b != 0x71) continue;
                int open = 0; /* other ways onto the warp */
                for (int d = 0; d < 4; d++) { int ax = wx + (int[]){0,0,-1,1}[d], ay = wy + (int[]){1,-1,0,0}[d]; if ((ax != x || ay != y) && ax >= 0 && ay >= 0 && ax < m.width && ay < m.height && !m.wall[ay * m.width + ax]) open++; }
                printf("%s (%d,%d) %s flag %x(%d) warp (%d,%d) b%02x -> %d.%d, other ways on %d\n", frMapLabel(fr, g, n), x, y, frSymName(fr, m.templates[t].script) ?: "-", m.templates[t].flag, m.templates[t].flag ? frFlag(fr, m.templates[t].flag) : -1, wx, wy, b, m.warps[i].group, m.warps[i].num, open);
            }
        }
    }
}
