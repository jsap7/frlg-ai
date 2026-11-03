// amap state game label: the planner's areas on a map (letters by area; '.' a wall), then elevations
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    bool lg = !strcmp(argv[2], "leafgreen");
    FR *fr = lg ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!frLoadState(fr, argv[1])) return 1;
    int g, n; frFindMap(fr, argv[3], &g, &n);
    static FRMap m; frMapAt(fr, g, n, &m);
    for (int y = 0; y < m.height; y++) {
        for (int x = 0; x < m.width; x++) { int a = worldArea(fr, g << 8 | n, x, y, false); putchar(a ? "abcdefghijklmnopqrstuvwxyz0123456789"[(a - 1) % 36] : '.'); }
        printf("   ");
        for (int x = 0; x < m.width; x++) putchar("0123456789ABCDEF"[m.elevation[y * m.width + x]]);
        printf("   ");
        for (int x = 0; x < m.width; x++) { int i = y * m.width + x; bool warp = false; for (int k = 0; k < m.warpCount; k++) warp |= m.warps[k].x == x && m.warps[k].y == y; putchar(warp ? 'W' : m.wall[i] ? '#' : m.water[i] ? '~' : '.'); }
        putchar('\n');
    }
}
