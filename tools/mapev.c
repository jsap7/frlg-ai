// mapev state label: a map's people, coord triggers and warps, with script names and areas
#include "fr.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    int g, n; frFindMap(fr, argv[2], &g, &n);
    static FRMap m; frMapAt(fr, g, n, &m);
    int map = g << 8 | n;
    for (int t = 0; t < m.templateCount; t++) printf("person (%d,%d) mv %d flag %x(%d) %s area %d\n", m.templates[t].x, m.templates[t].y, m.templates[t].movement, m.templates[t].flag, m.templates[t].flag ? frFlag(fr, m.templates[t].flag) : -1, frSymName(fr, m.templates[t].script) ?: "-", worldArea(fr, map, m.templates[t].x, m.templates[t].y, true));
    for (int i = 0; i < m.coordCount; i++) printf("coord (%d,%d) active %d %s area %d\n", m.coords[i].x, m.coords[i].y, m.coords[i].active, frSymName(fr, m.coords[i].script) ?: "-", worldArea(fr, map, m.coords[i].x, m.coords[i].y, true));
    for (int i = 0; i < m.warpCount; i++) printf("warp (%d,%d) b%02x -> %s area %d\n", m.warps[i].x, m.warps[i].y, m.behavior[m.warps[i].y * m.width + m.warps[i].x], frMapLabel(fr, m.warps[i].group, m.warps[i].num), worldArea(fr, map, m.warps[i].x, m.warps[i].y, true));
}
