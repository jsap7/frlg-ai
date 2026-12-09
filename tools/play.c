// play in.state frames [out.state]: plays the bot (LG=1 STARTER=n) and prints its goals as they change, the party against
// the level cap every 20000 frames, the frame each badge came at (BADGES=n: stop at that many), and how it ended; saves
// where it got to. STALL lines: each stall the fleet would report. REACH=Map: stop on getting there. QUIET=1: only the badges and the end. MONEY=1: the money, as it changes. FLYTO=PalletTown: fly there first. FLEET=all: the fleet has everything. TAKEN=party: as if the
// fleet's other runs carried this party's every family; TAKENNAT=21,102,1: those families taken too. The League's unique
// ones as they're planned (UNIQUE:). In place of in.state, "new": a new game from power-on as the
// fleet boots one (SEED=n, NAME=RED); stops at a blackout. STORY="step name": start the story there.
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 3) return 1;
    if (!strcmp(argv[1], "new")) {
        uint32_t seed = getenv("SEED") ? (uint32_t)strtoul(getenv("SEED"), NULL, 0) : 1;
        if (!frBootNewGame(fr, 60 * 60 * 15, seed % 1024, getenv("NAME") ?: "RED", NULL, NULL)) return 1;
        frSeed(fr, seed);
    } else if (!frLoadState(fr, argv[1])) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    char last[200] = "";
    if (getenv("TAKEN")) { /* TAKEN=party: as if other runs carried every family in this party (the League's unique rule) */
        FRState s;
        frState(fr, &s);
        for (int i = 0; i < s.partyCount; i++) {
            int fam = dexFamily(fr, frNational(fr, s.party[i].speciesId));
            if (fam > 0 && fam < 387) b.taken[fam >> 3] |= 1 << (fam & 7);
        }
    }
    for (char *n = getenv("TAKENNAT"), *end; n && *n; n = *end ? end + 1 : end) { /* TAKENNAT=21,102,1: those families taken (as if
                                                                                  other runs won with them or carried them) */
        int fam = dexFamily(fr, (int)strtol(n, &end, 10));
        if (fam > 0 && fam < 387) b.taken[fam >> 3] |= 1 << (fam & 7);
        if (end == n) break;
    }
    b.rush = getenv("RUSH") != NULL; /* RUSH=1: straight on with the story, leaving what's in reach */
    if (getenv("LESSONS")) botRecall(&b, getenv("LESSONS")); /* LESSONS=states/lessons.txt: what earlier games learned */
    for (int i = 0; getenv("STORY") && i < botStoryCount(); i++) /* STORY="Sevii · Bill sails home": as if the steps before were done */
        if (!strcmp(botStoryName(i), getenv("STORY"))) b.storyFrom = i;
    if (getenv("FLEET")) { /* FLEET=all: as if other runs had every species (fleet-aware catching) */
        static bool owned[DEX_SPECIES];
        for (int i = 1; i < DEX_SPECIES; i++) owned[i] = true;
        if (getenv("FLEETNOT")) owned[atoi(getenv("FLEETNOT")) % DEX_SPECIES] = false; /* FLEETNOT=137: but that one */
        dexFleet(owned);
    }
    if (getenv("FLYTO") && !botFlyTo(&b, fr, getenv("FLYTO"))) return printf("%s isn't a town to fly to\n", getenv("FLYTO")), 1; /* FLYTO=PalletTown */
    long frames = atol(argv[2]);
    int had = -1, stop = getenv("BADGES") ? atoi(getenv("BADGES")) : 9;
    bool quiet = getenv("QUIET");
    const char *reach = getenv("REACH"); /* REACH=IndigoPlateau_Exterior: stop on getting to that map (prints REACHED) */
    int stuckWas = b.stuck;
    const char *saveOn = getenv("SAVEON"); /* (and play file.state frames out.state saves the end) */ /* SAVEON=text: save to play-saved.state the first time the goal has that in it */
    for (long f = 0; f < frames && !b.done && !b.blackedOut; f++) {
        frRun(fr, botStep(&b, fr), 1);
        if (saveOn && strstr(b.goal, saveOn)) frSaveState(fr, "play-saved.state"), printf("saved at %ld\n", f), saveOn = NULL;
        if (b.stuck != stuckWas) stuckWas = b.stuck, printf("STALL at %ld: %s\n", f, b.stuckWhy); /* (every one the fleet would report) */
        if (reach && f % 60 == 0) {
            FRState r;
            frState(fr, &r);
            if (!strcmp(frMapLabel(fr, r.mapGroup, r.mapNum), reach)) {
                printf("REACHED %s at %ld\n", reach, f);
                break;
            }
        }
        char line[200];
        snprintf(line, sizeof line, "%s · %s", b.goal, b.why);
        if (!quiet && strncmp(line, last, 40) && !strstr(line, "Wait out") && !strstr(line, "Read on")) printf("%8ld %s\n", f, line), strcpy(last, line);
        static int16_t claim[3]; /* the League's unique ones planned (planUnique), as they change */
        if (memcmp(claim, b.claim, sizeof claim)) {
            memcpy(claim, b.claim, sizeof claim);
            printf("%8ld UNIQUE:", f);
            for (int k = 0; k < 3; k++) {
                char name[16] = "";
                if (b.claim[k]) frSpeciesName(fr, b.uniqueSpecies[k], name), printf(" %s %d%s", name, b.uniqueLevel[k], b.uniqueWild >> k & 1 ? " (wild)" : "");
            }
            printf(" (the League's floor with them: %d)\n", b.uniqueFloor);
        }
        if (!quiet && f % 600 == 0) { /* WANT: what the Pokédex plan wants caught now (before the Hall of Fame: the team's), as it changes */
            static char wantWas[400];
            char want[400] = "";
            const DexPlan *p = dexNow(fr);
            for (int n = 1, used = 0; n <= DEX_KANTO && used < 380; n++)
                if (dexWanted(p, n)) {
                    char name[16];
                    frSpeciesName(fr, n, name);
                    used += snprintf(want + used, sizeof want - used, "%s%s (%s)", used ? ", " : "", name, p->e[n].text);
                }
            if (strcmp(want, wantWas)) printf("%8ld WANT: %s\n", f, want[0] ? want : "nothing"), strcpy(wantWas, want);
        }
        static int money = -1; /* MONEY=1: each change of it */
        if (getenv("MONEY") && f % 30 == 0 && frMoney(fr) != money) printf("%8ld money %d\n", f, money = frMoney(fr));
        if (f % 1000 == 0) {
            FRState s;
            frState(fr, &s);
            int n = __builtin_popcount(s.badges & 255);
            if (had >= 0 && n > had) { /* (the most so far: the save block moves, and a frame can read as none) */
                printf("BADGE %d at %ld:", n, f);
                for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
                printf("\n");
            }
            had = n > had ? n : had;
            if (n >= stop) break;
        }
        if (!quiet && f % 20000 == 0) {
            FRState s;
            frState(fr, &s);
            printf("%8ld [cap %d%s] badges %x on %s:", f, b.cap, b.capped ? ", all at it" : "", s.badges, frMapLabel(fr, s.mapGroup, s.mapNum));
            for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
            printf("\n");
        }
    }
    FRState s;
    frState(fr, &s);
    printf("END %s badges %x done %d blacked %d: %s\n", frMapLabel(fr, s.mapGroup, s.mapNum), s.badges, b.done, b.blackedOut, b.goal);
    if (argc > 3) frSaveState(fr, argv[3]);
}
    
