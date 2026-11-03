// statsdump folder [id...]: the stats recorder's game files (stats.h), every field: with no ids, each game in short;
// with ids, those games in full. Names come from the ROM: LG=1 for LeafGreen's (map and item ids are the same).
#include "stats.h"
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static FR *fr;
static const char *ENDS[] = {"playing", "blackout", "champion", "abandoned"};
static const char *GOT[] = {"wild", "static", "gift", "trade", "fossil", "evolved", "bred", "prize"};
static const char *ACTIVITIES[] = {"story", "travel", "hunt", "train", "heal", "shop", "gym", "battle", "catching", "scene", "evolve", "item", "trainer", "team",
                                   "trade", "trade-wait"};
static const char *FIGHTS[] = {"gym", "rival", "elite four", "champion"};

static const char *place(int map) {
    static char out[8][64];
    static int k;
    char *o = out[k++ % 8];
    worldPretty(frMapLabel(fr, map >> 8, map & 255), o, 64);
    return o;
}

static const char *species(int id) {
    static char out[8][16];
    static int k;
    char *o = out[k++ % 8];
    frSpeciesName(fr, id, o);
    return o;
}

static const char *item(int id) {
    static char out[8][16];
    static int k;
    char *o = out[k++ % 8];
    if (id == SPENT_SAFARI) return "(the Safari Zone)";
    if (id == SPENT_OTHER) return "(something else)";
    frItemName(fr, id, o);
    return o;
}

static const char *at(StatsWhen w) {
    static char out[8][64];
    static int k;
    char *o = out[k++ % 8];
    if (!w.real) return "not kept";
    time_t t = w.real;
    char real[32];
    strftime(real, sizeof real, "%b %d %H:%M:%S", localtime(&t));
    snprintf(o, 64, "%u:%02u:%02u played · %s · frame %llu", w.play / 3600, w.play / 60 % 60, w.play % 60, real, (unsigned long long)w.frame);
    return o;
}

static void mon(const char *indent, const StatsMon *m) {
    printf("%s%s \"%s\" Lv %d HP %d/%d item %s moves", indent, species(m->species), m->nickname, m->level, m->hp, m->maxHp, m->item ? item(m->item) : "-");
    for (int k = 0; k < 4; k++) {
        FRMove mv;
        if (m->moves[k] && frMoveInfo(fr, m->moves[k], &mv)) printf(" %s", mv.name);
    }
    printf(" (%08x/%08x)\n", m->personality, m->otId);
}

static void summary(const StatsSummary *s) {
    printf("game %d: Run %02d attempt %d, %s, %s, seed %06X, %s, play %u:%02u, recorded since %u s, %llu frames\n", s->id, s->slot + 1, s->attempt,
           s->game ? "LeafGreen" : "FireRed", botStarterName(s->starter), s->seed & 0xFFFFFF, ENDS[s->end], s->play / 3600, s->play / 60 % 60,
           s->recordedSince, (unsigned long long)s->frames);
    printf("  %d badges (at", s->badges);
    for (int b = 0; b < 8; b++) printf(" %u", s->badgeAt[b]);
    printf("), Champion at %u, owned %d seen %d, money %u, at %s (%d, %d)\n", s->championAt, s->owned, s->seen, s->money, place(s->map), s->x, s->y);
    printf("  steps %u battles %u (wild %u, trainers %u) captures %u centers %u ledges %u safari %u; wins %u losses %u escapes %u stalls %u, "
           "longest without %u s\n", s->steps, s->battles, s->wildBattles, s->trainerBattles, s->captures, s->centers, s->ledges, s->safari, s->wins,
           s->losses, s->escapes, s->stalls, s->stallFree);
    printf("  team:");
    for (int i = 0; i < s->teamCount; i++) printf(" %s %d", species(s->team[i].species), s->team[i].level);
    printf("; top %s %d; luckiest %s at %d%% in %u", s->topSpecies ? species(s->topSpecies) : "-", s->topLevel,
           s->luckySpecies ? species(s->luckySpecies) : "-", s->luckyOdds, s->luckyEncounters);
    if (s->foe[0]) printf("; ended by %s (%d) %s %d", s->foe, s->foeTrainer, species(s->foeSpecies), s->foeLevel);
    printf("; %d deferred, %d trades\n", s->deferred, s->trades);
    if (s->lesson[0]) printf("  lesson: %s (answer %s)\n", s->lesson, s->answer ? species(s->answer) : "-");
}

static void full(const StatsGame *g) {
    StatsSummary s;
    statsSummarize(g, &s);
    summary(&s);
    printf("started %lld ended %lld\n", (long long)g->startedAt, (long long)g->endedAt);
    printf("counters:");
    for (int i = 0; i < STATS_COUNTERS; i++)
        if (g->counters[i]) printf(" %d=%u", i, g->counters[i]);
    printf("\nparty now:\n");
    for (int i = 0; i < g->partyCount; i++) mon("  ", &g->party[i]);
    if (g->end != STATS_PLAYING) {
        printf("end: %s (%d, %d), %s (%d), %s Lv %d; badges %d owned %d seen %d; team:\n", place(g->endMap), g->endX, g->endY, g->endFoe, g->endTrainer,
               species(g->endFoeSpecies), g->endFoeLevel, g->endBadges, g->endOwned, g->endSeen);
        for (int i = 0; i < g->endTeamCount; i++) mon("  ", &g->endTeam[i]);
        for (int i = 0; i < g->hallOfFameCount; i++) mon("  Hall of Fame: ", &g->hallOfFame[i]);
        if (g->endLesson[0] || g->endLost[0])
            printf("  lost to trainer %d's %s, answer %s: \"%s\"\n", g->endLost[0], g->endLost[1] ? species(g->endLost[1]) : "-",
                   g->endLost[2] ? species(g->endLost[2]) : "-", g->endLesson);
    }
    printf("lessons played with: game %d with this starter, heals at %d%%, runs at %d%%;", g->starterRun, g->healAt, g->runAt);
    for (int i = 0; i < g->lostToCount; i++) printf(" lost to %d's %s (answer %s)", g->lostTo[i][0], species(g->lostTo[i][1]), g->lostTo[i][2] ? species(g->lostTo[i][2]) : "-");
    printf("\n");
    printf("milestones (%d):\n", g->milestoneCount);
    for (int i = 0; i < g->milestoneCount; i++) printf("  [%d %d] %s: %s\n", g->milestones[i].kind, g->milestones[i].n, g->milestones[i].name, at(g->milestones[i].at));
    for (int b = 0; b < 8; b++)
        if (g->badgeTeams[b].at.real) {
            printf("team at badge %d, %s:\n", b + 1, at(g->badgeTeams[b].at));
            for (int i = 0; i < g->badgeTeams[b].count; i++) mon("  ", &g->badgeTeams[b].party[i]);
        }
    printf("battles: wins %u losses %u escapes %u failed %u caught %u; gym %u rival %u elite four %u champion %u doubles %u\n", g->wins, g->losses, g->escapes,
           g->escapeFails, g->caught, g->gym, g->rival, g->eliteFour, g->champion, g->doubles);
    for (int i = 0; i < g->closeCount; i++)
        printf("  close: %.0f%% HP, %d fainted, vs %s (%d) %s Lv %d on %s, %s\n", g->close[i].hp * 100, g->close[i].fainted, g->close[i].foe, g->close[i].trainer,
               species(g->close[i].species), g->close[i].level, place(g->close[i].map), at(g->close[i].at));
    for (int i = 0; i < g->fightCount; i++) {
        const StatsFight *x = &g->fights[i];
        printf("  fight: %s %s (%d), %s, %d turns, %u frames, %s; sent out", FIGHTS[x->kind], x->name, x->trainer, x->result == 1 ? "won" : x->result == 2 ? "lost" : "-",
               x->turns, x->frames, at(x->at));
        for (int k = 0; k < 6 && x->sentOut[k]; k++) printf(" %s", species(x->sentOut[k]));
        printf("\n");
    }
    for (int i = 0; i < g->tradeCount; i++) {
        const StatsTrade *x = &g->trades[i];
        printf("  trade with game %d (Run %02d), %s, %s, %u frames: lent %s Lv %d (%08x), got %s Lv %d (%08x/%08x)%s, back as %s, +%d in the Pokédex\n", x->game,
               x->slot + 1, x->result == 1 ? "done" : "failed", at(x->at), x->frames, species(x->lent.species), x->lent.level, x->lent.personality,
               x->got.species ? species(x->got.species) : "-", x->got.level, x->got.personality, x->got.otId, x->kept ? ", kept" : "",
               x->back ? species(x->back) : "-", x->dex);
    }
    printf("Pokédex: owned %d seen %d; series (%d):", g->owned, g->seen, g->dexCount);
    for (int i = 0; i < g->dexCount; i++) printf(" %u:%d/%d", g->dex[i].play, g->dex[i].owned, g->dex[i].seen);
    printf("\n");
    for (int n = 1; n <= 386; n++) {
        const StatsSpecies *sp = &g->species[n];
        if (!sp->seen.real && !sp->caught.real && !sp->encounters && !sp->huntFrames && !sp->passedUp.real) continue;
        int id = 0;
        for (int k = 1; k < 412 && !id; k++)
            if (frNational(fr, k) == n) id = k;
        printf("  #%03d %s: seen %s%s%s; ", n, species(id), at(sp->seen), sp->seen.real ? " on " : "", sp->seen.real ? place(sp->seenMap) : "");
        if (sp->caught.real)
            printf("got %s (%s) on %s Lv %d ball %s, %d thrown, odds %d%% (habitat %d), %u to catch; ", at(sp->caught), GOT[sp->how], place(sp->caughtMap), sp->level,
                   item(sp->ball), sp->throws, sp->odds, sp->habitat, sp->encountersToCatch);
        printf("%u encounters, hunted %u s", sp->encounters, sp->huntFrames / 60);
        if (sp->huntFrames) printf(" (last on %s, %s %d%%)", place(sp->huntMap), dexHowName(sp->huntHow), sp->huntOdds);
        if (sp->passedUp.real) printf("; passed up %s", at(sp->passedUp));
        printf("\n");
    }
    static const char *ACTIONS[] = {"owned", "catch", "hunt", "need", "get", "later", "none"};
    printf("plan, %s:", at(g->planAt));
    for (int a = 0; a < DEX_ACTIONS; a++) printf(" %s %d", ACTIONS[a], g->planCounts[a]);
    printf("\n");
    for (int n = 1; n <= DEX_KANTO; n++) {
        const DexEntry *e = &g->plan[n], *l = &g->planLater[n];
        if (!e->text[0] && !l->text[0]) continue;
        printf("  #%03d %-10s %-5s %s", n, species(n), ACTIONS[e->action], e->text);
        if (l->text[0] && strcmp(l->text, e->text)) printf("  [deferred: %s]", l->text);
        printf("%s\n", g->species[n].caught.real ? "  (caught)" : "");
    }
    for (int i = 0; i < g->shinyCount; i++) printf("  shiny: %s on %s, %s%s\n", species(g->shinies[i].species), place(g->shinies[i].map), at(g->shinies[i].at), g->shinies[i].caught ? ", caught" : "");
    printf("tally (%d):", g->tallyCount);
    for (int i = 0; i < g->tallyCount; i++) printf(" %s/#%d=%u", place(g->tally[i].map), g->tally[i].species, g->tally[i].count);
    printf("\nmoney %u, from trainers %u; wallet (%d):", g->money, g->fromTrainers, g->walletCount);
    for (int i = 0; i < g->walletCount; i++) printf(" %u:%u", g->wallet[i].play, g->wallet[i].money);
    printf("\nbought:");
    for (int i = 0; i < g->boughtCount; i++) printf(" %s x%u for %u;", item(g->bought[i].item), g->bought[i].count, g->bought[i].spent);
    printf("\nfound:");
    for (int i = 0; i < g->foundCount; i++) printf(" %s x%d on %s at %u;", item(g->found[i].item), g->found[i].count, place(g->found[i].map), g->found[i].play);
    printf("\nused:");
    for (int i = 0; i < g->usedCount; i++) printf(" %s %u in battle %u in the field;", item(g->used[i].item), g->used[i].battle, g->used[i].field);
    printf("\nballs:");
    for (int b = 1; b <= 12; b++)
        if (g->thrown[b] || g->caughtWith[b]) printf(" %s thrown %u caught %u;", item(b), g->thrown[b], g->caughtWith[b]);
    printf("\nmaps (%d):", g->mapCount);
    for (int i = 0; i < g->mapCount; i++) printf(" %s %u s;", place(g->maps[i].map), g->maps[i].frames / 60);
    printf("\nactivity:");
    for (int a = 0; a < 16; a++) printf(" %s %u s", ACTIVITIES[a], g->activity[a] / 60);
    printf("\nstalls %u (lost %u s, longest without %u s, last at %u):\n", g->stallTotal, g->stallLost / 60, g->stallFree, g->lastStall);
    for (int i = 0; i < g->stallCount; i++)
        printf("  %s on %s (%d, %d), kind %d, lost %u s: %s\n", at(g->stalls[i].at), place(g->stalls[i].map), g->stalls[i].x, g->stalls[i].y, g->stalls[i].kind,
               g->stalls[i].lost / 60, g->stalls[i].why);
    printf("fps (%d):", g->fpsCount);
    for (int i = 0; i < g->fpsCount; i++) printf(" %u:%.0f", g->fps[i].play, g->fps[i].fps);
    printf("\nPokémon (%d):\n", g->monCount);
    for (int i = 0; i < g->monCount; i++) {
        const StatsMonRecord *m = &g->mons[i];
        char met[24];
        frMapSectionName(fr, m->metLocation, met);
        mon("  ", &m->now);
        printf("    met %s Lv %d in %s; %s; %s on %s, %d thrown, %u encounters; battles %u KOs %u fainted %u dealt %u taken %u EXP %u\n", met, m->metLevel, item(m->ball),
               m->before ? "before the recorder" : GOT[m->how], at(m->caught), m->caught.real ? place(m->caughtMap) : "-", m->throws, m->encounters, m->battles, m->kos, m->fainted,
               m->damageDealt, m->damageTaken, m->exp);
        for (int e = 0; e < m->evolutionCount; e++)
            printf("    evolved %s to %s at Lv %d, %s\n", species(m->evolutions[e].from), species(m->evolutions[e].to), m->evolutions[e].level, at(m->evolutions[e].at));
    }
}

int main(int argc, char **argv) {
    fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 2 || !fr) return fprintf(stderr, "statsdump folder [id...]\n"), 1;
    static StatsGame g;
    if (argc == 2) {
        int *ids, n = statsList(argv[1], &ids);
        for (int i = 0; i < n; i++) {
            StatsSummary s;
            if (statsRead(argv[1], ids[i], &g)) statsSummarize(&g, &s), summary(&s);
            else printf("game %d: unreadable\n", ids[i]);
        }
        return 0;
    }
    for (int a = 2; a < argc; a++) {
        if (statsRead(argv[1], atoi(argv[a]), &g)) full(&g);
        else printf("game %s: unreadable\n", argv[a]);
    }
    return 0;
}
