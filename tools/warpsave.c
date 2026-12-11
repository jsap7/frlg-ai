// warpsave in.state Map x y out.state (LG=1): the player put on a tile of a map as the game's own warp does it (a script's warp command, run as exam.c
// runs one), then saved: a save at a place the bot would take hours to walk to, for a scenario that starts there (the Mt. Ember summit, beside Moltres)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>

static void runScript(FR *fr, uint32_t script) { /* as the game runs a step's or a talk's (ScriptContext_SetupScript) */
    uint32_t ctx = frSym(fr, "sGlobalScriptContext");
    frWrite(fr, ctx + 0, 0, 1), frWrite(fr, ctx + 1, 1, 1), frWrite(fr, ctx + 8, script, 4);
    frWrite(fr, ctx + 0x5C, frSym(fr, "gScriptCmdTable"), 4), frWrite(fr, ctx + 0x60, frSym(fr, "gScriptCmdTableEnd"), 4);
    frWrite(fr, frSym(fr, "sGlobalScriptContextStatus"), 0, 1), frWrite(fr, frSym(fr, "sLockFieldControls"), 1, 1);
}

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 6 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "warpsave in.state Map x y out.state\n"), 1;
    int g, n, x = atoi(argv[3]), y = atoi(argv[4]);
    if (!frFindMap(fr, argv[2], &g, &n)) return fprintf(stderr, "no map %s\n", argv[2]), 1;
    uint32_t buf = frSym(fr, "gStringVar4") + 0x300; /* warp, waitstate, releaseall, end */
    uint8_t s[] = {0x39, (uint8_t)g, (uint8_t)n, 0xFF, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8), 0x27, 0x6B, 0x02};
    for (unsigned i = 0; i < sizeof s; i++) frWrite(fr, buf + i, s[i], 1);
    runScript(fr, buf);
    for (int i = 0; i < 60; i++) {
        frRun(fr, 0, 10);
        FRState st;
        frState(fr, &st);
        if (st.mapGroup == g && st.mapNum == n && st.overworld && !st.locked) {
            frRun(fr, 0, 30);
            frState(fr, &st);
            printf("at %s (%d,%d)\n", argv[2], st.x, st.y);
            return frSaveState(fr, argv[5]) ? 0 : 1;
        }
    }
    return fprintf(stderr, "couldn't get there\n"), 1;
}
