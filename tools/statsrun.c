// statsrun state frames: plays the bot (STARTER=0/1/2, LG=1) from a save for that many frames twice, without the stats
// recorder and with it, and compares the game's memory after: the recorder only reads, so the two must match. Then
// prints the record it kept. FLAG=0x82C (the game beaten) sets a flag halfway through, after the comparison's runs, to
// see the recorder take it as the Champion's end; OUT=folder saves the record there (for statsdump). SEED=n and
// LESSONS=file start it as the fleet does (a game's seed is in its record), to replay a fleet's game from the bedroom.
// STORY="Elite Four · Lorelei" and RUSH=1 set the bot up as tools/exam does, for an exam's save. A blackout ends the
// record as the fleet's does; REMEMBER=file writes the lesson there (botRemember), for a next game's LESSONS.
#include "stats.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void setUp(Bot *b) {
    botInit(b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    if (getenv("LESSONS")) botRecall(b, getenv("LESSONS"));
    for (int i = 0; getenv("STORY") && botStoryName(i); i++)
        if (!strcmp(botStoryName(i), getenv("STORY"))) b->storyFrom = i;
    b->rush = getenv("RUSH") != NULL;
}

static uint64_t play(FR *fr, const char *state, long frames, StatsRecorder *rec) {
    frLoadState(fr, state);
    if (getenv("SEED")) frSeed(fr, (uint32_t)strtoul(getenv("SEED"), NULL, 0));
    Bot b;
    setUp(&b);
    if (rec) statsBegin(rec, fr, 1, 0, 1, getenv("LG") != NULL, b.starter, 0, frPlaySeconds(fr) < 60);
    for (long f = 0; f < frames && !b.done; f++) {
        frRun(fr, botStep(&b, fr), 1);
        if (rec) statsFrame(rec, fr, &b);
    }
    if (rec && b.blackedOut) {
        statsEnd(rec, fr, &b, STATS_BLACKOUT);
        printf("blacked out: %s; lost to %d's %d, answer %d\n", rec->game.endLesson, rec->game.endLost[0], rec->game.endLost[1], rec->game.endLost[2]);
        if (getenv("REMEMBER")) botRemember(&b, getenv("REMEMBER"));
    }
    if (rec) statsSettle(rec, fr);
    uint64_t hash = 1469598103934665603ull; /* FNV-1a over EWRAM and IWRAM */
    for (uint32_t a = 0x02000000; a < 0x02040000; a += 4) hash = (hash ^ frRead(fr, a, 4)) * 1099511628211ull;
    for (uint32_t a = 0x03000000; a < 0x03008000; a += 4) hash = (hash ^ frRead(fr, a, 4)) * 1099511628211ull;
    return hash;
}

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 3 || !fr) return fprintf(stderr, "statsrun state frames\n"), 1;
    static StatsRecorder rec;
    double t0 = seconds();
    uint64_t without = play(fr, argv[1], atol(argv[2]), NULL);
    double t1 = seconds();
    uint64_t with = play(fr, argv[1], atol(argv[2]), &rec);
    double t2 = seconds();
    printf("memory without the recorder %016llx, with it %016llx: %s; %.2f s without, %.2f s with\n", (unsigned long long)without, (unsigned long long)with,
           without == with ? "the same" : "DIFFERENT", t1 - t0, t2 - t1);
    StatsSummary s;
    statsSummarize(&rec.game, &s);
    printf("recorded %llu frames: %d milestones, %u battles won, %d Pokémon, %d maps, owned %d\n", (unsigned long long)rec.game.frames, rec.game.milestoneCount,
           rec.game.wins, rec.game.monCount, rec.game.mapCount, rec.game.owned);
    if (getenv("FLAG")) { /* on from where it stopped: a flag set halfway */
        Bot b;
        setUp(&b);
        int flag = (int)strtol(getenv("FLAG"), NULL, 0);
        for (long f = 0; f < atol(argv[2]) && !b.done; f++) {
            if (f == atol(argv[2]) / 2) {
                uint32_t at = frRead(fr, frSym(fr, "gSaveBlock1Ptr"), 4) + 0xEE0 + flag / 8;
                frWrite(fr, at, frRead(fr, at, 1) | 1 << flag % 8, 1);
            }
            frRun(fr, botStep(&b, fr), 1);
            statsFrame(&rec, fr, &b);
        }
        printf("flag 0x%X set: the game's end is %d (2 the Champion), at %lld; %d milestones, the last %s; Hall of Fame team %d\n", flag, rec.game.end,
               (long long)rec.game.endedAt, rec.game.milestoneCount, rec.game.milestoneCount ? rec.game.milestones[rec.game.milestoneCount - 1].name : "-",
               rec.game.hallOfFameCount);
    }
    if (getenv("OUT")) printf("saved to %s: %d\n", getenv("OUT"), statsSave(&rec.game, getenv("OUT")));
    return without != with;
}
