// six state trainer|MapLabel_EventScript_X cap: the six teamChoose takes from the party and every PC box against that
// trainer, everyone raised to the cap (Cut, Surf and Strength kept if anyone knows them)
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 4 || !frLoadState(fr, argv[1])) return 1;
    int trainer = atoi(argv[2]);
    if (!trainer) trainer = frTrainerId(fr, frSym(fr, argv[2])) > 0 ? frTrainerId(fr, frSym(fr, argv[2])) : frScriptTrainer(fr, frSym(fr, argv[2]));
    FRState s;
    frState(fr, &s);
    static FRStored stored[420];
    static FRMon have[426];
    int n = 0, count = frStored(fr, stored, 420), out[6], hms[3] = {15, 57, 70};
    for (int i = 0; i < s.partyCount; i++) have[n++] = s.party[i];
    for (int i = 0; i < count; i++) {
        FRMon *m = &have[n++];
        memset(m, 0, sizeof *m);
        m->speciesId = stored[i].speciesId, m->level = stored[i].level;
        memcpy(m->moves, stored[i].moves, sizeof m->moves), memcpy(m->species, stored[i].species, sizeof m->species);
    }
    FRTrainerMon team[6];
    printf("trainer %d, %d of theirs\n", trainer, frTrainerTeam(fr, trainer, team));
    clock_t t0 = clock();
    int k = teamChoose(fr, have, n, s.partyCount, &trainer, 1, atoi(argv[3]), hms, 3, NULL, 0, NULL, out);
    printf("%d candidates, %.2f s:\n", n, (double)(clock() - t0) / CLOCKS_PER_SEC);
    for (int i = 0; i < k; i++) printf("  %s Lv %d (%s)\n", have[out[i]].species, have[out[i]].level, out[i] < s.partyCount ? "party" : "PC");
}
