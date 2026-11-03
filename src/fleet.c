// fleet.c: see fleet.h. Each run plays on its own thread (bot.c, world.c and frontier.c keep their working state per
// thread): at a set speed it owes itself 60 frames a second times the speed and catches up after every pause; flat out
// it plays in short stretches. Up to 60 times a second its snapshot is rebuilt off to the side and swapped in under the
// lock; the map and the frontier, the costly parts, only for the run the window has open.
#include "fleet.h"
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
#include <sys/wait.h>
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct Fleet Fleet;
enum { STEADY = 30 }; /* snapshots in a row (about a second) a new badge or catch must read the same for before it counts */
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
    RunStats stats;
    int counted[4]; /* the bot's battles, trainer battles, wins and stuck count already added to the stats */
    int badgeRead, badgeReads;  /* a badge count, and how many reads in a row it's held: a new one counts once it's held */
    uint8_t ownedReads[387];    /* ...the same for each species newly caught (a read mid-change can show what isn't there) */
    Frontier frontier;
    RunView view, next; /* view: the published snapshot (under the lock); next: the one being built */
    uint32_t screen[240 * 160]; /* the latest frame, published more often than the rest (under the lock) */
    long screenFrames;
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
    char from[512], lessons[512], saves[512];
    double started;
    volatile bool stopping;
};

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

/* A new game for a run: its first from `from` (when given), every one after from its game's bedroom. */
static void newGame(Fleet *f, Run *r, int index) {
    bool first = !r->attempt;
    char bedroom[256];
    snprintf(bedroom, sizeof bedroom, "%s/bedroom.state", GAMES[r->game].states);
    frLoadState(r->fr, first && f->from[0] ? f->from : bedroom);
    r->seed = arc4random();
    frSeed(r->fr, r->seed);
    FRState s;
    frState(r->fr, &s);
    if (starterOf(&s) >= 0) r->starter = starterOf(&s); /* a --from save already has one */
    r->attempt++;
    r->stats.games++;
    memset(r->stats.badgeAt, 0, sizeof r->stats.badgeAt);
    startBot(f, r);
    r->savedAt = 0; /* save it straight away */
    if (r->attempt > 1) event(f, index, EVENT_NEWGAME, 0, "New %s game · seed %06X", GAMES[r->game].name, r->seed & 0xFFFFFF);
}

/* A run's save: the game as mGBA saves it, and beside it the run's attempt, starter and seed. Each is written under a
   temporary name, then renamed over the last, so stopping mid-write never leaves half a save. */
static void saveRun(Fleet *f, Run *r, int index) {
    r->savedAt = now();
    if (!f->saves[0]) return;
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
    fprintf(file, "%d %d %u %d\n", r->attempt, r->starter, r->seed, r->game);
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
    int attempt, starter, game = 0;
    unsigned seed;
    snprintf(path, sizeof path, "%s/run-%02d.txt", f->saves, index + 1);
    FILE *file = fopen(path, "r");
    bool ok = file && fscanf(file, "%d %d %u %d", &attempt, &starter, &seed, &game) >= 3 && attempt > 0 && starter == r->starter && game == r->game;
    if (file) fclose(file);
    snprintf(path, sizeof path, "%s/run-%02d.state", f->saves, index + 1);
    if (!ok || !frLoadState(r->fr, path)) return false;
    r->attempt = attempt, r->seed = seed;
    if (!r->stats.games) r->stats.games = attempt, r->stats.blackouts = attempt - 1; /* from before the stats were kept */
    startBot(f, r);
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
    for (int n = 1; n <= 386; n++) {
        v->owned[n] = frOwned(fr, n), v->seen[n] = v->owned[n] || frSeen(fr, n);
        v->ownedCount += v->owned[n], v->seenCount += v->seen[n];
        if (!v->owned[n]) r->ownedReads[n] = 0;
        else if (!r->owned[n] && ++r->ownedReads[n] >= STEADY) {
            char name[16];
            frSpeciesName(fr, n, name); /* the first 251 have the same species and national numbers */
            if (had) event(f, index, EVENT_CAUGHT, n, "Caught %s · #%03d", name, n), r->stats.caught++;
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

static void play(Fleet *f, Run *r, int index, int frames) {
    if (f->newGame[index]) f->newGame[index] = 0, newGame(f, r, index);
    if (r->ended) {
        if (r->bot.blackedOut && now() - r->endedAt > 3) newGame(f, r, index);
        return;
    }
    for (int i = 0; i < frames && !r->bot.done; i++) frRun(r->fr, botStep(&r->bot, r->fr), 1);
    if (r->bot.stuck != r->stuckSeen) { /* stuck (it repairs itself): say where, and keep a save to replay it from */
        r->stuckSeen = r->bot.stuck;
        FRState s;
        frState(r->fr, &s);
        char path[256];
        snprintf(path, sizeof path, "states/fleet/stuck-%02d-%d-%d.state", index + 1, r->attempt, r->bot.stuck);
        frSaveState(r->fr, path);
        printf("Run %d (%s, %s) stuck on %s (%d, %d): %s; saved %s\n", index + 1, GAMES[r->game].name, botStarterName(r->starter),
               frMapLabel(r->fr, s.mapGroup, s.mapNum), s.x, s.y, r->bot.stuckWhy, path);
        event(f, index, EVENT_STUCK, 0, "Stuck, repairing: %s", r->bot.stuckWhy);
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
            printf("\n");
            event(f, index, EVENT_BLACKOUT, 0, "Blacked out · starting over");
            char place[64];
            worldPretty(frMapLabel(r->fr, s.mapGroup, s.mapNum), place, sizeof place);
            r->stats.blackouts++;
            snprintf(r->stats.lastBlackout, sizeof r->stats.lastBlackout, "%s on %s", r->bot.foe[0] ? r->bot.foe : "wild Pokémon", place);
            if (r->bot.trainerBattle) event(f, index, EVENT_LESSON, 0, "%s now trains %d levels more", botStarterName(r->starter), r->bot.trainBonus);
            else event(f, index, EVENT_LESSON, 0, "%s now heals at %d%% HP", botStarterName(r->starter), r->bot.healAt);
        }
    }
}

static void *runLoop(void *arg) {
    Run *r = arg;
    Fleet *f = r->fleet;
    int index = r->index;
    double last = now(), owed = 0, published = 0;
    for (;;) {
        double t = now();
        if (f->stopping) { /* save, and stop */
            saveRun(f, r, index);
            return NULL;
        }
        if (t - r->savedAt > 60) saveRun(f, r, index); /* a minute's play at most is lost to a crash */
        if (f->newGame[index]) f->newGame[index] = 0, newGame(f, r, index), publish(f, r, index);
        if (f->paused) {
            last = t;
            usleep(10000);
            continue;
        }
        int frames;
        if (f->speed == 0) frames = 30; /* flat out: short stretches, so snapshots keep coming */
        else {
            owed += (t - last) * 60 * f->speed;
            frames = owed > 600 ? 600 : (int)owed;
            owed -= frames;
            if (owed > 600) owed = 0; /* fell behind: don't try to catch up all at once */
        }
        last = t;
        if (frames) play(f, r, index, frames);
        if (frFrames(r->fr) != r->screenFrames) { /* every new frame's picture, for the window to show at the game's pace */
            pthread_mutex_lock(&f->lock);
            memcpy(r->screen, frPixels(r->fr), sizeof r->screen);
            r->screenFrames = frFrames(r->fr);
            pthread_mutex_unlock(&f->lock);
        }
        if (t - published > 1 / 30.0) publish(f, r, index), published = t; /* the rest, 30 times a second */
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
    for (int i = 0; i < f->count; i++) {
        Run *r = &f->runs[i];
        r->fleet = f, r->index = i;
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
