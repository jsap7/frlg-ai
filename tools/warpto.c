// warpto <state> <MapLabel> <x> <y> <out state> [setflag 0xNNN ...] [setvar 0xNNNN=v ...]: from an overworld state, runs a
// tiny script in RAM (warp there, waitstate, releaseall, end), waits for the map to load, and saves. For test setups only.
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int lg = getenv("LG") != NULL;
    FR *fr = frOpen(lg ? "Pokemon - Leaf Green Version (U) (V1.1).gba" : "1636 - Pokemon Fire Red (U)(Squirrels).gba", lg ? "data/pokeleafgreen_rev1.sym" : "data/pokefirered.sym");
    if (!frLoadState(fr, argv[1])) return 1;
    frRun(fr, 0, 30);
    int g, n; if (!frFindMap(fr, argv[2], &g, &n)) { fprintf(stderr, "no map\n"); return 1; }
    int x = atoi(argv[3]), y = atoi(argv[4]);
    uint32_t sb1 = frRead(fr, frSym(fr, "gSaveBlock1Ptr"), 4);
    for (int i = 6; i < argc; i++) {
        if (!strcmp(argv[i], "setflag") && i + 1 < argc) { int f = strtol(argv[++i], NULL, 0); frWrite(fr, sb1 + 0xEE0 + f / 8, frRead(fr, sb1 + 0xEE0 + f / 8, 1) | 1 << (f % 8), 1); }
        else if (!strcmp(argv[i], "clearflag") && i + 1 < argc) { int f = strtol(argv[++i], NULL, 0); frWrite(fr, sb1 + 0xEE0 + f / 8, frRead(fr, sb1 + 0xEE0 + f / 8, 1) & ~(1 << (f % 8)), 1); }
        else if (!strcmp(argv[i], "setvar") && i + 1 < argc) { int v, val; sscanf(argv[++i], "%i=%i", &v, &val); frWrite(fr, sb1 + 0x1000 + 2 * (v - 0x4000), val, 2); }
    }
    uint32_t buf = frSym(fr, "gStringVar4") + 0x300;
    uint8_t s[] = {0x39, (uint8_t)g, (uint8_t)n, 0xFF, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8), 0x27, 0x6B, 0x02};
    for (unsigned i = 0; i < sizeof s; i++) frWrite(fr, buf + i, s[i], 1);
    uint32_t ctx = frSym(fr, "sGlobalScriptContext");
    frWrite(fr, ctx + 0, 0, 1); frWrite(fr, ctx + 1, 1, 1); frWrite(fr, ctx + 8, buf, 4);
    frWrite(fr, ctx + 0x5C, frSym(fr, "gScriptCmdTable"), 4); frWrite(fr, ctx + 0x60, frSym(fr, "gScriptCmdTableEnd"), 4);
    frWrite(fr, frSym(fr, "sGlobalScriptContextStatus"), 0, 1); frWrite(fr, frSym(fr, "sLockFieldControls"), 1, 1);
    for (int i = 0; i < 40; i++) { frRun(fr, 0, 10); FRState st; frState(fr, &st); if (st.mapGroup == g && st.mapNum == n && st.overworld && !st.locked) break; }
    frRun(fr, 0, 30);
    FRState st; frState(fr, &st);
    printf("now %s (%d,%d) overworld %d locked %d\n", frMapLabel(fr, st.mapGroup, st.mapNum), st.x, st.y, st.overworld, st.locked);
    static FRMap m; frMap(fr, &m);
    for (int i = 0; i < m.liveCount; i++) printf("  live obj %d at (%d,%d)\n", m.live[i].localId, m.live[i].x, m.live[i].y);
    frSaveState(fr, argv[5]);
}
