// plan state trainer|MapLabel_EventScript_X [cap]: the team plan against that trainer (team.h), for the party as it stands,
// and who'd train for it (up to the cap) if it isn't ready
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 3 || !frLoadState(fr, argv[1])) return 1;
    int trainer = atoi(argv[2]);
    if (!trainer) trainer = frTrainerId(fr, frSym(fr, argv[2])) > 0 ? frTrainerId(fr, frSym(fr, argv[2])) : frScriptTrainer(fr, frSym(fr, argv[2]));
    FRState s;
    frState(fr, &s);
    FRTrainerMon team[6];
    int m = frTrainerTeam(fr, trainer, team);
    char name[32];
    frTrainerName(fr, trainer, name);
    TeamPlan p;
    teamPlan(fr, &s, trainer, 101, -1, &p);
    printf("%s (%d): %s, %s; lead %s; margin %.0f%%, %d down, score %.1f\n", name, trainer, p.win ? "a win" : "a loss", p.ready ? "ready" : "not ready",
           p.lead >= 0 ? s.party[p.lead].species : "-", p.margin * 100, p.fainted, p.score);
    for (int j = 0; j < m; j++) {
        char sp[16];
        frSpeciesName(fr, team[j].species, sp);
        printf("  %-10s %2d  <- %s\n", sp, team[j].level, p.answer[j] >= 0 ? s.party[p.answer[j]].species : "nobody");
    }
    for (int i = 0; i < s.partyCount; i++) printf("  %-10s %2d  ends at %.0f%%\n", s.party[i].species, s.party[i].level, p.left[i] * 100);
    TeamPick t;
    int cap = argc > 3 ? atoi(argv[3]) : 100;
    bool found = teamTrainee(fr, &s, trainer, cap, 0, &t);
    if (t.partySlot >= 0) printf("train %s from Lv %d to %d (%u EXP)%s\n", t.name, t.level, t.need, t.exp, found ? "" : ": not ready even then");
}
