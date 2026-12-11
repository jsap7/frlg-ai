// play in.state frames [out.state]: plays the bot (LG=1 STARTER=n) and prints its goals as they change, the party every
// 20000 frames, the frame each badge came at (BADGES=n: stop at that many), and how it ended; saves
// where it got to. STALL lines: each stall the fleet would report. REACH=Map: stop on getting there. QUIET=1: only the badges and the end. POS=1: the map and tile with each goal. PCREST=1: as after a PC loop (its jobs, the side jobs and HM lessons rest half an hour). MONEY=1: the money, as it changes. FLYTO=PalletTown: fly there first. FLEET=all: the fleet has everything (FLEET="1 4 7": those). In place of in.state, "new": a new game from power-on as the
// fleet boots one (SEED=n, NAME=RED); stops at a blackout. STORY="step name": start the story there. SLOT=n: play as the
// fleet's run n (1-6) for the one-of-a-set choices (Mt. Moon's fossil, the Dojo's ball); by default its run of LG and STARTER.
// CARDS=folder: what the other runs' saves there would put on the fleet's cards (as SLOT's run), in place of FLEET; NOPROVIDE=1:
// as if the other runs were on everything the fleet has to make (CLAIMED=30,64: on those). LACK=4,1 (NOHELD=133): as breed's. PROVIDE lines: what it makes for the fleet; KEPT: an evolution
// it stopped. OPTIONS line, at the end: the game's options as they stand (the bot sets text FAST and battle scene OFF itself, see bot.c
// optionsMenus); FR_NO_OPTIONS=1: it doesn't. LIVING lines: the living dex (living.h) as it stands, every 20000 frames and at the end; FR_LIVING=0: off.
// FRAMEDBG=860 (FRAMEDBGN=80): from that frame, each frame's keys, menu and active tasks (to see what the game does between two decisions).
#include "fleet.h"
#include "living.h"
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
    dexSlot(getenv("SLOT") ? atoi(getenv("SLOT")) - 1 : (getenv("LG") ? 3 : 0) + b.starter); /* SLOT=n: the run it plays as (1-6, as the
                                       fleet has them), for its share of what a game lets a run take only one of (dexChoice: Mt.
                                       Moon's fossils, the Dojo's two); by default the fleet's run of this game and starter */
    if (getenv("CARDS")) /* CARDS=states/live: what the fleet's cards would say, from the other runs' saves there (run-NN.state):
                            the species they own, how many they hold to lend, what the Champions lack (see fleetShareFrom) */
        printf("cards: %d runs\n", fleetShareFrom(fr, getenv("CARDS"), getenv("SLOT") ? atoi(getenv("SLOT")) - 1 : (getenv("LG") ? 3 : 0) + b.starter));
    if (getenv("LACK")) { /* LACK=4,1: as if a run of each game lacked those, and no run held one (the rest held, but NOHELD=133's),
                             as breed's */
        static uint8_t lack[DEX_SPECIES], held[DEX_SPECIES];
        for (char *p = getenv("LACK"); *p;) {
            int n = (int)strtol(p, &p, 10);
            if (n > 0 && n < DEX_SPECIES) lack[n] = 3;
            while (*p == ',') p++;
        }
        for (int i = 1; i < DEX_SPECIES; i++) held[i] = !lack[i];
        for (char *p = getenv("NOHELD"); p && *p;) {
            int n = (int)strtol(p, &p, 10);
            if (n > 0 && n < DEX_SPECIES) held[n] = 0;
            while (*p == ',') p++;
        }
        dexFleetHeld(held, lack, NULL);
    }
    if (getenv("NOPROVIDE") || getenv("CLAIMED")) { /* NOPROVIDE=1: as if other runs had claimed everything the fleet has to make
                                                       (it makes nothing); CLAIMED=30,64: those */
        static bool claimed[DEX_SPECIES];
        for (int i = 1; i < DEX_SPECIES; i++) claimed[i] = getenv("NOPROVIDE") != NULL;
        for (char *p = getenv("CLAIMED"); p && *p;) {
            int n = (int)strtol(p, &p, 10);
            if (n > 0 && n < DEX_SPECIES) claimed[n] = true;
            while (*p == ',') p++;
        }
        dexFleetProviding(claimed);
    }
    char last[200] = "";
    b.rush = getenv("RUSH") != NULL; /* RUSH=1: straight on with the story, leaving what's in reach */
    if (getenv("LESSONS")) botRecall(&b, getenv("LESSONS")); /* LESSONS=states/lessons.txt: what earlier games learned */
    for (int i = 0; getenv("STORY") && i < botStoryCount(); i++) /* STORY="Sevii · Bill sails home": as if the steps before were done */
        if (!strcmp(botStoryName(i), getenv("STORY"))) b.storyFrom = i;
    if (getenv("FLEET")) { /* FLEET=all: as if other runs had every species (fleet-aware catching); FLEET="1 4 7 ...": just those
                              (national numbers: what party's OWNED=1 prints for the other runs' saves, the fleet as it was) */
        static bool owned[DEX_SPECIES];
        bool all = !strcmp(getenv("FLEET"), "all");
        for (int i = 1; i < DEX_SPECIES; i++) owned[i] = all;
        for (char *p = getenv("FLEET"), *end; !all && *p; p = end) {
            long n = strtol(p, &end, 10);
            if (end == p) end = p + 1;
            else if (n > 0 && n < DEX_SPECIES) owned[n] = true;
        }
        if (getenv("FLEETNOT")) owned[atoi(getenv("FLEETNOT")) % DEX_SPECIES] = false; /* FLEETNOT=137: but that one */
        dexFleet(owned);
    }
    if (getenv("FLYTO") && !botFlyTo(&b, fr, getenv("FLYTO"))) return printf("%s isn't a town to fly to\n", getenv("FLYTO")), 1; /* FLYTO=PalletTown */
    if (getenv("PCREST")) /* PCREST=1: as just after the PC watchdog (a PC loop): the PC's jobs, the side jobs and HM lessons rest half
                             an hour (a save holds the game, not that) */
        b.pcBlockUntil = b.quietUntil = b.teachRetry = frFrames(fr) + 30 * 3600;
    long frames = atol(argv[2]);
    int had = -1, stop = getenv("BADGES") ? atoi(getenv("BADGES")) : 9;
    bool quiet = getenv("QUIET");
    const char *reach = getenv("REACH"); /* REACH=IndigoPlateau_Exterior: stop on getting to that map (prints REACHED) */
    int stuckWas = b.stuck;
    const char *saveOn = getenv("SAVEON"); /* (and play file.state frames out.state saves the end) */ /* SAVEON=text: save to play-saved.state the first time the goal has that in it */
    long dbgFrom = getenv("FRAMEDBG") ? atol(getenv("FRAMEDBG")) : 1L << 60, dbgTo = dbgFrom + (getenv("FRAMEDBGN") ? atol(getenv("FRAMEDBGN")) : 80); /* FRAMEDBG=860: each frame from there on for 80, its keys and the menu */
    for (long f = 0; f < frames && !b.done && !b.blackedOut; f++) {
        uint32_t keys = botStep(&b, fr);
        frRun(fr, keys, 1);
        if (f >= dbgFrom && f < dbgTo) {
            FRMenu dm;
            bool m = frMenu(fr, &dm);
            FRState ds;
            frState(fr, &ds);
            char tasks[300] = "";
            uint32_t gTasks = frSym(fr, "gTasks");
            for (int i = 0, n = 0; i < 16 && n < 250; i++)
                if (frRead(fr, gTasks + 0x28 * i + 4, 1)) { /* (active tasks by name) */
                    const char *name = frSymName(fr, frRead(fr, gTasks + 0x28 * i, 4) & ~1u);
                    if (name && strcmp(name, "TaskDummy")) n += snprintf(tasks + n, sizeof tasks - n, " %s", name);
                }
            printf("  f=%ld keys=%x menu=%d(%d) cursor=%d count=%d locked=%d tasks:%s\n", f, keys, m, m ? dm.menu : -1, m ? dm.cursor : -9, m ? dm.count : -9, ds.locked, tasks);
        }
        if (saveOn && strstr(b.goal, saveOn)) frSaveState(fr, getenv("SAVETO") ?: "play-saved.state"), printf("saved at %ld\n", f), saveOn = NULL; /* (SAVETO=file: there instead) */
        if (b.stuck != stuckWas) stuckWas = b.stuck, printf("STALL at %ld: %s\n", f, b.stuckWhy); /* (every one the fleet would report) */
        static int provideWas, keptWas; /* PROVIDE: what it makes for the fleet (see dexProvide), as it changes; KEPT: an evolution stopped */
        if (b.provideFor != provideWas) {
            char name[13] = "-", from[13] = "-";
            if (b.provideFor) frSpeciesName(fr, b.provideFor, name);
            if (b.provideFrom) frSpeciesName(fr, b.provideFrom, from);
            printf("%8ld PROVIDE %s from %s (how %d)\n", f, name, from, b.provideHow), provideWas = b.provideFor;
        }
        if (b.keptFrom != keptWas) printf("%8ld KEPT #%03d from evolving\n", f, b.keptFrom), keptWas = b.keptFrom;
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
        if (!quiet && strncmp(line, last, 40) && !strstr(line, "Wait out") && !strstr(line, "Read on")) {
            printf("%8ld %s", f, line), strcpy(last, line);
            if (getenv("POS")) { /* POS=1: where it was when the goal changed */
                FRState p;
                frState(fr, &p);
                printf(" [%s (%d,%d)]", frMapLabel(fr, p.mapGroup, p.mapNum), p.x, p.y);
            }
            printf("\n");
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
            if (livingOn(fr)) { /* the living dex (living.h): how far along */
                char text[160];
                livingSummary(fr, text, sizeof text);
                printf("%8ld LIVING %s\n", f, text);
            }
            printf("%8ld badges %x on %s:", f, s.badges, frMapLabel(fr, s.mapGroup, s.mapNum));
            for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
            printf("\n");
        }
    }
    FRState s;
    frState(fr, &s);
    int speed = 0;
    bool off = false, set = false, read = frOptions(fr, &speed, &off, &set);
    if (read) /* the game's own options as they stand (see bot.c optionsMenus), for the suite's `fast` check */
        printf("OPTIONS text %s scene %s style %s\n", speed == 2 ? "FAST" : speed == 1 ? "MID" : "SLOW", off ? "OFF" : "ON", set ? "SET" : "SHIFT");
    if (livingOn(fr)) {
        char text[160];
        livingSummary(fr, text, sizeof text);
        printf("LIVING %s\n", text);
    }
    printf("END %s badges %x done %d blacked %d: %s\n", frMapLabel(fr, s.mapGroup, s.mapNum), s.badges, b.done, b.blackedOut, b.goal);
    if (argc > 3) frSaveState(fr, argv[3]);
}
    
