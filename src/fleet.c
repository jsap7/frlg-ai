// fleet.c: see fleet.h. Each run plays on its own thread (bot.c, world.c and frontier.c keep their working state per
// thread): at a set speed it owes itself 60 frames a second times the speed and catches up after every pause; flat out
// it plays in short stretches. Up to 60 times a second its snapshot is rebuilt off to the side and swapped in under the
// lock; the map and the frontier, the costly parts, only for the run the window has open.
#include "fleet.h"
#include "ledger.h"
#include "living.h"
#include "trade.h"
#include "world.h"
#include "wire.h"
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stddef.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { STUCK_KEPT = 8 }; /* stall saves kept per run (stuck-NN-attempt-count.state): the newest */

typedef struct Fleet Fleet;
enum { STEADY = 30 }; /* snapshots in a row (about a second) a new badge or catch must read the same for before it counts */

/* What a run could trade (see match), as its own thread last saw it: */
typedef struct {
    bool open;     /* free to be lined up: playing, a Pokédex and two in the party, not in the League's rooms or the Safari Zone */
    bool near;     /* ...and a Cable Club's close: a Pokémon Center's 2F within three doors, and it's free to walk (not in a
                      battle, a scene or a gym), so neither waits long for the other */
    bool rested;   /* its last trade was 30 game minutes ago or more (one that evolves a party member doesn't wait for that) */
    bool national; /* the National Pokédex: Pokémon past Mew can go */
    int count;
    struct {
        int species, into;      /* national numbers; into: what trading it evolves it into (0: nothing, or it holds an Everstone) */
        uint32_t personality;   /* who it is */
        bool fit;               /* it can go: not an egg, and not the party's last one able to fight */
        bool egg;
    } party[6];
    int breeding;               /* what its bot's breeding at the Day Care (Bot.breedFor), 0 for nothing; committed: under way (a */
    bool committed;             /*   parent left there, or an egg in hand), not just picked */
    int providing;              /* what it makes for the fleet (Bot.provideFor: raised or caught, none held to lend), 0 for nothing; */
    double provideAt;           /*   since when (the earlier claim on one goes on) */
    bool champion;              /* past its Hall of Fame: what it lacks is wanted now (by trade), and bred if no run has one; before
                                   it, it trades only for what it gains itself (see match) */
    bool owned[DEX_KANTO + 1];
    bool wants[DEX_KANTO + 1];  /* ...and what its Pokédex plan says to get by trading, now */
    int storedCount;            /* after the Hall of Fame: one of each Kanto species in its PC and not its party, to lend */
    struct { int species, id, box, slot, level, into; } stored[160]; /* (national; the game's id, and where; what trading evolves
                                                                         it into, held item or not) */
    uint8_t copies[DEX_KANTO + 1]; /* how many of each it holds to lend (the party's, not eggs; after the Hall of Fame the PC's and the
                                      Day Care's two too, but not its Ditto: see fleetCopies; of a species that trading evolves, only what a loan
                                      could take: a spare into one it's still to get, an Everstone's holder, any of a run not living yet, never a
                                      Day Care parent): an Eevee for each Eeveelution still to make (see dexBreed) */
    bool living;                /* in the living dex (living.h): one of each species held, so what it can't make itself comes by swap, kept */
    bool seed[DEX_SPECIES];     /* ...a seed it wants (its plan's LV_SEED: a species its game has no way to, nor a family member to breed from) */
    uint8_t give[DEX_SPECIES];  /* ...and how many of each it could give away now (spare, and the ones it kept for the others' seeds) */
    int giveCount;
    struct { int species, id, box, slot, level, party; uint32_t personality; } gives[120]; /* one to give of each (national; the game's id
                                       and where in the PC, or the party slot (else -1) and who it is): the lowest level of that kind */
} Card;

typedef struct {
    Fleet *fleet;
    int index;
    pthread_t thread;
    FR *fr;
    Bot bot;
    int game, attempt, starter, badges; /* the game and starter are the slot's, for good */
    uint32_t seed;
    bool owned[387], wasEvolving, ended, focused;
    double endedAt, savedAt;
    long lastFrontier;
    int stuckSeen; /* the bot's stuck count last reported */
    int keptSeen;  /* ...and the species whose evolution it last stopped (Bot.keptFrom) */
    int goneSeen;  /* ...and how many one-offs it counted gone (Bot.goneCount) then; resetSeen: the last put-back said */
    char resetSeen[96];
    int stuckMap, stuckStreak; /* ...where the last ones were, and how many there in a row (see play: a reboot) */
    long stuckFirst;
    RunStats stats;
    int counted[4]; /* the bot's battles, trainer battles, wins and stuck count already added to the stats */
    int badgeRead, badgeReads;  /* a badge count, and how many reads in a row it's held: a new one counts once it's held */
    uint8_t ownedReads[387];    /* ...the same for each species newly caught (a read mid-change can show what isn't there) */
    Frontier frontier;
    StatsRecorder rec;  /* this game's record (stats.h) */
    Ledger ledger;      /* where its money goes (ledger.h): said in the log */
    StatsGame *shown;   /* ...as last published (under the lock), for fleetGame */
    double shownAt;
    int shownEnd;       /* the end it had then: a Champion's record is kept at once */
    RunView view, next; /* view: the published snapshot (under the lock); next: the one being built */
    uint32_t screen[240 * 160]; /* the latest frame, published more often than the rest (under the lock) */
    long screenFrames;
    int livingMark;     /* the living dex's count last announced to the feed (100, 150: see publish) */
    long quietFrom;     /* the frame its battle count last changed, and the battles then and the twelve-hour marks said since (see play) */
    int quietBattles, quietSaid;
    Card card;          /* what it could trade (under the lock) */
    long cardAt;        /* ...as of this frame of its game (renewed every 5 game seconds) */
    double tradeAfter;  /* no trade for it before then (one was called off; under the lock) */
    long tradeSince;    /* its frames when its part in one began: 5 game minutes to get to a Cable Club, */
    long waitFrom;      /* ...when it got there: 3 more to wait for the other (0: not there) */
    long tradedAt;      /* ...and when its last one was done (0: none yet) */
    void *battleSave;   /* the game as its latest battle began (in memory): written out if that battle's lost, to replay */
    size_t battleSize;
} Run;

typedef struct { /* a fleet on another Mac, as seen from here */
    char host[256], socket[512], serverHost[64];
    int in, out; /* the ssh's output and input */
    pid_t ssh;
    pthread_t reader;
    pthread_mutex_t sendLock;
    RunView *views;
    char lessons[8192];
    volatile bool connected;
    int focus, speed, paused;
    long screenFrames[FLEET_MAX];
    uint16_t last[FLEET_MAX][240 * 160]; /* each run's last picture, which the next arrives as changes to */
    StatsGame *games[FLEET_MAX];         /* the stats, as last received (under the lock): each run's current game, */
    struct { int id; StatsGame *game; double asked; } byId[4]; /* ...the latest few asked for by id, */
    StatsSummary *archive;                                     /* ...every game in short, */
    int archiveCount;
    bool haveArchive, haveRecords;
    StatsFleet records;                                        /* ...and the records */
    double askedGame[FLEET_MAX], askedArchive;
} Remote;

struct Fleet {
    int count;
    Remote *remote; /* set when the runs play elsewhere; most of the rest is then unused */
    Run runs[FLEET_MAX];
    pthread_mutex_t lock, lessonsLock;
    volatile int speed, focus;
    volatile bool paused;
    volatile int newGame[FLEET_MAX];
    FleetEvent feed[FLEET_FEED];
    int feedCount;
    char from[512], lessons[512], saves[512], stats[600]; /* stats: the game records' folder */
    StatsSummary *archive; /* every game kept, in short, by id (under the lock); a live one as it was last kept */
    int archiveCount, archiveCap, nextId;
    StatsFleet records;    /* (under the lock) */
    double recordsAt;
    double started;
    volatile bool stopping;
    struct {                     /* the trade lined up (see match), one at a time (under the lock) */
        int state;               /* SWAP_OFF, SWAP_ON (the bots on their way), SWAP_LINKED (the leader's thread has both games) */
        int run[2], slot[2];     /* the leader (the lower index) and the other, and the party slot each lends */
        uint32_t personality[2]; /* ...who that is (a bot may reorder its party on the way) */
        int species[2];
        bool fromPc[2];          /* a lend from the PC, till it's taken out (personality 0): which, and where (as its card had it:
                                    by index, a card made after it's out lists another there, and run 1 lent Magneton for Scyther) */
        struct { int species, id, box, slot, level; } lend[2];
        bool permanent;          /* a swap, kept (the living dex's seeds): one trade, each keeps the other's; else lent and back, two trades */
        bool ready[2];           /* each at its Cable Club (its bot waiting there, its game still running) */
        bool parked;             /* both are, and the other's thread keeps off its game: the leader's to run */
    } trade;
};
enum { SWAP_OFF, SWAP_ON, SWAP_LINKED };

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void event(Fleet *f, int run, int kind, int species, const char *format, ...) __attribute__((format(printf, 5, 6)));
static void event(Fleet *f, int run, int kind, int species, const char *format, ...) {
    pthread_mutex_lock(&f->lock);
    if (f->feedCount == FLEET_FEED) memmove(f->feed, f->feed + 1, sizeof f->feed[0] * --f->feedCount);
    FleetEvent *e = &f->feed[f->feedCount++];
    e->run = run, e->kind = kind, e->species = species, e->at = (double)time(NULL);
    va_list a;
    va_start(a, format);
    vsnprintf(e->text, sizeof e->text, format, a);
    va_end(a);
    pthread_mutex_unlock(&f->lock);
}

/* The starter's evolution line, from the lead's species: Bulbasaur 1-3, Charmander 4-6, Squirtle 7-9. */
static int starterOf(const FRState *s) {
    int species = s->partyCount ? s->party[0].speciesId : 0;
    return species >= 1 && species <= 3 ? BOT_BULBASAUR : species >= 7 && species <= 9 ? BOT_SQUIRTLE : species >= 4 && species <= 6 ? BOT_CHARMANDER : -1;
}

static void readDex(FR *fr, bool owned[387]) {
    for (int n = 1; n <= 386; n++) owned[n] = frOwned(fr, n);
}

/* A game in short into the archive (by id), its milestones into the bests. */
static void remember(Fleet *f, const StatsGame *g) {
    StatsSummary s;
    statsSummarize(g, &s);
    pthread_mutex_lock(&f->lock);
    int i = 0;
    while (i < f->archiveCount && f->archive[i].id != g->id) i++;
    if (i == f->archiveCount && f->archiveCount == f->archiveCap)
        f->archive = realloc(f->archive, (f->archiveCap = f->archiveCap ? f->archiveCap * 2 : 64) * sizeof *f->archive);
    if (i == f->archiveCount) f->archiveCount++;
    f->archive[i] = s;
    statsBests(g, &f->records);
    pthread_mutex_unlock(&f->lock);
}

/* ...and onto disk. */
static void keep(Fleet *f, const StatsGame *g) {
    if (f->stats[0]) statsSave(g, f->stats);
    remember(f, g);
}

static int newId(Fleet *f) {
    pthread_mutex_lock(&f->lock);
    int id = f->nextId++;
    pthread_mutex_unlock(&f->lock);
    return id;
}

/* The trade lined up, if this run's in it and it isn't linked yet: off, and neither tries another for a while (seconds). */
static void callOff(Fleet *f, int index, const char *why, double wait) {
    pthread_mutex_lock(&f->lock);
    int a = f->trade.run[0], b = f->trade.run[1];
    bool mine = f->trade.state == SWAP_ON && (a == index || b == index);
    if (mine) {
        f->trade.state = SWAP_OFF, f->trade.parked = false;
        f->runs[a].tradeAfter = f->runs[b].tradeAfter = now() + wait;
        f->runs[a].card.open = f->runs[b].card.open = false;
    }
    pthread_mutex_unlock(&f->lock);
    if (mine) printf("Trade between runs %d and %d called off (run %d: %s)\n", a + 1, b + 1, index + 1, why);
}

/* A fresh bot for the game a run has loaded, knowing the lessons so far. */
static void startBot(Fleet *f, Run *r) {
    FRState s;
    frState(r->fr, &s);
    botInit(&r->bot, r->starter, BOT_PLAY);
    pthread_mutex_lock(&f->lessonsLock);
    botRecall(&r->bot, f->lessons);
    pthread_mutex_unlock(&f->lessonsLock);
    worldForget(r->fr);
    r->badges = r->badgeRead = __builtin_popcount(s.badges), r->badgeReads = STEADY;
    memset(r->counted, 0, sizeof r->counted);
    memset(r->ownedReads, 0, sizeof r->ownedReads);
    r->wasEvolving = r->ended = false;
    r->lastFrontier = -100000;
    memset(&r->frontier, 0, sizeof r->frontier);
    readDex(r->fr, r->owned);
}

/* Oak's names for a boy in each game, one a slot (in threes, as the slots are). */
static const char *NAMES[2][3] = {{"RED", "FIRE", "ASH"}, {"GREEN", "LEAF", "GARY"}};

/* A new game for a run: its first from `from` (when given), every one after from power-on: its slot's name, and a trainer
   of its own (the seed's low bits are the frames on the naming keyboard, which make the trainer ID; see frBootNewGame),
   so a Pokémon traded between runs is another trainer's. The bedroom save if that fails. */
static void newGame(Fleet *f, Run *r, int index) {
    callOff(f, index, "a new game", 60);
    if (r->rec.work && r->rec.game.end == STATS_PLAYING) { /* a game left unfinished: a new one was asked for */
        statsEnd(&r->rec, r->fr, &r->bot, STATS_ABANDONED);
        keep(f, &r->rec.game);
    }
    bool first = !r->attempt;
    if (f->saves[0]) { /* the game being left (a blackout's, a click on New game, a save that wouldn't load) keeps its last save, ended-NN-<seconds>.state: the new
                          game's first save overwrote it within a second (run 3's Hall-of-Fame game, 120 of the 150, was found only from the lost battle's start) */
        char from[600], to[640];
        snprintf(from, sizeof from, "%s/run-%02d.state", f->saves, index + 1);
        snprintf(to, sizeof to, "%s/ended-%02d-%ld.state", f->saves, index + 1, (long)time(NULL));
        if (access(from, F_OK) == 0) rename(from, to);
    }
    char bedroom[256];
    snprintf(bedroom, sizeof bedroom, "%s/bedroom.state", GAMES[r->game].states);
    r->seed = arc4random();
    if (first && f->from[0]) frLoadState(r->fr, f->from);
    else if (!frBootNewGame(r->fr, 60 * 60 * 15, r->seed % 1024, NAMES[r->game][index % 3], NULL, NULL)) frLoadState(r->fr, bedroom);
    frSeed(r->fr, r->seed);
    FRState s;
    frState(r->fr, &s);
    if (starterOf(&s) >= 0) r->starter = starterOf(&s); /* a --from save already has one */
    r->attempt++;
    r->stats.games++;
    memset(r->stats.badgeAt, 0, sizeof r->stats.badgeAt);
    startBot(f, r);
    statsBegin(&r->rec, r->fr, newId(f), index, r->attempt, r->game, r->starter, r->seed, frPlaySeconds(r->fr) < 60);
    ledgerReset(&r->ledger);
    r->shownAt = 0, r->shownEnd = r->rec.game.end;
    r->savedAt = 0; /* save it straight away */
    if (r->attempt > 1) event(f, index, EVENT_NEWGAME, 0, "New %s game · seed %06X", GAMES[r->game].name, r->seed & 0xFFFFFF);
}

/* A run's save: the game as mGBA saves it, and beside it the run's attempt, starter and seed. Each is written under a
   temporary name, then renamed over the last, so stopping mid-write never leaves half a save. */
static void saveRun(Fleet *f, Run *r, int index) {
    r->savedAt = now();
    if (!f->saves[0]) return;
    keep(f, &r->rec.game);
    char path[600], fresh[620];
    snprintf(path, sizeof path, "%s/run-%02d.stats", f->saves, index + 1); /* its stats, blackout or not */
    snprintf(fresh, sizeof fresh, "%s.new", path);
    FILE *stats = fopen(fresh, "w");
    if (stats) {
        const RunStats *t = &r->stats;
        fprintf(stats, "%d %d %d %d %d %d %d %d %d %d", t->games, t->blackouts, t->battles, t->trainerBattles, t->wins, t->caught, t->evolutions,
                t->stuck, t->bestBadges, t->bestDex);
        for (int b = 0; b < 8; b++) fprintf(stats, " %d", t->badgeAt[b]);
        fprintf(stats, "\n%s\n", t->lastBlackout);
        fclose(stats);
        rename(fresh, path);
    }
    if (index == 0) { /* the feed, with the first run's save */
        snprintf(path, sizeof path, "%s/feed.bin", f->saves);
        snprintf(fresh, sizeof fresh, "%s.new", path);
        FILE *feed = fopen(fresh, "wb");
        if (feed) {
            pthread_mutex_lock(&f->lock);
            fwrite(f->feed, sizeof f->feed[0], f->feedCount, feed);
            pthread_mutex_unlock(&f->lock);
            fclose(feed);
            rename(fresh, path);
        }
    }
    if (r->ended && r->bot.blackedOut) return; /* a blackout's game is over: the next save is the new one */
    snprintf(path, sizeof path, "%s/run-%02d.state", f->saves, index + 1);
    snprintf(fresh, sizeof fresh, "%s.new", path);
    if (frSaveState(r->fr, fresh)) rename(fresh, path);
    snprintf(path, sizeof path, "%s/run-%02d.txt", f->saves, index + 1);
    snprintf(fresh, sizeof fresh, "%s.new", path);
    FILE *file = fopen(fresh, "w");
    if (!file) return;
    fprintf(file, "%d %d %u %d %d\n", r->attempt, r->starter, r->seed, r->game, r->rec.game.id); /* and its stats' id */
    fclose(file);
    rename(fresh, path);
}

/* A slot's stats from before (run-NN.stats); without that file, what its save's attempt count says. */
static void loadStats(Fleet *f, Run *r, int index) {
    char path[600];
    snprintf(path, sizeof path, "%s/run-%02d.stats", f->saves, index + 1);
    FILE *file = f->saves[0] ? fopen(path, "r") : NULL;
    RunStats *t = &r->stats;
    if (!file) return;
    bool ok = fscanf(file, "%d %d %d %d %d %d %d %d %d %d", &t->games, &t->blackouts, &t->battles, &t->trainerBattles, &t->wins, &t->caught,
                     &t->evolutions, &t->stuck, &t->bestBadges, &t->bestDex) == 10;
    for (int b = 0; ok && b < 8; b++) ok = fscanf(file, "%d", &t->badgeAt[b]) == 1;
    if (ok && fgetc(file) == '\n' && fgets(t->lastBlackout, sizeof t->lastBlackout, file)) t->lastBlackout[strcspn(t->lastBlackout, "\n")] = 0;
    fclose(file);
    if (!ok) memset(t, 0, sizeof *t);
}

/* Picks a run up from its save, if it has one made by this slot's game and starter. */
static bool resumeRun(Fleet *f, Run *r, int index) {
    char path[600];
    int attempt, starter, game = 0, id = 0;
    unsigned seed;
    snprintf(path, sizeof path, "%s/run-%02d.txt", f->saves, index + 1);
    FILE *file = fopen(path, "r");
    bool ok = file && fscanf(file, "%d %d %u %d %d", &attempt, &starter, &seed, &game, &id) >= 3 && attempt > 0 && starter == r->starter && game == r->game;
    if (file) fclose(file);
    snprintf(path, sizeof path, "%s/run-%02d.state", f->saves, index + 1);
    if (!ok || !frLoadState(r->fr, path)) return false;
    r->attempt = attempt, r->seed = seed;
    if (!r->stats.games) r->stats.games = attempt, r->stats.blackouts = attempt - 1; /* from before the stats were kept */
    startBot(f, r);
    if (!(id > 0 && statsResume(&r->rec, r->fr, f->stats, id) && r->rec.game.slot == index && r->rec.game.attempt == attempt))
        statsBegin(&r->rec, r->fr, newId(f), index, attempt, r->game, r->starter, seed, false); /* one it hadn't seen: from here on */
    ledgerReset(&r->ledger);
    r->shownAt = 0, r->shownEnd = r->rec.game.end;
    for (int k = r->badges; k < 8; k++) r->stats.badgeAt[k] = 0; /* none past what the save has (a bad read once put some there) */
    r->savedAt = now();
    printf("Run %d picked up where it left off (attempt %d)\n", index + 1, attempt); /* the log, not the feed: it outlasts restarts */
    return true;
}

/* Rebuilds a run's snapshot and swaps it in; notices catches, evolutions and badges on the way. */
static void publish(Fleet *f, Run *r, int index) {
    RunView *v = &r->next;
    FR *fr = r->fr;
    v->index = index, v->game = r->game, v->attempt = r->attempt, v->starter = r->starter, v->seed = r->seed;
    v->frames = frFrames(fr);
    v->ended = r->ended;
    v->bot = r->bot;
    frState(fr, &v->state);
    frBattle(fr, &v->battle);
    bool focus = f->focus == index;
    if (focus && !r->focused) r->lastFrontier = -100000; /* just opened: map what's in reach now */
    r->focused = focus;
    v->haveMap = focus && v->state.overworld && frMap(fr, &v->map);
    v->enemyCount = 0, v->foe[0] = 0;
    if (v->battle.active && v->battle.trainer) {
        v->enemyCount = frEnemyParty(fr, v->enemy);
        frTrainerName(fr, frOpponent(fr), v->foe);
    }
    memcpy(v->pixels, frPixels(fr), sizeof v->pixels);
    int had = 0;
    for (int n = 1; n <= 386; n++) had += r->owned[n];
    v->ownedCount = v->seenCount = 0;
    v->living = livingOn(fr) ? livingNow(fr)->have : -1;
    for (int mark = 100; mark <= 150; mark += 50) /* (the feed: 100 held, and all of the 150) */
        if (v->living >= mark && r->livingMark < mark) {
            r->livingMark = mark;
            if (mark == 150) event(f, index, EVENT_RECORD, 0, "Living dex complete: all 150 held, one of each");
            else event(f, index, EVENT_RECORD, 0, "Living dex: %d of 150 held", mark);
            printf("Run %d: Living dex %s: %d of 150 held\n", index + 1, mark == 150 ? "complete" : "at", mark);
        }
    for (int n = 1; n <= 386; n++) {
        v->owned[n] = frOwned(fr, n), v->seen[n] = v->owned[n] || frSeen(fr, n);
        v->ownedCount += v->owned[n], v->seenCount += v->seen[n];
        if (!v->owned[n]) r->ownedReads[n] = 0;
        else if (!r->owned[n] && ++r->ownedReads[n] >= STEADY) {
            char name[16];
            frSpeciesName(fr, n, name); /* the first 251 have the same species and national numbers */
            bool hatched = false; /* (from the Day Care's egg: one in the party met at level 0) */
            for (int i = 0; i < v->state.partyCount && !hatched; i++) {
                FRMonData d;
                hatched = frPartyData(fr, i, &d) && !d.egg && frNational(fr, d.speciesId) == n && !d.metLevel;
            }
            if (had) event(f, index, EVENT_CAUGHT, n, "%s %s · #%03d", hatched ? "Hatched" : "Caught", name, n), r->stats.caught++;
            else event(f, index, EVENT_NEWGAME, n, "Picked %s", name);
            r->owned[n] = true; /* once: a read that misses it for a moment mustn't count it twice */
        }
    }
    v->money = frMoney(fr);
    v->balls = r->bot.ball > 0 ? frItemCount(fr, r->bot.ball) : 0;
    static const char *heals[] = {"POTION", "SUPER POTION", "HYPER POTION", "MAX POTION", "FULL RESTORE", "REVIVE"};
    v->heals = 0;
    for (int k = 0; k < 6; k++) v->heals += frItemCount(fr, frItemId(fr, heals[k]));
    if (v->state.evolving && !r->wasEvolving) {
        event(f, index, EVENT_EVOLVE, v->state.party[0].speciesId, "%s is evolving", v->state.party[0].species);
        r->stats.evolutions++;
    }
    r->wasEvolving = v->state.evolving;
    int badges = __builtin_popcount(v->state.badges);
    if (badges != r->badgeRead) r->badgeRead = badges, r->badgeReads = 0;
    else if (r->badgeReads < STEADY && ++r->badgeReads == STEADY && badges > r->badges && badges <= 8) { /* each badge once, once it
                                                                                      holds (a read mid-change can be off either way) */
        event(f, index, EVENT_BADGE, 0, badges == 1 ? "Earned the Boulder Badge" : "Earned badge %d", badges);
        int played = v->state.hours * 3600 + v->state.minutes * 60 + v->state.seconds;
        for (int k = r->badges; k < badges; k++) r->stats.badgeAt[k] = played;
        r->badges = badges;
    }
    int counts[4] = {r->bot.battles, r->bot.trainerBattles, r->bot.wins, r->bot.stuck};
    int *totals[4] = {&r->stats.battles, &r->stats.trainerBattles, &r->stats.wins, &r->stats.stuck};
    for (int k = 0; k < 4; k++)
        if (counts[k] > r->counted[k]) *totals[k] += counts[k] - r->counted[k], r->counted[k] = counts[k];
    if (r->badges > r->stats.bestBadges) r->stats.bestBadges = r->badges;
    if (v->ownedCount > r->stats.bestDex) r->stats.bestDex = v->ownedCount;
    v->stats = r->stats;
    statsSummarize(&r->rec.game, &v->record);
    double t = now();
    if (t - r->shownAt > 1) { /* the whole record, for fleetGame, each second; a Champion's is kept at once */
        if (r->rec.game.end == STATS_CHAMPION && r->shownEnd != STATS_CHAMPION) keep(f, &r->rec.game);
        pthread_mutex_lock(&f->lock);
        memcpy(r->shown, &r->rec.game, sizeof *r->shown);
        statsBests(&r->rec.game, &f->records);
        pthread_mutex_unlock(&f->lock);
        r->shownAt = t, r->shownEnd = r->rec.game.end;
    }
    /* What's left in reach: rescanned every few seconds of game time, while it's free to walk. */
    if (focus && v->haveMap && !v->state.locked && v->frames - r->lastFrontier > 300) {
        frontierScan(fr, v->map.group << 8 | v->map.num, v->state.x, v->state.y, 5, &r->frontier);
        r->lastFrontier = v->frames;
    }
    v->frontier = r->frontier;
    pthread_mutex_lock(&f->lock);
    memcpy(&r->view, v, sizeof *v);
    pthread_mutex_unlock(&f->lock);
}

/* What the fleet's runs have between them, for this run's Pokédex plan (dexFleet): read from each one's published view;
   and from their cards (each run's own, every 5 game seconds), how many of each the others hold to lend (this run counts its
   own as they are, not as its card last had them: a hatchling would count once there and once again), what they lack, and
   what they're breeding (dexFleetHeld): a species every holder had evolved (the starters' first forms) showed as the fleet's,
   came "by trade", and never did. Another run's breeding counts if it's under way and this run's isn't, or else if it's the
   earlier run (two picking the same at once: one goes on). And what they're making for the fleet (dexFleetProviding): another
   run's claim counts if it came first, or at the same moment from an earlier run. */
static void shareFleet(Fleet *f, Run *r, int index) {
    bool owned[387] = {0}, breeding[DEX_SPECIES] = {0}, providing[DEX_SPECIES] = {0};
    uint8_t lack[DEX_SPECIES] = {0}, held[DEX_SPECIES] = {0}; /* (lack: 1, a run of this game lacks it, 2: one of the other; held: how
                                                                  many the other runs hold between them) */
    pthread_mutex_lock(&f->lock);
    bool mine = f->runs[index].card.committed, known = true; /* known: every run's card made (till then, what's held isn't) */
    int claim = f->runs[index].card.providing; /* (two on one: the earlier claim goes on, or the earlier run) */
    double claimAt = f->runs[index].card.provideAt;
    for (int j = 0; j < f->count; j++) {
        for (int n = 1; n < 387; n++) owned[n] |= f->runs[j].view.owned[n];
        const Card *c = &f->runs[j].card;
        known &= c->count > 0;
        for (int n = 1; n <= DEX_KANTO && j != index; n++) held[n] = held[n] + c->copies[n] > 255 ? 255 : held[n] + c->copies[n];
        for (int n = 1; c->count && c->champion && n <= DEX_KANTO; n++) /* (a Champion's: one still in its story gets its own, or
                                       waits for the League as before) */
            if (!c->owned[n]) lack[n] |= f->runs[j].game == r->game ? 1 : 2;
        if (j != index && c->breeding > 0 && c->breeding < DEX_SPECIES && (c->committed != mine ? c->committed : j < index)) breeding[c->breeding] = true;
        if (j != index && c->providing > 0 && c->providing < DEX_SPECIES &&
            (c->providing != claim || c->provideAt < claimAt || (c->provideAt == claimAt && j < index)))
            providing[c->providing] = true;
    }
    uint8_t demand[DEX_SPECIES] = {0}; /* the living dex's seeds the other runs want, of each: this one makes spares for the swaps (see living.h) */
    for (int j = 0; j < f->count; j++) {
        const Card *c = &f->runs[j].card;
        for (int n = 1; j != index && c->living && n < DEX_SPECIES; n++) demand[n] += c->seed[n] && demand[n] < 3;
    }
    pthread_mutex_unlock(&f->lock);
    dexFleet(owned);
    dexFleetHeld(known ? held : NULL, known ? lack : NULL, known ? breeding : NULL);
    dexFleetProviding(known ? providing : NULL);
    dexFleetDemand(demand);
}

static void play(Fleet *f, Run *r, int index, int frames) {
    if (f->newGame[index]) f->newGame[index] = 0, newGame(f, r, index);
    shareFleet(f, r, index);
    if (r->ended) {
        if (r->bot.blackedOut && now() - r->endedAt > 3) newGame(f, r, index);
        return;
    }
    for (int i = 0; i < frames && !r->bot.done; i++) {
        bool was = r->bot.inBattle;
        frRun(r->fr, botStep(&r->bot, r->fr), 1), statsFrame(&r->rec, r->fr, &r->bot), ledgerFrame(&r->ledger, r->fr);
        if (r->bot.inBattle && !was) free(r->battleSave), r->battleSave = frStateBytes(r->fr, &r->battleSize);
    }
    char spend[480];
    if (ledgerLine(&r->ledger, r->fr, index + 1, spend, sizeof spend, r->bot.done)) printf("%s\n", spend); /* (the log: what it spent, and on what) */
    /* Twelve game hours with no battle after the Hall of Fame, said in the log, and again each twelve: a run waiting at a Pokémon Center for what no hunt can get looks
       like one that's playing (all six stood in Centers for two days, for a Graveler nothing could hunt, and the log held only their trades). */
    long frame = frFrames(r->fr);
    if (r->bot.battles != r->quietBattles || frame < r->quietFrom) r->quietBattles = r->bot.battles, r->quietFrom = frame, r->quietSaid = 0;
    else if (frFlag(r->fr, 0x82C) && frame - r->quietFrom >= (r->quietSaid + 1) * 12 * 216000L) {
        r->quietSaid++;
        if (!(livingOn(r->fr) && livingNow(r->fr)->have >= 150)) { /* (a run holding all 150 is done, not stuck) */
            static const char *BALLS[3] = {"ULTRA BALL", "GREAT BALL", "POKé BALL"};
            int balls = 0;
            for (int k = 0; k < 3; k++) balls += frItemCount(r->fr, frItemId(r->fr, BALLS[k]));
            char at[16] = "";
            time_t t = time(NULL);
            struct tm tm;
            if (localtime_r(&t, &tm)) strftime(at, sizeof at, "%H:%M", &tm);
            printf("Run %d: no battle in %d game hours (₽%d, %d balls, %s): %s · %s\n", index + 1, 12 * r->quietSaid, frMoney(r->fr), balls, at, r->bot.goal, r->bot.why);
        }
    }
    if (!strncmp(r->bot.goal, "Soft reset: back", 16) || !strncmp(r->bot.goal, "Put the catch back", 18)) { /* a one-off put back (see bot.c's soft reset): the log keeps each */
        if (strcmp(r->bot.goal, r->resetSeen)) snprintf(r->resetSeen, sizeof r->resetSeen, "%s", r->bot.goal), printf("Run %d: %s · %s\n", index + 1, r->bot.goal, r->bot.why);
    }
    if (r->bot.goneCount != r->goneSeen) { /* one counted gone (knocked out, or fled, with no game kept to put it back to), or back on the list */
        for (int k = r->goneSeen; k < r->bot.goneCount && k < 4; k++) {
            char name[13] = "";
            frSpeciesName(r->fr, r->bot.gone[k], name);
            printf("Run %d: %s is counted gone: nothing to fight now\n", index + 1, name);
        }
        r->goneSeen = r->bot.goneCount;
    }
    if (r->bot.keptFrom != r->keptSeen) { /* an evolution stopped: the fleet's last of a kind a run lacks, kept to lend */
        char name[13] = "";
        r->keptSeen = r->bot.keptFrom;
        if (r->keptSeen > 0) frSpeciesName(r->fr, r->keptSeen, name), printf("Run %d kept %s from evolving: the fleet's last, and a run lacks it\n", index + 1, name);
    }
    if (r->bot.stuck != r->stuckSeen) { /* stuck (it repairs itself): say where, and keep a save to replay it from */
        r->stuckSeen = r->bot.stuck;
        FRState s;
        frState(r->fr, &s);
        char path[256];
        const char *folder = f->saves[0] ? f->saves : "states/fleet";
        snprintf(path, sizeof path, "%s/stuck-%02d-%d-%d.state", folder, index + 1, r->attempt, r->bot.stuck);
        /* Only the last few, and none on a nearly full disk: three runs looping for days wrote 73,000 of these (36 GB),
           filled the mini's disk, and the fleet died with its saves half written. */
        struct statvfs disk;
        bool room = statvfs(folder, &disk) || (double)disk.f_bavail * disk.f_frsize > 5e9;
        if (!room || !frSaveState(r->fr, path)) snprintf(path, sizeof path, "(no save: %s)", room ? "it failed" : "under 5 GB free");
        if (r->bot.stuck > STUCK_KEPT) {
            char old[256];
            snprintf(old, sizeof old, "%s/stuck-%02d-%d-%d.state", folder, index + 1, r->attempt, r->bot.stuck - STUCK_KEPT);
            remove(old);
        }
        printf("Run %d (%s, %s) stuck on %s (%d, %d): %s; saved %s\n", index + 1, GAMES[r->game].name, botStarterName(r->starter),
               frMapLabel(r->fr, s.mapGroup, s.mapNum), s.x, s.y, r->bot.stuckWhy, path);
        event(f, index, EVENT_STUCK, 0, "Stuck, repairing: %s", r->bot.stuckWhy);
        /* Four stalls on one map inside a game hour: its plans start over from nothing, as after a fleet restart (a fresh
           bot from run 5's save at Mt. Ember's foot sailed home at once; its own stood there, self-repairing, for hours) */
        long at = frFrames(r->fr);
        int map = s.mapGroup << 8 | s.mapNum;
        if (map == r->stuckMap && at - r->stuckFirst < 60 * 3600 && at >= r->stuckFirst) r->stuckStreak++;
        else r->stuckMap = map, r->stuckFirst = at, r->stuckStreak = 1;
        if (r->stuckStreak >= 4) {
            printf("Run %d rebooted its plans after %d stalls on %s\n", index + 1, r->stuckStreak, frMapLabel(r->fr, s.mapGroup, s.mapNum));
            event(f, index, EVENT_STUCK, 0, "Plans rebooted after %d stalls here", r->stuckStreak);
            int stuck = r->bot.stuck;
            startBot(f, r);
            r->bot.stuck = r->stuckSeen = stuck, r->stuckStreak = 0;
        }
    }
    if (r->bot.done) { /* the run's over: keep what it learned */
        r->ended = true, r->endedAt = now();
        pthread_mutex_lock(&f->lessonsLock);
        botRemember(&r->bot, f->lessons);
        pthread_mutex_unlock(&f->lessonsLock);
        if (r->bot.blackedOut) {
            FRState s;
            frState(r->fr, &s);
            printf("Run %d (%s, %s) blacked out against %s on %s, %d badges; team:", index + 1, GAMES[r->game].name, botStarterName(r->starter),
                   r->bot.foe, frMapLabel(r->fr, s.mapGroup, s.mapNum), __builtin_popcount(s.badges));
            for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
            char path[256];
            FILE *out = NULL;
            snprintf(path, sizeof path, "%s/blackout-%02d-%d.state", f->saves[0] ? f->saves : "states/fleet", index + 1, r->attempt);
            if (r->battleSave && (out = fopen(path, "wb"))) /* the lost battle from its start, to replay */
                printf("; that battle saved from its start as %s", fwrite(r->battleSave, 1, r->battleSize, out) == r->battleSize ? path : "(failed)"), fclose(out);
            printf("\n");
            event(f, index, EVENT_BLACKOUT, 0, "Blacked out · starting over");
            char place[64];
            worldPretty(frMapLabel(r->fr, s.mapGroup, s.mapNum), place, sizeof place);
            r->stats.blackouts++;
            snprintf(r->stats.lastBlackout, sizeof r->stats.lastBlackout, "%s on %s", r->bot.foe[0] ? r->bot.foe : "wild Pokémon", place);
            event(f, index, EVENT_LESSON, 0, "%s: %s", botStarterName(r->starter), r->bot.lesson);
            statsEnd(&r->rec, r->fr, &r->bot, STATS_BLACKOUT);
        }
        statsSettle(&r->rec, r->fr);
        keep(f, &r->rec.game); /* ended: a blackout's record is final; the Champion's goes on (post-game) */
    }
}

/* Frames due since the last stretch: 60 a second times the speed, caught up after a pause (but not all at once); flat
   out, short stretches, so snapshots keep coming. */
static int due(Fleet *f, double *last, double *owed) {
    double t = now();
    int frames;
    if (f->speed == 0) frames = 30;
    else {
        *owed += (t - *last) * 60 * f->speed;
        frames = *owed > 600 ? 600 : (int)*owed;
        *owed -= frames;
        if (*owed > 600) *owed = 0; /* fell behind: don't try to catch up all at once */
    }
    *last = t;
    return frames;
}

/* Trades (see fleet.h). */

static bool endsWith(const char *s, const char *suffix) {
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && !strcmp(s + n - k, suffix);
}

/* Could a loan take a copy of `nat`? One that trading evolves (Kadabra, Machoke, Graveler, Haunter) comes back as what it becomes, so a living run lends
   it only as a spare into one it's still to get (card, livingWants), or with an Everstone on it; its only one is kept. */
static bool tradeEvolves(const DexTable *table, int nat) {
    for (int k = 0; k < table->count; k++)
        if (table->sources[k].how == DEX_EVOLVE && table->sources[k].method == 5 && table->sources[k].from == nat) return true;
    return false;
}

static bool lendable(FR *fr, const DexTable *table, int nat, bool living, bool everstone) {
    if (everstone || !living) return true;
    for (int k = 0; k < table->count; k++)
        if (table->sources[k].how == DEX_EVOLVE && table->sources[k].method == 5 && table->sources[k].from == nat && livingWants(fr, nat, table->sources[k].species)) return true;
    return !tradeEvolves(table, nat);
}

void fleetCopies(FR *fr, uint8_t copies[DEX_KANTO + 1]) {
    memset(copies, 0, DEX_KANTO + 1);
    /* What counts is what a loan could take: a copy a living run keeps, because lending it would evolve it, read as "another run has it" to the Pokédex plan of one
       that lacked it, and run 3 waited at 148 of 150 for two days on a Kadabra that five runs "held" and a Graveler that one did, none to lend (dexProvide makes
       what no run holds to lend: see mustMake, which this left unmade). */
    int everstone = frItemId(fr, "EVERSTONE");
    const DexTable *table = dexTable(fr);
    bool living = frFlag(fr, 0x82C) && livingOn(fr);
    FRMonData d;
    for (int i = 0; i < 6; i++) { /* (one read mid-change isn't the end of the party) */
        int nat = frPartyData(fr, i, &d) && !d.egg ? frNational(fr, d.speciesId) : 0;
        if (nat > 0 && nat <= DEX_KANTO && copies[nat] < 255 && lendable(fr, table, nat, living, d.item == everstone)) copies[nat]++;
    }
    if (!frFlag(fr, 0x82C)) return; /* (the PC's are lent once taken out, after the Hall of Fame: see match) */
    static _Thread_local FRStored st[420];
    for (int i = 0, n = frStored(fr, st, 420); i < n; i++) {
        int nat = frNational(fr, st[i].speciesId);
        if (nat > 0 && nat <= DEX_KANTO && copies[nat] < 255 && lendable(fr, table, nat, living, false)) copies[nat]++;
    }
    FRDaycare dc; /* (the Day Care's two: a parent away for a hatch is still held, as dex.c's ownCopies counts it; not a Ditto, which
                     stays with her for every egg and is never taken out to lend: runs 2-5 each read as holding one, and what lacked
                     it waited on a loan no one could make) */
    int ditto = dexTable(fr)->ditto;
    if (frDaycare(fr, &dc))
        for (int k = 0; k < 2; k++) {
            int nat = dc.species[k] ? frNational(fr, dc.species[k]) : 0;
            if (nat > 0 && nat <= DEX_KANTO && nat != ditto && copies[nat] < 255 && !tradeEvolves(table, nat)) copies[nat]++; /* (nor one that trades into something: it can't be lent from there) */
        }
}

int fleetShareFrom(FR *fr, const char *folder, int self) {
    static const char *roms[2] = {"1636 - Pokemon Fire Red (U)(Squirrels).gba", "Pokemon - Leaf Green Version (U) (V1.1).gba"};
    static bool owned[DEX_SPECIES];
    static uint8_t held[DEX_SPECIES], lack[DEX_SPECIES];
    memset(owned, 0, sizeof owned), memset(held, 0, sizeof held), memset(lack, 0, sizeof lack);
    int game = frRead(fr, 0x080000AC, 4) == ('B' | 'P' << 8 | 'G' << 16 | 'E' << 24), runs = 0;
    for (int j = 0; j < FLEET_MAX; j++) {
        char path[600];
        int attempt, starter, theirs = 0;
        unsigned seed;
        snprintf(path, sizeof path, "%s/run-%02d.txt", folder, j + 1);
        FILE *file = fopen(path, "r");
        bool ok = file && fscanf(file, "%d %d %u %d", &attempt, &starter, &seed, &theirs) >= 4;
        if (file) fclose(file);
        if (!ok && j != self) continue;
        FR *them = j == self ? fr : frOpen(roms[theirs & 1], GAMES[theirs & 1].symbols);
        snprintf(path, sizeof path, "%s/run-%02d.state", folder, j + 1);
        if (!them || (j != self && !frLoadState(them, path))) {
            if (them && them != fr) frClose(them);
            continue;
        }
        if (j == self) theirs = game;
        else dexForget(them), livingForget(them); /* (a game just loaded is at frame 0, and frOpen may hand back the last donor's address: what's cached for it is not this game's) */
        uint8_t copies[DEX_KANTO + 1];
        fleetCopies(them, copies);
        bool champion = frFlag(them, 0x82C);
        for (int n = 1; n < DEX_SPECIES; n++) owned[n] |= frOwned(them, n);
        for (int n = 1; n <= DEX_KANTO; n++) {
            if (j != self) held[n] = held[n] + copies[n] > 255 ? 255 : held[n] + copies[n];
            if (champion && !frOwned(them, n)) lack[n] |= theirs == game ? 1 : 2;
        }
        runs++;
        if (them != fr) dexForget(them), livingForget(them), frClose(them); /* (fleetCopies made their plans: frOpen may hand back this address, to a cache that thinks it's current) */
    }
    dexFleet(owned);
    dexFleetHeld(held, lack, NULL);
    return runs;
}

/* A run's card, from its own game, every 5 game seconds. */
static void card(Fleet *f, Run *r) {
    static _Thread_local Card c;
    memset(&c, 0, sizeof c);
    FR *fr = r->fr;
    FRState s;
    frState(fr, &s);
    const DexTable *table = dexTable(fr);
    int everstone = frItemId(fr, "EVERSTONE"), standing = 0;
    for (int i = 0; i < s.partyCount; i++) standing += s.party[i].hp > 0;
    const char *label = frMapLabel(fr, s.mapGroup, s.mapNum);
    c.open = !r->ended && !r->bot.done && s.partyCount >= 2 && frFlag(fr, FR_FLAG_GOT_POKEDEX) && strncmp(label, "PokemonLeague_", 14) &&
             !strstr(label, "SafariZone"); /* (no Cable Club from the Elite Four's rooms; leaving the Safari Zone ends it) */
    WorldRoute route;
    c.near = c.open && s.overworld && !s.battle && !s.locked && r->bot.activity != BOT_GYM &&
             worldRoute(fr, s.mapGroup << 8 | s.mapNum, s.x, s.y, 3, ^bool(int map, int area) {
                 (void)area;
                 return endsWith(frMapLabel(fr, map >> 8, map & 255), "_PokemonCenter_2F");
             }, &route);
    bool idle = frFlag(fr, 0x82C) && frFrames(fr) < r->bot.huntAfter; /* waiting at a Pokémon Center with nothing it can get
                                                                            itself: trades are all it's there for */
    c.rested = !r->tradedAt || frFrames(fr) - r->tradedAt > (idle ? 3 : 30) * 3600;
    c.national = frFlag(fr, 0x840); /* FLAG_SYS_NATIONAL_DEX */
    for (int i = 0; i < s.partyCount; i++) {
        FRMonData d;
        if (!frPartyData(fr, i, &d)) continue;
        c.count = i + 1;
        c.party[i].species = frNational(fr, d.speciesId), c.party[i].personality = d.personality;
        c.party[i].fit = !d.egg && standing - (s.party[i].hp > 0) > 0;
        c.party[i].egg = d.egg;
        bool living = frFlag(fr, 0x82C) && livingOn(fr);
        for (int k = 0; k < table->count && d.item != everstone; k++) /* a trade evolution (method 5: no item needed) */
            if (table->sources[k].how == DEX_EVOLVE && table->sources[k].method == 5 && table->sources[k].from == c.party[i].species) {
                if (!living || livingWants(fr, c.party[i].species, table->sources[k].species)) c.party[i].into = table->sources[k].species; /* (the living dex:
                                       only a spare, into one it's still to get) */
                else c.party[i].fit = false; /* ...any other would come back evolved, and the last of its kind gone: not lent at all */
            }
    }
    if (frFlag(fr, 0x82C)) { /* the PC's, lent once it's taken out (see match) */
        static _Thread_local FRStored st[420];
        bool listed[DEX_KANTO + 1] = {0};
        for (int i = 0; i < c.count; i++) listed[c.party[i].species > 0 && c.party[i].species <= DEX_KANTO ? c.party[i].species : 0] = true;
        for (int i = 0, n = frStored(fr, st, 420); i < n && c.storedCount < 160; i++) {
            int nat = frNational(fr, st[i].speciesId);
            if (nat <= 0 || nat > DEX_KANTO || listed[nat]) continue;
            listed[nat] = true;
            int into = 0;
            bool living = livingOn(fr), unwanted = false;
            for (int k = 0; k < table->count && !into; k++)
                if (table->sources[k].how == DEX_EVOLVE && table->sources[k].method == 5 && table->sources[k].from == nat) {
                    if (!living || livingWants(fr, nat, table->sources[k].species)) into = table->sources[k].species;
                    else unwanted = true;
                }
            if (unwanted && !into) continue; /* (the living dex: it'd come back evolved, the last of its kind gone: not lent) */
            c.stored[c.storedCount++] = (typeof(c.stored[0])){nat, st[i].speciesId, st[i].box, st[i].slot, st[i].level, into};
        }
    }
    fleetCopies(fr, c.copies);
    c.living = frFlag(fr, 0x82C) && livingOn(fr);
    if (c.living) { /* the living dex's swaps (see match): the seeds it wants, and one to give of each species it has to spare */
        const Living *lv = livingNow(fr);
        for (int n = 1; n < DEX_SPECIES; n++) c.seed[n] = lv->how[n] == LV_SEED && lv->make[n] > 0; /* (a baby's too: Smoochum for a Jynx) */
        bool test = getenv("FR_TEST_SWAP") != NULL; /* TEST: every one in the PC is for swapping, and every species it lacks wanted (to try the swap itself) */
        for (int n = 1; test && n <= DEX_KANTO; n++) c.seed[n] = lv->held[n] == 0;
        for (int n = 1; n < DEX_SPECIES; n++) {
            int spare = test ? lv->held[n] : livingGive(fr, n);
            c.give[n] = spare > 255 ? 255 : spare;
        }
        static _Thread_local FRStored given[420];
        int stored = frStored(fr, given, 420);
        for (int i = 0; i < stored; i++) { /* the PC's (the lowest level of each kind: the best stay) */
            int nat = frNational(fr, given[i].speciesId);
            if (nat <= 0 || nat >= DEX_SPECIES || !c.give[nat] || frStoredShiny(fr, given[i].box, given[i].slot)) continue; /* (a shiny's kept: the bank's) */
            int k = 0;
            while (k < c.giveCount && c.gives[k].species != nat) k++;
            if (k == c.giveCount && k < 120) c.gives[c.giveCount++] = (typeof(c.gives[0])){nat, given[i].speciesId, given[i].box, given[i].slot, 1000, -1, 0};
            if (k < c.giveCount && given[i].level < c.gives[k].level)
                c.gives[k] = (typeof(c.gives[0])){nat, given[i].speciesId, given[i].box, given[i].slot, given[i].level, -1, 0};
        }
        for (int i = 1; i < c.count; i++) { /* ...or the party's (not its lead), for a kind with no spare in the PC */
            int nat = c.party[i].species;
            FRMonData mon;
            if (nat <= 0 || nat >= DEX_SPECIES || !c.give[nat] || !c.party[i].fit || c.party[i].egg || !frPartyData(fr, i, &mon) || frShiny(mon.personality, mon.otId)) continue;
            int k = 0;
            while (k < c.giveCount && c.gives[k].species != nat) k++;
            if (k == c.giveCount && k < 120) c.gives[c.giveCount++] = (typeof(c.gives[0])){nat, s.party[i].speciesId, 0, 0, s.party[i].level, i, c.party[i].personality};
        }
    }
    c.breeding = r->bot.breedFor, c.committed = r->bot.breedActive, c.champion = frFlag(fr, 0x82C);
    c.providing = r->bot.provideFor > 0 && r->bot.provideFor <= DEX_KANTO ? r->bot.provideFor : 0;
    c.provideAt = c.providing && c.providing == r->card.providing ? r->card.provideAt : now(); /* (its own card: only this thread
                                                                                                  writes it) */
    if (c.providing != r->card.providing) { /* (the log: who's making what for the fleet, as it changes) */
        char name[13] = "", from[13] = "";
        if (c.providing) frSpeciesName(fr, c.providing, name);
        if (r->bot.provideFrom) frSpeciesName(fr, r->bot.provideFrom, from);
        if (c.providing) printf("Run %d makes %s for the fleet: %s%s\n", r->index + 1, name, r->bot.provideHow == DEX_PROVIDE_CATCH ? "caught" : "raised from ",
                                r->bot.provideHow == DEX_PROVIDE_CATCH ? "" : from);
        else printf("Run %d makes nothing for the fleet now\n", r->index + 1);
    }
    const DexPlan *plan = &r->bot.dex; /* (the bot keeps it current) */
    for (int n = 1; n <= DEX_KANTO; n++) {
        const DexEntry *e = &plan->e[n];
        c.owned[n] = frOwned(fr, n);
        c.wants[n] = e->action == DEX_GET && (e->how == DEX_VERSION || e->how == DEX_RUN || e->how == DEX_EVOLVE);
        if (c.wants[n] && e->how == DEX_EVOLVE) { /* ...an evolution, only by trading */
            c.wants[n] = false;
            for (int k = 0; k < table->count; k++)
                c.wants[n] |= table->sources[k].how == DEX_EVOLVE && table->sources[k].method == 5 && table->sources[k].species == n && table->sources[k].from == e->from;
        }
    }
    pthread_mutex_lock(&f->lock);
    c.open &= r->tradeAfter <= now();
    r->card = c;
    pthread_mutex_unlock(&f->lock);
}

/* What one side gets out of a trade: these species, each once, if new to its Pokédex: 3 for one its plan wants by
   trade (counted in *wanted), 1 for any other. */
static int worth(const Card *c, const int species[3], int *wanted) {
    int n = 0;
    for (int k = 0; k < 3; k++) {
        int s = species[k];
        bool again = (k > 0 && s == species[0]) || (k > 1 && s == species[1]);
        if (s > 0 && s <= DEX_KANTO && !c->owned[s] && !again) n += c->wants[s] ? 3 : 1, *wanted += c->wants[s];
    }
    return n;
}

/* Lent where trading evolves it (it comes back as what it becomes), the fleet's last of a kind that a Champion still lacks is
   spent: not unless the one it goes to lacks it (it's for them, and the fleet makes another for the rest, see dexProvide). Before
   its Hall of Fame a run keeps nothing back. (Under the lock.) */
static bool spent(Fleet *f, int lender, int species, int to) {
    if (species <= 0 || species > DEX_KANTO || !f->runs[lender].card.champion || !f->runs[to].card.owned[species]) return false;
    int held = 0;
    bool lacked = false;
    for (int j = 0; j < f->count; j++) {
        const Card *c = &f->runs[j].card;
        held += c->copies[species];
        lacked |= j != to && c->count && c->champion && !c->owned[species];
    }
    return held <= 1 && lacked;
}

/* Each time a card's renewed, with none on: the best trade there is between two open runs, both near a Cable Club.
   Each lends one of its party and gets it back (so nothing's lost, nothing disobeys, no team's broken up). What it's
   worth: a party member that comes back evolved (Kadabra, Machoke, Graveler, Haunter), 5 each, always worth a trip; the
   species new to each Pokédex, the plan's wants 3 and any other 1. It takes an evolution or a want, so trades come from
   the team and the plans; and without an evolution, both rested since their last. The rules: party only, no eggs,
   never a party's last one able to fight, nothing past Mew unless both have the National Pokédex, and an Everstone
   means no evolution. */
static void match(Fleet *f) {
    pthread_mutex_lock(&f->lock);
    if (f->trade.state != SWAP_OFF || f->stopping) return (void)pthread_mutex_unlock(&f->lock);
    int best = 0, pick[4] = {0};
    for (int i = 0; i < f->count; i++)
        for (int j = i + 1; j < f->count; j++) {
            const Card *x = &f->runs[i].card, *y = &f->runs[j].card;
            if (!x->open || !y->open || !x->near || !y->near) continue;
            for (int a = 0; a < x->count; a++)
                for (int b = 0; b < y->count; b++) {
                    bool past = x->party[a].species > DEX_KANTO || y->party[b].species > DEX_KANTO;
                    if (!x->party[a].fit || !y->party[b].fit || (past && !(x->national && y->national))) continue;
                    if ((x->party[a].into && spent(f, i, x->party[a].species, j)) || (y->party[b].into && spent(f, j, y->party[b].species, i)))
                        continue; /* (the fleet's last of a kind a Champion lacks, evolved by the trade: see spent) */
                    /* x gets y's (and what it evolves into, at x) and its own back evolved; so does y */
                    int wantX = 0, wantY = 0, forX[3] = {y->party[b].species, y->party[b].into, x->party[a].into},
                        forY[3] = {x->party[a].species, x->party[a].into, y->party[b].into};
                    int score = worth(x, forX, &wantX) + worth(y, forY, &wantY), evolves = !!x->party[a].into + !!y->party[b].into, wanted = wantX + wantY;
                    if ((!x->champion && !wantX && !x->party[a].into) || (!y->champion && !wantY && !y->party[b].into))
                        continue; /* (one still on its way to the League only trades for its own gain: run 1, training for the League,
                                     was pulled to the Cable Club again and again to lend its party to the post-game runs) */
                    if (!evolves && (!x->rested || !y->rested)) continue;
                    score += 5 * evolves, wanted += evolves;
                    if (wanted && score > best) best = score, pick[0] = i, pick[1] = j, pick[2] = a, pick[3] = b;
                }
        }
    /* None from the parties: one from a PC (after the Hall of Fame) that the other's plan wants, for any of its party, each
       back after. The lender takes it out first (see tradeTurn). Four runs sat idle with what they wanted in others' PCs. */
    int pcSide = -1, pcIndex = -1;
    for (int i = 0; i < f->count && !best; i++)
        for (int j = 0; j < f->count; j++) {
            const Card *x = &f->runs[i].card, *y = &f->runs[j].card; /* x lends from its PC to y */
            if (i == j || !x->open || !y->open || !x->near || !y->near || !x->rested || !y->rested) continue;
            for (int k = 0; k < x->storedCount; k++) {
                int s = x->stored[k].species;
                bool evolves = x->living && x->stored[k].into; /* (the living dex's: a spare that trading evolves, its plan wants made: lent for anything) */
                if ((!evolves && (y->owned[s] || !y->wants[s])) || (x->stored[k].into && !x->living && spent(f, i, s, j))) continue;
                for (int b = 0; b < y->count; b++) {
                    if (!y->party[b].fit || y->party[b].species > DEX_KANTO || (y->party[b].into && spent(f, j, y->party[b].species, i))) continue;
                    int wanted = evolves, forY[3] = {s, 0, 0}, forX[3] = {y->party[b].species, y->party[b].into, 0};
                    int score = evolves ? 5 + 5 * !!y->party[b].into : worth(y, forY, &wanted) + worth(x, forX, &wanted);
                    if (evolves) wanted += !!y->party[b].into;
                    if (wanted && score > best) {
                        best = score, pcIndex = k;
                        pick[0] = i < j ? i : j, pick[1] = i < j ? j : i, pcSide = i < j ? 0 : 1;
                        pick[2 + !pcSide] = b, pick[2 + pcSide] = -1;
                    }
                }
            }
        }
    /* The living dex's swaps (the seeds a game can't make: another version's, the other starters, a fossil's other kind): each gives one it has to
       spare that the other wants, kept, one trade. Both wanting something is worth 10 each; one wanting, the other gives any spare it has. They come first:
       what's lent and returned changes nothing for a living dex but a trade evolution. */
    int swap[4] = {0, 0, -1, -1}, swapBest = 0;
    for (int i = 0; i < f->count; i++)
        for (int j = i + 1; j < f->count; j++) {
            const Card *x = &f->runs[i].card, *y = &f->runs[j].card;
            if (!x->living || !y->living || !x->open || !y->open || !x->near || !y->near || !x->rested || !y->rested) continue;
            int a = -1, b = -1, score = 0;
            bool national = x->national && y->national; /* (past Mew, the Johto babies and the rest: only with the National Pokédex on both) */
            for (int k = 0; k < x->giveCount; k++)
                if (y->seed[x->gives[k].species] && (national || x->gives[k].species <= DEX_KANTO)) a = k, score += 10;
            for (int k = 0; k < y->giveCount; k++)
                if (x->seed[y->gives[k].species] && (national || y->gives[k].species <= DEX_KANTO)) b = k, score += 10;
            if (a < 0 && b < 0) continue;
            if (a < 0) /* (nothing the other wants: any spare of its own, the lowest level, for the one it gets) */
                for (int k = 0; k < x->giveCount; k++)
                    if ((national || x->gives[k].species <= DEX_KANTO) && (b < 0 || x->gives[k].species != y->gives[b].species) &&
                        (a < 0 || x->gives[k].level < x->gives[a].level))
                        a = k;
            if (a < 0) continue;
            if (b < 0)
                for (int k = 0; k < y->giveCount; k++)
                    if ((national || y->gives[k].species <= DEX_KANTO) && y->gives[k].species != x->gives[a].species && (b < 0 || y->gives[k].level < y->gives[b].level)) b = k;
            if (b >= 0 && score > swapBest) swapBest = score, swap[0] = i, swap[1] = j, swap[2] = a, swap[3] = b;
        }
    int species[2] = {0};
    if (swapBest) {
        const Card *x = &f->runs[swap[0]].card, *y = &f->runs[swap[1]].card;
        f->trade.state = SWAP_ON, f->trade.permanent = true, f->trade.parked = f->trade.ready[0] = f->trade.ready[1] = false;
        f->trade.run[0] = swap[0], f->trade.run[1] = swap[1];
        for (int side = 0; side < 2; side++) {
            const Card *c = side ? y : x;
            int k = swap[2 + side];
            const typeof(c->gives[0]) *g = &c->gives[k];
            f->trade.fromPc[side] = g->party < 0;
            if (g->party < 0) f->trade.lend[side] = (typeof(f->trade.lend[0])){g->species, g->id, g->box, g->slot, g->level};
            f->trade.slot[side] = g->party, f->trade.personality[side] = g->party < 0 ? 0 : g->personality;
            species[side] = f->trade.species[side] = g->species;
        }
        pthread_mutex_unlock(&f->lock);
        printf("Swap lined up: run %d's #%03d for run %d's #%03d (worth %d)\n", swap[0] + 1, species[0], swap[1] + 1, species[1], swapBest);
        return;
    }
    f->trade.permanent = false;
    if (best) {
        const Card *x = &f->runs[pick[0]].card, *y = &f->runs[pick[1]].card;
        f->trade.state = SWAP_ON, f->trade.parked = f->trade.ready[0] = f->trade.ready[1] = false;
        f->trade.run[0] = pick[0], f->trade.run[1] = pick[1];
        for (int side = 0; side < 2; side++) {
            const Card *c = side ? y : x;
            f->trade.fromPc[side] = side == pcSide;
            if (side == pcSide) memcpy(&f->trade.lend[side], &c->stored[pcIndex], sizeof f->trade.lend[side]);
            f->trade.slot[side] = side == pcSide ? -1 : pick[2 + side];
            f->trade.personality[side] = side == pcSide ? 0 : c->party[pick[2 + side]].personality;
            species[side] = side == pcSide ? c->stored[pcIndex].species : c->party[pick[2 + side]].species;
            f->trade.species[side] = species[side];
        }
    }
    pthread_mutex_unlock(&f->lock);
    if (best) printf("Trade lined up: run %d's #%03d for run %d's #%03d (worth %d)\n", pick[0] + 1, species[0], pick[1] + 1, species[1], best);
}

/* Is its game with the leader of its trade (runPair)? Then its thread keeps off it. */
static bool lentOut(Fleet *f, int index) {
    pthread_mutex_lock(&f->lock);
    bool lent = f->trade.state != SWAP_OFF && f->trade.run[1] == index && f->trade.parked;
    pthread_mutex_unlock(&f->lock);
    return lent;
}

/* A run's screen and what it's doing, from the thread running its trade (the rest of its snapshot waits: its map and
   plans are its own thread's to read). */
static void showTrade(Fleet *f, Run *r) {
    FRState s;
    frState(r->fr, &s);
    pthread_mutex_lock(&f->lock);
    memcpy(r->screen, frPixels(r->fr), sizeof r->screen);
    memcpy(r->view.pixels, r->screen, sizeof r->screen);
    r->screenFrames = r->view.frames = frFrames(r->fr);
    r->view.state = s, r->view.haveMap = false;
    r->view.bot.activity = r->bot.activity;
    memcpy(r->view.bot.goal, r->bot.goal, sizeof r->bot.goal);
    pthread_mutex_unlock(&f->lock);
}

/* The trade lined up, both games on this (the leader's) thread: saved as they are, linked and stepped at the fleet's
   speed, their screens and goals kept current, and unlinked. Any failure, or the fleet stopping, loads the saves back. */
static void runPair(Fleet *f) {
    pthread_mutex_lock(&f->lock);
    if (f->trade.state != SWAP_ON || !f->trade.parked) return (void)pthread_mutex_unlock(&f->lock); /* called off (the fleet
                                                                     stopping): the other may be saving its game already */
    f->trade.state = SWAP_LINKED;
    int index[2] = {f->trade.run[0], f->trade.run[1]}, slot[2] = {f->trade.slot[0], f->trade.slot[1]};
    bool keep = f->trade.permanent; /* a swap (the living dex's seeds): one trade, each keeps the other's; else two, each its own back */
    pthread_mutex_unlock(&f->lock);
    Run *runs[2] = {&f->runs[index[0]], &f->runs[index[1]]};
    char saved[2][600], names[2][13];
    FRMonData sent[2];
    uint8_t had[2][49] = {{0}}, seen[49];
    const char *why = f->saves[0] ? NULL : "no saves folder to go back to";
    for (int i = 0; i < 2 && !why; i++) {
        snprintf(saved[i], sizeof saved[i], "%s/trade-%02d.state", f->saves, index[i] + 1);
        if (!frSaveState(runs[i]->fr, saved[i]) || !frPartyData(runs[i]->fr, slot[i], &sent[i])) why = "couldn't save first";
        frDexFlags(runs[i]->fr, had[i], seen);
        frSpeciesName(runs[i]->fr, sent[i].speciesId, names[i]); /* (its species, not its nickname: a hatched one's reads as ???) */
        runs[i]->bot.activity = BOT_TRADE;
    }
    for (int i = 0; i < 2 && !why; i++) statsTradeBegin(&runs[i]->rec, runs[i]->fr, slot[i], runs[!i]->rec.game.id, index[!i]);
    int tries = 0;
again:;
    Trade *x = why ? NULL : tradeOpen(runs[0]->fr, runs[1]->fr, slot[0], slot[1], keep ? 1 : 2);
    double last = now(), owed = 0, shown = 0;
    int state = x ? TRADE_GOING : TRADE_FAILED;
    while (state == TRADE_GOING) {
        if (f->stopping) {
            why = "the fleet stopped";
            break;
        }
        if (f->paused) {
            last = now();
            usleep(10000);
            continue;
        }
        int frames = due(f, &last, &owed);
        for (int k = 0; k < frames && state == TRADE_GOING; k++) {
            state = tradeRun(x, 1);
            for (int i = 0; i < 2; i++) statsFrame(&runs[i]->rec, runs[i]->fr, &runs[i]->bot);
        }
        if (now() - shown > 1 / 30.0) {
            for (int i = 0; i < 2; i++) {
                snprintf(runs[i]->bot.goal, sizeof runs[i]->bot.goal, "Trading %s with run %d: %s", names[i], index[!i] + 1, tradeStage(x, i));
                showTrade(f, runs[i]);
            }
            shown = now();
        }
        if (f->speed) usleep(4000);
    }
    char failed[96] = "";
    if (!why && state != TRADE_DONE) why = strcpy(failed, tradeWhy(x)); /* (kept past tradeClose) */
    long frames = x ? tradeFrames(x) : 0;
    tradeClose(x);
    for (int i = 0; i < 2 && !why && x; i++) { /* there and back: each has its own in that slot again, or it's all put back (a swap: the other's) */
        FRMonData back;
        if (!frPartyData(runs[i]->fr, slot[i], &back) || back.personality != sent[keep ? !i : i].personality)
            why = strcpy(failed, keep ? "the swap didn't happen" : "not everyone came back");
    }
    if (why && x && strstr(why, "link") && !f->stopping && tries < 2) { /* a link error is the two games' timing (the same pair a
                                                       frame apart goes through): both back, the leader a frame or two on, again */
        for (int i = 0; i < 2; i++) frLoadState(runs[i]->fr, saved[i]);
        frRun(runs[0]->fr, 0, ++tries);
        printf("Trade between runs %d and %d: %s; trying again\n", index[0] + 1, index[1] + 1, why);
        why = NULL;
        goto again;
    }
    for (int i = 0; i < 2; i++) {
        Run *r = runs[i];
        if (why && x) frLoadState(r->fr, saved[i]); /* (nothing to undo if it never linked) */
        statsTradeEnd(&r->rec, r->fr, !x ? 0 : why ? 2 : 1); /* (its record goes back with it) */
        FRMonData back;
        uint8_t owned[49];
        frDexFlags(r->fr, owned, seen);
        int fresh = 0, newest = 0;
        for (int n = 0; n < 49 * 8; n++)
            if (owned[n / 8] >> n % 8 & 1 && !(had[i][n / 8] >> n % 8 & 1)) fresh++, newest = n + 1;
        if (!why && keep && frPartyData(r->fr, slot[i], &back)) { /* a swap: what it gave, what it got (evolved, if trading does that) */
            char got[13], gave[13];
            frSpeciesName(r->fr, back.speciesId, got), frSpeciesName(r->fr, sent[i].speciesId, gave); /* (not its nickname) */
            event(f, index[i], EVENT_TRADE, frNational(r->fr, back.speciesId), "Swapped with run %d: gave %s, got %s for the living dex", index[!i] + 1, gave, got);
        } else if (!why && frPartyData(r->fr, slot[i], &back)) {
            char into[13];
            frSpeciesName(r->fr, back.speciesId, into);
            if (back.speciesId != sent[i].speciesId)
                event(f, index[i], EVENT_TRADE, frNational(r->fr, back.speciesId), "Traded with run %d: %s came back as %s, +%d in the Pokédex", index[!i] + 1,
                      names[i], into, fresh);
            else event(f, index[i], EVENT_TRADE, newest, "Traded with run %d: lent %s, +%d in the Pokédex", index[!i] + 1, names[i], fresh);
        }
        readDex(r->fr, r->owned); /* what the trade brought isn't a catch */
        memset(r->ownedReads, 0, sizeof r->ownedReads);
        r->savedAt = 0; /* saved straight away, traded or put back */
        r->waitFrom = 0;
        if (!why) r->tradedAt = frFrames(r->fr);
        showTrade(f, r);
    }
    printf("Trade between runs %d and %d %s after %ld frames%s%s\n", index[0] + 1, index[1] + 1, why ? "failed" : "done", frames, why ? ": " : "", why ? why : "");
    if (why && x && !f->stopping) event(f, index[0], EVENT_TRADE, 0, "Trade with run %d failed: %s", index[1] + 1, why);
    botTraded(&runs[0]->bot, runs[0]->fr); /* (the other's own thread does its, when it's back) */
    pthread_mutex_lock(&f->lock);
    f->trade.state = SWAP_OFF, f->trade.parked = false;
    for (int i = 0; i < 2; i++) runs[i]->card.open = false, runs[i]->tradeAfter = why ? now() + 1800 : 0;
    pthread_mutex_unlock(&f->lock);
}

/* A run's part in the trade lined up, between stretches of play: its bot to a Cable Club (while what it lends is still
   in its party) and waiting there, its game running. Once both are there the other parks and the leader runs the pair.
   5 game minutes to get there and 3 to wait, or it's called off. True when its game isn't its own to play now. */
static bool tradeTurn(Fleet *f, Run *r, int index) {
    pthread_mutex_lock(&f->lock);
    int side = f->trade.state == SWAP_OFF ? -1 : f->trade.run[0] == index ? 0 : f->trade.run[1] == index ? 1 : -1;
    uint32_t who = side >= 0 ? f->trade.personality[side] : 0;
    int other = side >= 0 ? f->trade.run[!side] : 0, mine = side >= 0 ? f->trade.species[side] : 0, theirs = side >= 0 ? f->trade.species[!side] : 0;
    bool pc = side >= 0 && !who && f->trade.fromPc[side];
    typeof(f->trade.lend[0]) lend = pc ? f->trade.lend[side] : (typeof(f->trade.lend[0])){0};
    pthread_mutex_unlock(&f->lock);
    if (pc) { /* lent from the PC: once it's in the party, it's who's lent; till then the bot takes it out (botTrade's fetch) */
        FRState s;
        frState(r->fr, &s);
        for (int i = 0; i < s.partyCount && !who; i++) {
            FRMonData d;
            if (s.party[i].speciesId == lend.id && s.party[i].level == lend.level && frPartyData(r->fr, i, &d)) who = d.personality;
        }
        pthread_mutex_lock(&f->lock);
        if (who && f->trade.state != SWAP_OFF && f->trade.run[side] == index) f->trade.personality[side] = who, f->trade.fromPc[side] = false;
        pthread_mutex_unlock(&f->lock);
        r->bot.tradeBox = lend.box, r->bot.tradeSlot = lend.slot, r->bot.tradeSpecies = who ? 0 : lend.id, r->bot.tradeLevel = lend.level;
    }
    if (side < 0) {
        if (r->bot.trade) botTraded(&r->bot, r->fr); /* called off, or over */
        r->waitFrom = 0;
        return false;
    }
    long at = frFrames(r->fr);
    if (!r->bot.trade) {
        char a[13], b[13];
        frSpeciesName(r->fr, mine, a), frSpeciesName(r->fr, theirs, b); /* (Kanto's: species and national numbers agree) */
        char what[96];
        if (f->trade.permanent) snprintf(what, sizeof what, "Swap %s for run %d's %s, kept", a, other + 1, b);
        else snprintf(what, sizeof what, "Trade %s for run %d's %s, and back", a, other + 1, b);
        botTrade(&r->bot, r->fr, what);
        r->tradeSince = at, r->waitFrom = 0;
    }
    bool there = r->bot.tradeReady;
    if (there && !r->waitFrom) r->waitFrom = at;
    int slot = -1;
    FRState s;
    frState(r->fr, &s);
    for (int i = 0; i < s.partyCount; i++) {
        FRMonData d;
        if (frPartyData(r->fr, i, &d) && d.personality == who) slot = i;
    }
    bool gone = there && slot < 0; /* (put in the PC since its card was made: a fresh look will do) */
    const char *off = r->ended || r->bot.done ? "its game is over"
                    : !r->waitFrom && at - r->tradeSince > 5 * 3600 ? "no Cable Club in 5 game minutes"
                    : r->waitFrom && at - r->waitFrom > 3 * 3600 ? "waited 3 game minutes for the other"
                    : gone ? "what it lends isn't in its party" : NULL;
    if (off) {
        pthread_mutex_lock(&f->lock);
        bool swap = f->trade.permanent; /* (a swap, one of dozens for the living dex: tried again in five minutes; a lend, half an hour) */
        pthread_mutex_unlock(&f->lock);
        callOff(f, index, off, gone ? 60 : swap ? 300 : 1800);
        botTraded(&r->bot, r->fr);
        r->waitFrom = 0;
        return false;
    }
    pthread_mutex_lock(&f->lock);
    f->trade.ready[side] = there;
    if (there) f->trade.slot[side] = slot;
    if (side == 1 && there && f->trade.ready[0]) f->trade.parked = true; /* from here its thread keeps off its game */
    bool parked = f->trade.parked;
    pthread_mutex_unlock(&f->lock);
    if (side == 1) return parked;
    if (!parked || !there) return false;
    runPair(f);
    return true;
}

/* The fleet's records, every 10 seconds, over every game kept and every run's own; one changing hands goes to the feed. */
static void records(Fleet *f) {
    char news[8][96];
    int newsSlot[8], newsCount = 0;
    pthread_mutex_lock(&f->lock);
    if (now() - f->recordsAt < 10) return (void)pthread_mutex_unlock(&f->lock); /* another run's thread just did */
    f->recordsAt = now();
    StatsSummary *all = malloc((f->archiveCount + f->count) * sizeof *all);
    int n = f->archiveCount;
    memcpy(all, f->archive, n * sizeof *all);
    for (int i = 0; i < f->count; i++) {
        const StatsSummary *live = &f->runs[i].view.record;
        int k = 0;
        while (k < n && all[k].id != live->id) k++;
        if (live->id > 0) all[k] = *live, n += k == n;
    }
    statsRecords(all, n, &f->records, news, newsSlot, 8, &newsCount);
    pthread_mutex_unlock(&f->lock);
    free(all);
    for (int i = 0; i < newsCount; i++) event(f, newsSlot[i], EVENT_RECORD, 0, "%s", news[i]);
}

static void *runLoop(void *arg) {
    Run *r = arg;
    Fleet *f = r->fleet;
    int index = r->index;
    dexSlot(index); /* (its share of what a game lets a run take only one of: Mt. Moon's fossils, the Dojo's two) */
    double last = now(), owed = 0, published = 0;
    const char *only = getenv("FR_ONLY"); /* FR_ONLY=1,2,3,5: only those runs play, the rest hold where they are (a trial's
                                             runs get the fast cores: with six, some played on the slow ones) */
    bool held = false;
    for (const char *p = only; p && *p;) {
        held = true;
        char *end;
        long n = strtol(p, &end, 10);
        if (end != p && n == index + 1) { held = false; break; }
        p = end != p ? end : p + 1;
    }
    for (;;) {
        double t = now();
        if (f->stopping) callOff(f, index, "the fleet stopped", 0); /* (parked, it frees itself; once linked, runPair puts both
                                                                     back and does it) */
        if (lentOut(f, index)) { /* its game's with its trade's leader (runPair) for now */
            last = t;
            usleep(10000);
            continue;
        }
        if (f->stopping) { /* save, and stop */
            saveRun(f, r, index);
            return NULL;
        }
        if (t - r->savedAt > 60) saveRun(f, r, index); /* a minute's play at most is lost to a crash */
        if (f->newGame[index]) f->newGame[index] = 0, newGame(f, r, index), publish(f, r, index);
        if (f->paused || held) {
            last = t;
            if (held && t - published > 1) publish(f, r, index), published = t; /* (still shown, standing still) */
            usleep(held ? 100000 : 10000);
            continue;
        }
        int frames = due(f, &last, &owed);
        if (tradeTurn(f, r, index)) { /* parked for its trade, or back from running it */
            last = now();
            continue;
        }
        if (frames) play(f, r, index, frames);
        if (frFrames(r->fr) != r->screenFrames) { /* every new frame's picture, for the window to show at the game's pace */
            pthread_mutex_lock(&f->lock);
            memcpy(r->screen, frPixels(r->fr), sizeof r->screen);
            r->screenFrames = frFrames(r->fr);
            pthread_mutex_unlock(&f->lock);
        }
        if (t - published > 1 / 30.0) publish(f, r, index), published = t; /* the rest, 30 times a second */
        if (frFrames(r->fr) - r->cardAt >= 300) card(f, r), r->cardAt = frFrames(r->fr), match(f); /* (towns go by quickly) */
        if (t - f->recordsAt > 10) records(f);
        if (f->speed) usleep(4000);
    }
    return NULL;
}

Fleet *fleetOpen(int count, const char *roms[2], const char *from, const char *lessons, const char *saves) {
    Fleet *f = calloc(1, sizeof *f);
    f->count = count < 1 ? 1 : count > FLEET_MAX ? FLEET_MAX : count;
    f->speed = 1;
    f->started = now();
    snprintf(f->from, sizeof f->from, "%s", from ? from : "");
    snprintf(f->lessons, sizeof f->lessons, "%s", lessons);
    snprintf(f->saves, sizeof f->saves, "%s", saves ? saves : "");
    if (saves) mkdir(saves, 0755);
    f->focus = -1;
    pthread_mutex_init(&f->lock, NULL);
    pthread_mutex_init(&f->lessonsLock, NULL);
    char path[600];
    snprintf(path, sizeof path, "%s/feed.bin", f->saves);
    FILE *feed = f->saves[0] && !f->from[0] ? fopen(path, "rb") : NULL; /* the feed from before, oldest first */
    if (feed) f->feedCount = (int)fread(f->feed, sizeof f->feed[0], FLEET_FEED, feed), fclose(feed);
    if (f->saves[0]) snprintf(f->stats, sizeof f->stats, "%s/stats", f->saves);
    int *ids, kept = f->stats[0] ? statsList(f->stats, &ids) : 0; /* every game so far, into the archive and the bests */
    StatsGame *g = malloc(sizeof *g);
    for (int k = 0; k < kept; k++)
        if (statsRead(f->stats, ids[k], g)) remember(f, g);
    f->nextId = kept ? ids[kept - 1] + 1 : 1;
    if (kept) free(ids);
    free(g);
    for (int i = 0; i < f->count; i++) {
        Run *r = &f->runs[i];
        r->fleet = f, r->index = i;
        r->shown = calloc(1, sizeof *r->shown);
        if (!f->from[0]) loadStats(f, r, i);
        r->game = roms[1] ? i / 3 % 2 : 0; /* threes: FireRed, then LeafGreen, ... */
        r->starter = (int[]){BOT_BULBASAUR, BOT_SQUIRTLE, BOT_CHARMANDER}[i % 3];
        if (!roms[r->game] || !(r->fr = frOpen(roms[r->game], GAMES[r->game].symbols))) return NULL;
        if (f->from[0] || !f->saves[0] || !resumeRun(f, r, i)) newGame(f, r, i); /* --from starts afresh on purpose */
        publish(f, r, i);
    }
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16 << 20); /* the bot keeps whole maps on the stack */
    for (int i = 0; i < f->count; i++) pthread_create(&f->runs[i].thread, &attr, runLoop, &f->runs[i]);
    pthread_attr_destroy(&attr);
    return f;
}

void fleetStop(Fleet *f) {
    if (f->remote || f->stopping) return;
    f->stopping = true;
    for (int i = 0; i < f->count; i++) pthread_join(f->runs[i].thread, NULL);
}

int fleetCount(Fleet *f) { return f->count; }
double fleetClock(Fleet *f) { return now() - f->started; }

static void command(Fleet *f, char type, int32_t value) {
    pthread_mutex_lock(&f->remote->sendLock);
    if (f->remote->connected) wireSend(f->remote->out, type, &value, 4);
    pthread_mutex_unlock(&f->remote->sendLock);
}

void fleetSpeed(Fleet *f, int speed) {
    if (f->remote) f->remote->speed = speed, command(f, 'S', speed);
    else f->speed = speed;
    char path[600];
    FILE *file;
    snprintf(path, sizeof path, "%s/speed.txt", f->saves); /* kept: a restart (every deploy) plays on at it, not at 1x (the
                                                              fleet crawled for days with the viewer shut) */
    if (!f->remote && f->saves[0] && (file = fopen(path, "w"))) fprintf(file, "%d\n", speed), fclose(file);
}

int fleetSpeedSaved(const char *saves, int otherwise) {
    char path[600];
    int speed = otherwise;
    snprintf(path, sizeof path, "%s/speed.txt", saves);
    FILE *file = fopen(path, "r");
    if (file && fscanf(file, "%d", &speed) != 1) speed = otherwise;
    if (file) fclose(file);
    return speed;
}

void fleetPause(Fleet *f, bool paused) {
    if (f->remote) f->remote->paused = paused, command(f, 'Z', paused);
    else f->paused = paused;
}

void fleetNewGame(Fleet *f, int run) {
    if (run < 0 || run >= f->count) return;
    if (f->remote) command(f, 'N', run);
    else f->newGame[run] = 1;
}

void fleetFocus(Fleet *f, int run) {
    if (!f->remote) f->focus = run;
    else if (f->remote->focus != run) f->remote->focus = run, command(f, 'F', run);
}

int fleetSpeedNow(Fleet *f, bool *paused) {
    *paused = f->remote ? f->remote->paused : f->paused;
    return f->remote ? f->remote->speed : f->speed;
}

long fleetScreen(Fleet *f, int run, uint32_t pixels[240 * 160], long after) {
    pthread_mutex_lock(&f->lock);
    long frames = f->remote ? f->remote->screenFrames[run] : f->runs[run].screenFrames;
    if (frames != after) memcpy(pixels, f->remote ? f->remote->views[run].pixels : f->runs[run].screen, 240 * 160 * 4);
    pthread_mutex_unlock(&f->lock);
    return frames;
}

void fleetView(Fleet *f, int run, RunView *out) {
    pthread_mutex_lock(&f->lock);
    memcpy(out, f->remote ? &f->remote->views[run] : &f->runs[run].view, sizeof *out);
    pthread_mutex_unlock(&f->lock);
}

int fleetFeed(Fleet *f, FleetEvent *out, int max) {
    pthread_mutex_lock(&f->lock);
    int n = 0;
    for (int i = f->feedCount - 1; i >= 0 && n < max; i--) out[n++] = f->feed[i];
    pthread_mutex_unlock(&f->lock);
    return n;
}

int fleetLessons(Fleet *f, char *out, int size) {
    if (f->remote) {
        pthread_mutex_lock(&f->lock);
        int n = snprintf(out, size, "%s", f->remote->lessons);
        pthread_mutex_unlock(&f->lock);
        return n;
    }
    pthread_mutex_lock(&f->lessonsLock);
    FILE *file = fopen(f->lessons, "r");
    int n = file ? (int)fread(out, 1, size - 1, file) : 0;
    if (file) fclose(file);
    pthread_mutex_unlock(&f->lessonsLock);
    out[n] = 0;
    return n;
}

bool fleetGame(Fleet *f, int run, StatsGame *out) {
    if (run < 0 || run >= f->count) return false;
    Remote *r = f->remote;
    if (r && now() - r->askedGame[run] > 1) r->askedGame[run] = now(), command(f, 'G', run);
    pthread_mutex_lock(&f->lock);
    const StatsGame *g = r ? r->games[run] : f->runs[run].shown;
    if (g) memcpy(out, g, sizeof *out);
    pthread_mutex_unlock(&f->lock);
    return g != NULL;
}

bool fleetGameById(Fleet *f, int id, StatsGame *out) {
    Remote *r = f->remote;
    if (!r) { /* a run's own, or from its file */
        for (int i = 0; i < f->count; i++)
            if (f->runs[i].rec.game.id == id) return fleetGame(f, i, out);
        return f->stats[0] && statsRead(f->stats, id, out);
    }
    pthread_mutex_lock(&f->lock);
    int k = 0, oldest = 0;
    while (k < 4 && r->byId[k].id != id) k++;
    for (int i = 1; k == 4 && i < 4; i++)
        if (r->byId[i].asked < r->byId[oldest].asked) oldest = i;
    if (k == 4) k = oldest, r->byId[k].id = id, r->byId[k].asked = 0, free(r->byId[k].game), r->byId[k].game = NULL;
    bool ask = now() - r->byId[k].asked > 1, have = r->byId[k].game != NULL;
    if (ask) r->byId[k].asked = now();
    if (have) memcpy(out, r->byId[k].game, sizeof *out);
    pthread_mutex_unlock(&f->lock);
    if (ask) command(f, 'B', id);
    return have;
}

static int byId(const void *a, const void *b) { return ((const StatsSummary *)a)->id - ((const StatsSummary *)b)->id; }

int fleetArchive(Fleet *f, StatsSummary **out) {
    Remote *r = f->remote;
    if (r && now() - r->askedArchive > 1) r->askedArchive = now(), command(f, 'A', 0);
    pthread_mutex_lock(&f->lock);
    int n = r ? r->archiveCount : f->archiveCount;
    *out = malloc((n + f->count + 1) * sizeof **out);
    memcpy(*out, r ? r->archive : f->archive, n * sizeof **out);
    for (int i = 0; !r && i < f->count; i++) { /* the live ones as they are now */
        const StatsSummary *live = &f->runs[i].view.record;
        int k = 0;
        while (k < n && (*out)[k].id != live->id) k++;
        if (live->id > 0) (*out)[k] = *live, n += k == n;
    }
    pthread_mutex_unlock(&f->lock);
    qsort(*out, n, sizeof **out, byId);
    return n;
}

bool fleetRecords(Fleet *f, StatsFleet *out) {
    pthread_mutex_lock(&f->lock);
    bool have = !f->remote || f->remote->haveRecords;
    *out = f->remote ? f->remote->records : f->records;
    pthread_mutex_unlock(&f->lock);
    return have;
}

const char *fleetHost(Fleet *f) { return f->remote ? f->remote->serverHost : NULL; }
bool fleetConnected(Fleet *f) { return !f->remote || f->remote->connected; }

/* Watching from another Mac. */

/* ssh to the host and nc to the socket there: the ssh's input and output are the connection. */
static bool dial(Remote *r) {
    int toSsh[2], fromSsh[2];
    if (pipe(toSsh) || pipe(fromSsh)) return false;
    char target[600];
    snprintf(target, sizeof target, "exec nc -U %s", r->socket);
    char *argv[] = {"ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10", "-o", "ServerAliveInterval=10", r->host, target, NULL};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, toSsh[0], 0);
    posix_spawn_file_actions_adddup2(&actions, fromSsh[1], 1);
    posix_spawn_file_actions_addclose(&actions, toSsh[1]);
    posix_spawn_file_actions_addclose(&actions, fromSsh[0]);
    extern char **environ;
    bool ok = !posix_spawn(&r->ssh, "/usr/bin/ssh", &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(toSsh[0]), close(fromSsh[1]);
    if (!ok) return close(toSsh[1]), close(fromSsh[0]), false;
    r->out = toSsh[1], r->in = fromSsh[0];
    return true;
}

static void hangUp(Remote *r) {
    r->connected = false;
    close(r->in), close(r->out);
    kill(r->ssh, SIGTERM);
    waitpid(r->ssh, NULL, 0);
}

/* The hello, within a few seconds of dialing. */
static bool greet(Fleet *f, WireHello *hello) {
    struct pollfd p = {f->remote->in, POLLIN, 0};
    char type;
    void *data;
    uint32_t length;
    if (poll(&p, 1, 20000) <= 0 || !wireReceive(f->remote->in, &type, &data, &length)) return false;
    bool ok = type == 'H' && length >= sizeof *hello;
    if (ok) memcpy(hello, data, sizeof *hello);
    free(data);
    return ok && hello->version == WIRE_VERSION && hello->viewSize == sizeof(RunView);
}

static void unpack(const void *data, uint32_t length, void *out, size_t size) {
    uLongf n = size;
    if (length > 1) uncompress(out, &n, (const Bytef *)data + 1, length - 1);
}

/* The stats that came back: G, a run's game (its index, then the game); B, a game by id (its id, then the game, or
   nothing if there's no such); A, the archive (how many, then them); K, the records. Unpacked off to the side, then
   swapped in under the lock. */
static void stats(Fleet *f, char type, const uint8_t *data, uint32_t length) {
    Remote *r = f->remote;
    uLongf n = sizeof(StatsGame);
    if (type == 'G' && length > 1 && data[0] < f->count) {
        StatsGame *g = malloc(sizeof *g);
        if (uncompress((Bytef *)g, &n, data + 1, length - 1) != Z_OK || n != sizeof *g) return free(g);
        pthread_mutex_lock(&f->lock);
        free(r->games[data[0]]), r->games[data[0]] = g;
        pthread_mutex_unlock(&f->lock);
    } else if (type == 'B' && length >= 4) {
        int32_t id;
        memcpy(&id, data, 4);
        StatsGame *g = length > 4 ? malloc(sizeof *g) : NULL;
        if (g && (uncompress((Bytef *)g, &n, data + 4, length - 4) != Z_OK || n != sizeof *g)) free(g), g = NULL;
        pthread_mutex_lock(&f->lock);
        for (int k = 0; k < 4; k++)
            if (r->byId[k].id == id && g) free(r->byId[k].game), r->byId[k].game = g, g = NULL;
        pthread_mutex_unlock(&f->lock);
        free(g);
    } else if (type == 'A' && length >= 4) {
        uint32_t count;
        memcpy(&count, data, 4);
        StatsSummary *list = count < 1 << 20 ? malloc((count + 1) * sizeof *list) : NULL;
        n = count * sizeof *list;
        if (!list || (count && (uncompress((Bytef *)list, &n, data + 4, length - 4) != Z_OK || n != count * sizeof *list))) return free(list);
        pthread_mutex_lock(&f->lock);
        free(r->archive), r->archive = list, r->archiveCount = count, r->haveArchive = true;
        pthread_mutex_unlock(&f->lock);
    } else if (type == 'K' && length > 1) {
        StatsFleet records;
        n = sizeof records;
        if (uncompress((Bytef *)&records, &n, data + 1, length - 1) != Z_OK || n != sizeof records) return;
        pthread_mutex_lock(&f->lock);
        r->records = records, r->haveRecords = true;
        pthread_mutex_unlock(&f->lock);
    }
}

/* Reads what the server sends into the views; dials again whenever the connection drops. */
static void *receive(void *arg) {
    Fleet *f = arg;
    Remote *r = f->remote;
    static uint16_t screen[240 * 160];
    static FleetEvent feed[FLEET_FEED];
    static FRMap map;
    static uint8_t light[sizeof(RunView)];
    for (;;) {
        char type;
        void *data;
        uint32_t length;
        while (r->connected && wireReceive(r->in, &type, &data, &length)) {
            int run = length ? ((uint8_t *)data)[0] : 0;
            if (run >= f->count) run = 0;
            if (type == 'V') unpack(data, length, light, offsetof(RunView, map));
            else if (type == 'M') unpack(data, length, &map, sizeof map);
            long frames = 0;
            if (type == 'P' && length > 9) memcpy(&frames, (uint8_t *)data + 1, 8), unpack((uint8_t *)data + 8, length - 8, screen, sizeof screen);
            else if (type == 'E') {
                uLongf n = sizeof feed;
                if (uncompress((Bytef *)feed, &n, (const Bytef *)data + 1, length - 1) != Z_OK) n = 0;
                pthread_mutex_lock(&f->lock);
                f->feedCount = (int)(n / sizeof *feed);
                for (int i = 0; i < f->feedCount; i++) f->feed[f->feedCount - 1 - i] = feed[i]; /* kept oldest first, as here */
                pthread_mutex_unlock(&f->lock);
            }
            pthread_mutex_lock(&f->lock);
            RunView *v = &r->views[run];
            if (type == 'V') memcpy(v, light, offsetof(RunView, map));
            else if (type == 'M') v->map = map;
            else if (type == 'P') {
                for (int p = 0; p < 240 * 160; p++) {
                    uint32_t c = r->last[run][p] ^= screen[p], red = c & 31, green = c >> 5 & 31, blue = c >> 10 & 31;
                    v->pixels[p] = (red << 3 | red >> 2) | (green << 3 | green >> 2) << 8 | (blue << 3 | blue >> 2) << 16;
                }
                r->screenFrames[run] = frames;
            }
            else if (type == 'L') snprintf(r->lessons, sizeof r->lessons, "%.*s", (int)length, (char *)data);
            pthread_mutex_unlock(&f->lock);
            if (type == 'G' || type == 'B' || type == 'A' || type == 'K') stats(f, type, data, length);
            free(data);
        }
        if (r->connected) hangUp(r);
        memset(r->last, 0, sizeof r->last); /* a new connection starts from blank pictures, as the server's does */
        sleep(3);
        WireHello hello;
        if (dial(r) && (r->connected = true, greet(f, &hello))) {
            r->speed = hello.speed, r->paused = hello.paused;
            if (r->focus >= 0) { int focus = r->focus; r->focus = -2; fleetFocus(f, focus); }
        } else if (r->connected)
            hangUp(r);
    }
    return NULL;
}

Fleet *fleetConnect(const char *host, const char *socket) {
    Fleet *f = calloc(1, sizeof *f);
    Remote *r = f->remote = calloc(1, sizeof *r);
    snprintf(r->host, sizeof r->host, "%s", host);
    snprintf(r->socket, sizeof r->socket, "%s", socket);
    pthread_mutex_init(&f->lock, NULL);
    pthread_mutex_init(&r->sendLock, NULL);
    f->started = now();
    r->focus = -1;
    signal(SIGPIPE, SIG_IGN);
    WireHello hello;
    if (!dial(r)) return NULL;
    r->connected = true;
    if (!greet(f, &hello)) {
        hangUp(r);
        return NULL;
    }
    f->count = hello.runs < FLEET_MAX ? hello.runs : FLEET_MAX;
    r->speed = hello.speed, r->paused = hello.paused;
    snprintf(r->serverHost, sizeof r->serverHost, "%s", hello.host);
    r->views = calloc(f->count, sizeof *r->views);
    pthread_create(&r->reader, NULL, receive, f);
    return f;
}
