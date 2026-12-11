// bot.c: see bot.h. Each decision looks at the game's memory and picks one press:
//   title screen, menus, naming keyboard: A (START now and then, which jumps the keyboard to OK)
//   in battle, when the game wants a choice: FIGHT, then the move with the most expected damage; otherwise B to
//   read on
//   a cutscene or dialogue has the controls: A to read on and say YES; once it has a Pokémon, B to say NO to a nickname
//   free to walk: plan a route over the map's walkable tiles to the next goal and take one step along it
// The opening, by where it is: upstairs, the stairs; downstairs, the front door; in town, the tiles at the north
// exit that make Professor Oak stop you; in his lab, the Poké Ball for the chosen starter, then the way out, where
// the rival picks a fight. After that, errands: a destination (a map, by its label in the decomp) and maybe
// someone to talk to there, reached by planning across the world's doors and map edges.
#include "bot.h"
#include "living.h"
#include "world.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *NAMES[] = {"Bulbasaur", "Squirtle", "Charmander"};
static const char *SCRIPTS[] = {"PalletTown_ProfessorOaksLab_EventScript_BulbasaurBall", "PalletTown_ProfessorOaksLab_EventScript_SquirtleBall",
                                "PalletTown_ProfessorOaksLab_EventScript_CharmanderBall"};
static const int DX[4] = {0, 0, -1, 1}, DY[4] = {1, -1, 0, 0};
static const uint32_t KEY[4] = {FR_DOWN, FR_UP, FR_LEFT, FR_RIGHT};
static const char *DIR[4] = {"down", "up", "left", "right"};

void botTrade(Bot *b, FR *fr, const char *what) {
    b->trade = true, b->tradeReady = false;
    snprintf(b->tradeWhat, sizeof b->tradeWhat, "%s", what);
    /* plans afresh, as a self-repair would: whatever it had given up on (a door, a tile) was for what it was doing; and
       standing still for that (waiting at the Plateau) isn't standing still for this */
    worldForget(fr);
    memset(b->skipUntil, 0, sizeof b->skipUntil);
    memset(b->scenes, 0, sizeof b->scenes), memset(b->sceneMaps, 0, sizeof b->sceneMaps);
    b->avoidCount = b->noWay = b->repairs = 0, b->sticky = 0;
    b->movedAt = b->progressAt = frFrames(fr);
}

void botTraded(Bot *b, FR *fr) {
    b->trade = b->tradeReady = false, b->tradeSpecies = 0;
    b->movedAt = b->progressAt = frFrames(fr); /* the trade's minutes weren't time standing still */
    b->todoAt = b->pickAt = b->sixAt = b->readyAt = b->openAt = -100000; /* what's in reach, and the team's plans: afresh */
    b->hold = b->rest = 0;
}

const char *botStarterName(int starter) { return NAMES[starter]; }

const char *botMissionName(int mission) { return (const char *[]){"starter", "rival", "viridian", "parcel", "catch", "brock", "play"}[mission]; }

static void lessonKey(const Bot *b, char key[48]) { /* "play.charmander" */
    int n = snprintf(key, 48, "%s.", botMissionName(b->mission));
    for (const char *c = NAMES[b->starter]; *c && n < 47; c++) key[n++] = tolower(*c);
    key[n] = 0;
}

/* Lessons lines: "play.charmander 3 50 35": runs so far, the HP (in percent) to go heal at and to run from a wild battle
   at; and one per trainer who beat a run, "play.charmander lost 415 121 47": who (the trainer), the one of theirs that
   did it, and what of ours would have answered it (0: nothing that run had). */
typedef struct { char key[48]; int runs, healAt, runAt, lost[3]; bool loss; } Lesson;
enum { HEAL_MOST = 60, RUN_MOST = 35 }; /* the most the story's lessons go to: past that, a run heals and flees so soon it never
                                          trains (run 2: 80 and 50, a Lv 7 Squirtle fleeing Weedles, 60 games lost in a row) */

static bool readLesson(const char *line, Lesson *l) {
    memset(l, 0, sizeof *l);
    l->healAt = 40, l->runAt = 25;
    if (sscanf(line, "%47s lost %d %d %d", l->key, &l->lost[0], &l->lost[1], &l->lost[2]) == 4) return l->loss = true, strchr(l->key, '.');
    return sscanf(line, "%47s %d %d %d", l->key, &l->runs, &l->healAt, &l->runAt) >= 2 && strchr(l->key, '.');
}

void botRecall(Bot *b, const char *path) {
    FILE *f = fopen(path, "r");
    char line[128], key[48];
    Lesson l;
    lessonKey(b, key);
    while (f && fgets(line, sizeof line, f)) {
        if (!readLesson(line, &l) || strcmp(l.key, key)) continue;
        if (l.loss && b->lostCount < 8) memcpy(b->lostTo[b->lostCount++], l.lost, sizeof l.lost);
        if (l.loss) continue;
        b->run = l.runs + 1;
        if (l.healAt > b->healAt) b->healAt = l.healAt < HEAL_MOST ? l.healAt : HEAL_MOST;
        if (l.runAt > b->runAt) b->runAt = l.runAt < RUN_MOST ? l.runAt : RUN_MOST;
    }
    if (f) fclose(f);
}

/* Rewrites its own line and keeps the others, adding what this run lost to (once). Runs played side by side each add
   theirs: the count goes up by one and the lessons only ever get stricter. */
void botRemember(const Bot *b, const char *path) {
    char lines[48][128], key[48];
    int n = 0;
    Lesson mine = {"", b->run, b->healAt < HEAL_MOST ? b->healAt : HEAL_MOST, b->runAt < RUN_MOST ? b->runAt : RUN_MOST}, l; /* (not the
                                       post-game's 70 and 50: new games ran from every wild battle at half HP) */
    bool known = !b->lostNow[0];
    lessonKey(b, key);
    FILE *f = fopen(path, "r");
    while (f && n < 46 && fgets(lines[n], sizeof lines[n], f)) {
        if (!readLesson(lines[n], &l)) continue; /* an old or broken line */
        if (strcmp(l.key, key) || l.loss) {
            known |= l.loss && !strcmp(l.key, key) && l.lost[0] == b->lostNow[0] && l.lost[1] == b->lostNow[1];
            n++;
            continue;
        }
        if (l.runs + 1 > mine.runs) mine.runs = l.runs + 1;
        if (l.healAt > mine.healAt) mine.healAt = l.healAt;
        if (l.runAt > mine.runAt) mine.runAt = l.runAt;
    }
    if (f) fclose(f);
    snprintf(lines[n++], sizeof lines[0], "%s %d %d %d\n", key, mine.runs, mine.healAt, mine.runAt);
    if (!known) snprintf(lines[n++], sizeof lines[0], "%s lost %d %d %d\n", key, b->lostNow[0], b->lostNow[1], b->lostNow[2]);
    if ((f = fopen(path, "w"))) {
        for (int i = 0; i < n; i++) fputs(lines[i], f);
        fclose(f);
    }
}

void botInit(Bot *b, int starter, int mission) {
    memset(b, 0, sizeof *b);
    b->starter = starter;
    b->mission = mission;
    b->startOwned = b->huntMap = b->choiceRow = -1; /* (a choice row of 0 picked SOMEONE'S PC on a bot just started at the PC) */
    b->todoAt = -100000, b->healShopAt = b->leagueShopAt = -30 * 3600, b->flyTo = -1, b->moneyReadyAt = -100000;
    b->walledAt = -100000; /* (0 read as walled in the Mansion for a bot's first 20 game seconds) */
    b->breedAt = -100000, b->breedX = -1;
    b->run = 1;
    b->healAt = 40, b->runAt = 25;
    b->lastMap = b->facing = -1;
    b->cap = 101; /* no level cap (the user's rules): team.h reads 101 as none */
    snprintf(b->goal, sizeof b->goal, "Start the game");
}

static void because(Bot *b, const char *format, ...) {
    va_list a;
    va_start(a, format);
    vsnprintf(b->why, sizeof b->why, format, a);
    va_end(a);
}

static int press(Bot *b, uint32_t keys, int hold, int rest, const char *action) {
    b->keys = keys;
    b->hold = hold;
    b->rest = rest;
    snprintf(b->action, sizeof b->action, "%s", action);
    return 0;
}

static bool avoided(const Bot *b, int x, int y) {
    for (int i = 0; i < b->avoidCount; i++)
        if (b->avoid[i][0] == x && b->avoid[i][1] == y) return true;
    return false;
}

static void avoid(Bot *b, int x, int y) {
    if (b->avoidCount < 16 && !avoided(b, x, y)) b->avoid[b->avoidCount][0] = x, b->avoid[b->avoidCount++][1] = y;
}

static bool blocked(const FRMap *m, const Bot *b, int x, int y) {
    if (x < 0 || y < 0 || x >= m->width || y >= m->height || m->wall[y * m->width + x]) return true;
    if (m->water[y * m->width + x] && (!m->surf || frRough(m->behavior[y * m->width + x]))) return true; /* water: with Surf */
    for (int i = 0; i < m->liveCount; i++)
        if (m->live[i].x == x && m->live[i].y == y) return true;
    return avoided(b, x, y);
}

/* Which way from a tile there's water a rod reaches (an index into DX/DY: no wall in it, and not a current), or -1. */
static int fishFrom(const FRMap *m, int x, int y) {
    for (int d = 0; d < 4; d++) {
        int nx = x + DX[d], ny = y + DY[d], i = ny * m->width + nx;
        if (nx >= 0 && ny >= 0 && nx < m->width && ny < m->height && m->water[i] && !m->wall[i] && !frRough(m->behavior[i])) return d;
    }
    return -1;
}

/* Spots a rod was refused at, kept per Bot (and so per run), a map and a tile each: the game answers "This isn't the time to use that!" from a raised platform's
   edge (a Safari Zone East tile at elevation 4 beside water at 1; run 5 tried it, "Get the SUPER ROD out of the bag" and out again, a stall every ten minutes and
   ₽500 a trip). Ground at elevation 3 first, and a refused spot not again. */
static _Thread_local struct { const Bot *b; int n; int at[24][3]; long usedAt; } noFish;
static bool noFishHas(const Bot *b, int map, int x, int y) {
    for (int i = 0; noFish.b == b && i < noFish.n; i++)
        if (noFish.at[i][0] == map && noFish.at[i][1] == x && noFish.at[i][2] == y) return true;
    return false;
}
static void noFishAdd(const Bot *b, int map, int x, int y) {
    if (noFish.b != b) memset(&noFish, 0, sizeof noFish), noFish.b = b;
    if (noFishHas(b, map, x, y)) return;
    if (noFish.n == 24) memmove(noFish.at[0], noFish.at[1], 23 * sizeof noFish.at[0]), noFish.n--;
    noFish.at[noFish.n][0] = map, noFish.at[noFish.n][1] = x, noFish.at[noFish.n][2] = y, noFish.n++;
}

/* Which way a ledge tile can be hopped (an index into DX/DY), or -1. */
static int ledge(const FRMap *m, int i) {
    int b = m->behavior[i];
    return b == FR_LEDGE_SOUTH ? 0 : b == FR_LEDGE_NORTH ? 1 : b == FR_LEDGE_WEST ? 2 : b == FR_LEDGE_EAST ? 3 : -1;
}

/* Breadth-first search to the nearest goal tile, filling b->path with the steps (not counting where it stands).
   Goal tiles count as walkable even when the grid says wall, since doors and stairs often do; other doors don't (a
   cave's ladders are floor you'd fall through). A ledge can only be hopped its own way, and you land on the tile past it.
   Of the shortest ways, it takes the one that goes up or down first, or (sideways) left or right first: toward someone
   pacing back and forth, the way that closes the bigger gap, or it would only ever mirror them. */
static int route(Bot *b, const FRMap *m, int sx, int sy, const uint8_t *goal, bool sideways) {
    static _Thread_local int prev[128 * 128], queue[128 * 128], via[128 * 128]; /* thread-local: each run plays on its own
                                                                                   thread. via: a spinning tile stepped onto */
    int w = m->width, n = w * m->height, head = 0, tail = 0, found = -1;
    for (int i = 0; i < n; i++) prev[i] = -2, via[i] = -1;
    for (int i = 0; i < m->warpCount; i++) /* -3: a door, only ever a destination */
        if (m->warps[i].x >= 0 && m->warps[i].y >= 0 && m->warps[i].x < w && m->warps[i].y < m->height && !goal[m->warps[i].y * w + m->warps[i].x])
            prev[m->warps[i].y * w + m->warps[i].x] = -3;
    prev[sy * w + sx] = -1;
    queue[tail++] = sy * w + sx;
    while (head < tail) {
        int c = queue[head++], cx = c % w, cy = c / w;
        if (goal[c]) {
            found = c;
            break;
        }
        for (int k = 0; k < 4; k++) {
            int d = sideways ? (k + 2) % 4 : k;
            int nx = cx + DX[d], ny = cy + DY[d], ni = ny * w + nx;
            if (nx < 0 || ny < 0 || nx >= w || ny >= m->height) continue;
            int hop = ledge(m, ni);
            if (hop >= 0) {
                if (hop != d) continue;
                nx += DX[d], ny += DY[d], ni = ny * w + nx;
                if (nx < 0 || ny < 0 || nx >= w || ny >= m->height) continue;
            }
            int lx = nx, ly = ny; /* a ride: where it ends */
            bool ride = hop < 0;
            if (ride && frSpinWay(m->behavior[ni]) >= 0) { /* spinning floor: on to wherever the ride ends */
                if (blocked(m, b, nx, ny)) continue;
                frSpinLanding(m, nx, ny, ^bool(int x, int y) { return blocked(m, b, x, y); }, &lx, &ly);
            } else if (ride && m->behavior[ni] == FR_ICE) { /* sliding ice: on its way till the next tile's in the way, or off it
                                                               onto anything else (Icefall Cave B1F) */
                if (blocked(m, b, nx, ny)) continue;
                while (m->behavior[ly * w + lx] == FR_ICE && !blocked(m, b, lx + DX[d], ly + DY[d])) lx += DX[d], ly += DY[d];
            } else if (ride && m->behavior[ni] == FR_WATERFALL && m->climb && m->water[c] && d == 1) { /* up a waterfall (Waterfall)
                                                               to the water above */
                while (ly > 0 && m->behavior[ly * w + lx] == FR_WATERFALL) ly--;
                if (blocked(m, b, lx, ly)) continue;
            } else {
                ride = false;
                if (m->behavior[ni] == FR_CRACKED_ICE && !goal[ni]) continue; /* it gives way: only onto it on purpose (see world.c) */
            }
            if (ride) {
                int li = ly * w + lx;
                if (li == c || prev[li] != -2) continue;
                prev[li] = c, via[li] = ni;
                queue[tail++] = li;
                continue;
            }
            if (prev[ni] != -2) continue; /* seen, or a door it isn't heading for */
            if (hop < 0 && !frCanStep(m->behavior[c], m->behavior[ni], d)) continue; /* a cliff's rim, a fence's end */
            if (hop < 0 && m->water[c] == m->water[ni] && !frLevels(m->elevation[c], m->elevation[ni])) continue; /* up onto a
                                                                                                   platform only by its stairs */
            if (hop < 0 && !m->water[c] && m->water[ni] && /* onto the water: Surf, from ground at level 3, onto water for it */
                (m->elevation[c] != 3 || m->terrain[ni] != 2 || m->elevation[ni] == 0 || m->elevation[ni] == 15 || m->elevation[ni] == 3)) continue;
            if (hop < 0 && m->water[c] && !m->water[ni] && m->elevation[ni] != 3) continue; /* off it: onto ground at level 3 */
            if (!goal[ni] && blocked(m, b, nx, ny)) continue;
            prev[ni] = c;
            queue[tail++] = ni;
        }
    }
    b->pathLength = 0;
    if (found < 0) return -1;
    int length = 0;
    for (int c = found; prev[c] != -1; c = prev[c]) length++;
    int i = length;
    for (int c = found; prev[c] != -1; c = prev[c]) { /* a ride's step is onto its first spinning tile */
        int at = via[c] >= 0 ? via[c] : c;
        if (--i < BOT_MAX_PATH) b->path[i][0] = at % w, b->path[i][1] = at / w;
    }
    b->pathLength = length < BOT_MAX_PATH ? length : BOT_MAX_PATH;
    return length;
}

/* Gen 3 damage, on average: ((2L/5 + 2) x power x Atk / Def / 50 + 2) x same-type bonus x type matchup x the
   0.85-1 random roll, times the chance to hit. A move's type decides physical or special: Fire and up are special.
   Moves that only change stats score 0 here. Per turn: a move that takes two (SolarBeam's charge, Hyper Beam's
   recharge, Fly) counts half, one that hits 2-5 times its average of 3; Snore only works asleep and Dream Eater only on
   one asleep. An ability can take it all (Levitate, Flash Fire, Water Absorb) or half (Thick Fat). */

static _Thread_local bool maxHit; /* botExpectedDamage: the most one hit does instead (a sure hit, the top roll, a multi-hit's
                                     five), for "won't knock it out" (an average weighed by accuracy let Egg Bomb's 75% pass
                                     for safe on Articuno at 52 HP, and it did 70) */
double botExpectedDamage(FR *fr, const FRBattler *me, const FRBattler *foe, int i) {
    /* The odds it lands: the move's accuracy, by the user's accuracy stage less the target's evasion (Double Team,
       Sand-Attack), as the game's table has it; 0 accuracy never misses (Swift, Shock Wave). */
    static const double ratio[13] = {0.33, 0.36, 0.43, 0.5, 0.6, 0.75, 1, 1.33, 1.66, 2, 2.33, 2.66, 3};
    FRMove m;
    if (!me->moves[i] || !me->pp[i] || !frMoveInfo(fr, me->moves[i], &m)) return 0;
    int type = me->moveType[i], at = me->stages[6] + 6 - foe->stages[7], a = foe->ability;
    double hit = maxHit ? 1 : me->accuracy[i] ? fmin(1, me->accuracy[i] / 100.0 * ratio[at < 0 ? 0 : at > 12 ? 12 : at]) : 1;
    double effect = frTypeEffect(fr, type, foe->types[0], foe->types[1]);
    if ((a == FR_LEVITATE && type == TYPE_GROUND) || (a == FR_FLASH_FIRE && type == TYPE_FIRE) || (a == FR_WATER_ABSORB && type == TYPE_WATER) ||
        (a == FR_VOLT_ABSORB && type == TYPE_ELECTRIC) || (a == FR_WONDER_GUARD && effect <= 1 && me->power[i] > 1))
        return 0;
    if ((m.effect == EFFECT_SNORE && !(me->status & 7)) || (m.effect == EFFECT_DREAM_EATER && !(foe->status & 7)) || m.effect == EFFECT_SPIT_UP) return 0;
    int power = me->power[i];
    if (m.effect == EFFECT_MAGNITUDE) power = 71; /* 10 to 150, by the odds */
    if (m.effect == EFFECT_LOW_KICK) { /* by the target's weight */
        int w = frWeight(fr, foe->species);
        power = w < 100 ? 20 : w < 250 ? 40 : w < 500 ? 60 : w < 1000 ? 80 : w < 2000 ? 100 : 120;
    }
    if (power <= 1) { /* a set amount, whatever the stats (immunities aside): SonicBoom's 20, Seismic Toss's level */
        if (!effect) return 0;
        double fixed = m.effect == EFFECT_SONICBOOM ? 20 : m.effect == EFFECT_DRAGON_RAGE ? 40
                     : m.effect == EFFECT_LEVEL_DAMAGE || m.effect == EFFECT_PSYWAVE ? me->level : m.effect == EFFECT_SUPER_FANG ? foe->hp / 2.0 : 0;
        return fixed * hit;
    }
    bool special = type >= 10;
    double (^stage)(int) = ^double(int s) { return s >= 6 ? (2 + s - 6) / 2.0 : 2.0 / (2 + 6 - s); };
    double attack = special ? me->spAttack * stage(me->stages[4]) : me->attack * stage(me->stages[1]) * (me->status & 0x10 ? 0.5 : 1); /* burned */
    double defense = special ? foe->spDefense * stage(foe->stages[5]) : foe->defense * stage(foe->stages[2]);
    double damage = (2.0 * me->level / 5 + 2) * power * attack / fmax(defense, 1) / 50 + 2;
    double sameType = type == me->types[0] || type == me->types[1] ? 1.5 : 1;
    double per = damage * sameType * effect * (maxHit ? 1 : 0.925) * hit * (a == FR_THICK_FAT && (type == TYPE_FIRE || type == TYPE_ICE) ? 0.5 : 1);
    if (m.effect == EFFECT_MULTI_HIT) per *= maxHit ? 5 : 3;
    if (m.effect == EFFECT_DOUBLE_HIT || m.effect == EFFECT_TWINEEDLE) per *= 2;
    bool slow = m.effect == EFFECT_RAZOR_WIND || m.effect == EFFECT_SKY_ATTACK || m.effect == EFFECT_SKULL_BASH || m.effect == EFFECT_SOLAR_BEAM ||
                m.effect == EFFECT_SEMI_INVULNERABLE || m.effect == EFFECT_FUTURE_SIGHT || (m.effect == EFFECT_RECHARGE && per < foe->hp);
    if (m.effect == EFFECT_FOCUS_PUNCH && !maxHit) per *= 0.3; /* lost if it's hit first */
    return slow && !maxHit ? per / 2 : per;
}

/* Selfdestruct and Explosion: the user faints too. */
bool botExplodes(FR *fr, int move) {
    FRMove m;
    return frMoveInfo(fr, move, &m) && m.effect == EFFECT_EXPLOSION;
}

/* What a hit can bring back on the one that lands it, in a wild battle (wild Pokémon pick their moves at random, so any hit
   can): bit 1, Counter (twice a physical hit's damage back), bit 2, Mirror Coat (twice a special one's), with PP left and not
   asleep past this turn; bit 4, Destiny Bond, its last move (the one that knocks it out goes down with it). A wild Wobbuffet
   has those and Safeguard, nothing else, and its 292 HP outlast any one hit of run 3's: Lapras's Surf (~177) or Raticate's
   Hyper Fang (~142), sent in once the Butterfree it trapped fainted, came back doubled would knock out either (288, 208 HP). */
static int reflects(FR *fr, const FRBattle *bt) {
    const FRBattler *foe = &bt->mon[1];
    int r = 0;
    for (int k = 0; k < 4 && !bt->trainer && (foe->status & 7) < 2; k++) {
        FRMove m;
        if (foe->moves[k] && foe->pp[k] && foe->moves[k] != foe->disabled && frMoveInfo(fr, foe->moves[k], &m))
            r |= (m.effect == EFFECT_COUNTER ? 1 : 0) | (m.effect == EFFECT_MIRROR_COAT ? 2 : 0);
    }
    return r | (!bt->trainer && foe->status2 & 0x2000000 ? 4 : 0); /* (STATUS2_DESTINY_BOND) */
}

/* A hit that isn't safe against what reflects (see reflects): what could come back would knock the one that lands it out,
   short of its least roll surely knocking the foe out first (a miss brings nothing back), or it might knock out one that's
   bonded. */
static bool unsafeHit(FR *fr, const FRBattler *me, const FRBattler *foe, int i, int reflect) {
    FRMove m;
    if (!reflect || !me->moves[i] || !me->pp[i] || !me->power[i] || !frMoveInfo(fr, me->moves[i], &m)) return false;
    maxHit = true;
    double most = botExpectedDamage(fr, me, foe, i);
    maxHit = false;
    bool back = me->moveType[i] < TYPE_MYSTERY ? reflect & 1 : me->moveType[i] > TYPE_MYSTERY && reflect & 2; /* (physical, special) */
    double least = most * (m.effect == EFFECT_MULTI_HIT ? 0.4 : 1) * 0.85;
    return most > 0 && ((back && least < foe->hp && 2 * fmin(most, foe->hp - 1) >= me->hp) || (reflect & 4 && most >= foe->hp));
}

/* One step of a 2 x 2 menu cursor toward a target (0 1 / 2 3), or A once it's there. */
static int pickInGrid(Bot *b, int cursor, int target, const char *what);
static int pickMove(Bot *b, int cursor, int target, const int moves[4], const char *what);
static int pickRow(Bot *b, int cursor, int target, const char *what);

/* Who'd do better out there against the foe: the standing Pokémon (not the one out, bt->partySlot) whose strongest hit
   knocks it out in the fewest turns. Forced (the one out fainted): whoever's best. Otherwise only someone else who'd take
   2 turns at most, or half the turns the one out would (stayTurns: a battle there's no running from, else 0), and can
   take the free hit the foe gets while they switch in. Those under the cap first: one at it only steps in when no one else
   can (its share of the EXP takes it past). -1 if no one. Run 6's Vaporeon, Quick Attack for 7 a turn, fought Pokémon
   Tower's Marowak (85 HP) alone till it fainted, Alakazam and Charmeleon on the bench. Against one that turns hits back (see
   reflects), by the hits that are safe for each (see unsafeHit). */
static int bench(FR *fr, const FRState *s, const FRBattle *bt, bool forced, int cap, double stayTurns) {
    const FRBattler *foe = &bt->mon[1];
    int best = -1, reflect = reflects(fr, bt);
    double bestTurns = 1e9;
    for (int capped = 0; capped < 2 && best < 0; capped++)
        for (int i = 0; i < s->partyCount; i++) {
            const FRMon *m = &s->party[i];
            if (!m->speciesId || m->hp <= 0 || i == bt->partySlot || (m->level >= cap) != capped) continue;
            int moves[4]; /* (with the PP it has left: run 6's Exeggutor, its attacks spent in Victory Road, came in against every
                             Geodude for a Zubat in training, and ran, so the Zubat never got its EXP) */
            for (int k = 0; k < 4; k++) moves[k] = m->pp[k] ? m->moves[k] : 0;
            double taken, hit = teamHit(fr, m->speciesId, m->level, moves, foe, &taken), turns = hit > 0 ? ceil(foe->hp / hit) : 1e6;
            if (reflect) { /* (its own stats and HP: what comes back is by them) */
                FRBattler c;
                teamBattler(fr, m, &c);
                hit = 0;
                for (int k = 0; k < 4; k++)
                    if (!unsafeHit(fr, &c, foe, k, reflect)) hit = fmax(hit, botExpectedDamage(fr, &c, foe, k));
                turns = hit > 0 ? ceil(foe->hp / hit) : 1e6;
            }
            if (!forced && ((turns > 2 && turns * 2 > stayTurns) || m->hp <= taken * (turns + 1))) continue;
            if (turns < bestTurns || (turns == bestTurns && m->hp > s->party[best].hp)) best = i, bestTurns = turns;
        }
    return best;
}

/* Healing items, weakest first, and what each restores: 999 all of it, 1999 all of it and a status cured (a Full Restore).
   Max Potion wasn't one: every League loss went in with four of them unused (run 5's Lapras at 8 HP to the Champion). */
enum { HEAL_KINDS = 5, RESTORE_KIND = 4 };
static const char *HEALS[HEAL_KINDS] = {"POTION", "SUPER POTION", "HYPER POTION", "MAX POTION", "FULL RESTORE"};
static const int HEALS_HP[HEAL_KINDS] = {20, 50, 200, 999, 1999};

/* A fight to win as well as it can be, whatever the EXP: a gym leader's, a rival's, the League's, Giovanni's. Others'
   EXP goes to whoever's under the cap (see team.h's cap). */
static bool mustWin(FR *fr, int trainer) {
    char name[32];
    frTrainerName(fr, trainer, name);
    return !strncmp(name, "LEADER", 6) || !strncmp(name, "RIVAL", 5) || !strncmp(name, "ELITE FOUR", 10) || !strncmp(name, "CHAMPION", 8) || !strncmp(name, "BOSS", 4);
}

/* In a trainer battle, the plan from here (team.h): ours as they stand (the one out as the battle has it, stat changes and
   all), theirs too. out0: ours out (-1: none), out1: theirs out or coming out; mode: TEAM_FREE... What if: reviving, that
   one of ours is back (half its HP); healing, the one out gets that much HP back (999 and up: all of it; 1999, its status
   cured too); either way the one out takes their hit meanwhile. Returns the party slot to have out, -1 if none. */
static int planFromHere(Bot *b, FR *fr, const FRState *s, const FRBattle *bt, int out0, int out1, int mode, int reviving, int healing, TeamPlan *plan) {
    FRBattler ours[6], theirs[6];
    FRMon enemy[6];
    int m = frEnemyParty(fr, enemy), n = s->partyCount;
    for (int i = 0; i < n; i++) {
        teamBattler(fr, &s->party[i], &ours[i]);
        if (i == bt->partySlot && bt->mon[0].species == s->party[i].speciesId) ours[i] = bt->mon[0];
    }
    for (int j = 0; j < m; j++) {
        teamBattler(fr, &enemy[j], &theirs[j]);
        if (j == bt->foeSlot && bt->mon[1].species == enemy[j].speciesId) theirs[j] = bt->mon[1];
    }
    if ((reviving >= 0 || healing) && out0 >= 0) {
        double hit = 0;
        if (reviving >= 0 && reviving < n) ours[reviving].hp = ours[reviving].maxHp / 2;
        if (healing >= 1999) ours[out0].status = 0;
        ours[out0].hp = ours[out0].hp + healing < ours[out0].maxHp ? ours[out0].hp + healing : ours[out0].maxHp;
        for (int k = 0; k < 4; k++) hit = fmax(hit, botExpectedDamage(fr, &bt->mon[1], &ours[out0], k) * 1.1);
        ours[out0].hp = ours[out0].hp > hit ? ours[out0].hp - (int)hit : 0;
    }
    int bag[16], held = 0; /* the bag's healing items, strongest first */
    for (int k = HEAL_KINDS - 1; k >= 0; k--)
        for (int c = frItemCount(fr, frItemId(fr, HEALS[k])); c > 0 && held < 16; c--) bag[held++] = HEALS_HP[k];
    teamPlanAgainst(fr, ours, n, theirs, m, bt->trainer ? frOpponent(fr) : 0, out0, out1, mode, b->planCap, bag, held, plan);
    return plan->lead;
}

enum { SHOP_RESERVE = 3000 }; /* money kept back when buying them (a Safari trip, balls later) */
static int shopReserve(FR *fr) { return frFlag(fr, 0x820) ? SHOP_RESERVE : 500; } /* before the first badge, a few Potions come
                                       first (a new game has ¥3000: it went into Viridian Forest with none, and poison did the rest) */

/* A Mart visit that bought no ball for want of money (the cheapest one it sells costs more than the bag holds: Cinnabar's has Great Balls at
   ₽600 and nothing under, run 4 with ₽572 went in, "Done shopping: 0 balls", out, and in again, for forty game minutes, four stalls): no
   more Marts for balls for twenty game minutes, and money for them is money that buys one only after that (ballMoney). */
static _Thread_local struct { const Bot *b; long until; } martBare;
static bool ballMoney(const Bot *b, FR *fr) { return frMoney(fr) >= 200 && !(martBare.b == b && frFrames(fr) < martBare.until); }

/* After the Hall of Fame no money comes in (every trainer's beaten), and it goes fast: 50 balls a legendary, coins for
   Porygon. What the bag holds that nothing here uses goes to a Mart once money's short, the dearest first: what's found (a Nugget...),
   and the vitamins, Rare Candies, incense, Ethers (they want a move picked, which no menu here does), X items, Repels, Escape Ropes,
   held items and every TM (only HMs are taught), a good ₽170,000 a run against the ₽108 the runs were left with. Never healing items,
   balls, stones, Elixirs (the League's PP) or Revives, nor what the game won't buy (no price: key items, HMs, Moon Stones, Master
   Balls), nor the trade evolutions' Dragon Scale, Metal Coat and Up-Grade (for Johto's species: ₽2,150, kept in case the dex ever
   goes past Kanto's 150). */
static const char *VALUABLES[] = {
    "NUGGET", "STAR PIECE", "HP UP", "PROTEIN", "IRON", "CARBOS", "CALCIUM", "ZINC", "PP UP", "PP MAX", "SEA INCENSE", "LAX INCENSE",
    "BIG PEARL", "BIG MUSHROOM", "RARE CANDY", "STARDUST", "MAX ETHER", "PEARL", "ETHER",
    "X ACCURACY", "GUARD SPEC.", "MAX REPEL", "DIRE HIT", "ESCAPE ROPE", "X DEFEND", "X ATTACK", "SUPER REPEL", "TINYMUSHROOM", "X SPEED", "X SPECIAL", "REPEL",
    "CLEANSE TAG", "QUICK CLAW", "BLACKGLASSES", "NEVERMELTICE", "SILK SCARF"};
enum { VALUABLE_KINDS = sizeof VALUABLES / sizeof *VALUABLES, SELL_TMS = 1 }; /* (SELL_TMS 0: the TMs stay: not one is ever taught, the HMs are) */
enum { SELL_BELOW = 30000, MONEY_LOW = 3000 }; /* (3000, not 10000: with loans and breeding a Champion barely spends, and run 5 at ₽7,868 spent hours training a Lv 26 Raichu and a Lv 21 Jynx for a money rematch instead of trading) MONEY_LOW: with no valuables left, the League again for its prize money (see
                                                   moneyRematch) */

static int valuableId(FR *fr, int k) { /* (looked up once: FireRed's and LeafGreen's are the same) */
    static _Thread_local int ids[VALUABLE_KINDS];
    return ids[k] ? ids[k] : (ids[k] = frItemId(fr, VALUABLES[k]));
}

/* The TMs (TM01 to TM50, one id after the other) are sold from the TM Case, not the Items pocket. */
static int tmFirst(FR *fr) {
    static _Thread_local int first;
    return first ? first : (first = frItemId(fr, "TM01"));
}
static bool isTM(FR *fr, int item) { return SELL_TMS && item > 0 && item >= tmFirst(fr) && item < tmFirst(fr) + 50; }

static bool isValuable(FR *fr, int item) {
    for (int k = 0; k < VALUABLE_KINDS; k++)
        if (item > 0 && item == valuableId(fr, k)) return true;
    return isTM(fr, item);
}

/* What they'd fetch, all of them (half the price, as a Mart pays), and the first to sell (0: none): the Items pocket's first, the TMs last. */
static int valuables(FR *fr, int *first) {
    static _Thread_local int off = -1;
    uint16_t counts[400];
    int worth = 0;
    if (first) *first = 0;
    if (off < 0) off = getenv("FR_NO_SELL") != NULL; /* (TEST: nothing's sold, as the suite's saves from before this had it: they hold the dead stock and little money) */
    if (off) return 0;
    frBagCounts(fr, counts);
    for (int k = 0; k < VALUABLE_KINDS; k++) {
        int item = valuableId(fr, k);
        if (item <= 0 || !counts[item]) continue;
        worth += counts[item] * (frItemPrice(fr, item) / 2);
        if (first && !*first) *first = item;
    }
    for (int item = tmFirst(fr); SELL_TMS && item > 0 && item < tmFirst(fr) + 50; item++) {
        if (!counts[item]) continue;
        worth += counts[item] * (frItemPrice(fr, item) / 2);
        if (first && !*first) *first = item;
    }
    return worth;
}

/* Room in the bag for one more of an item: some there already to add to, or a free slot in its pocket (Items holds 42 kinds:
   runs 1 and 3, theirs full, asked the clerk for Potions they couldn't take and asked again, for hours) */
static bool bagRoom(FR *fr, int item) {
    int pocket = item > 0 ? frItemPocket(fr, item) - 1 : -1;
    return pocket < 0 || pocket > 4 || frBagSlot(fr, pocket, item) >= 0 || frBagSlot(fr, pocket, 0) >= 0;
}
static bool pocketFull(FR *fr) { return frBagSlot(fr, 0, 0) < 0; } /* (Items: then valuables are sold, whatever the money) */

static int healsHeld(FR *fr) {
    int held = 0;
    for (int k = 0; k < HEAL_KINDS; k++) held += frItemCount(fr, frItemId(fr, HEALS[k]));
    return held;
}

/* Balls of every kind: how many it has. */
static int ballsHeld(Bot *b, FR *fr) {
    static const char *names[3] = {"ULTRA BALL", "GREAT BALL", "POKé BALL"};
    int held = 0;
    for (int i = 0; i < 3; i++) {
        if (!b->balls[i]) b->balls[i] = frItemId(fr, names[i]);
        held += frItemCount(fr, b->balls[i]);
    }
    return held;
}

/* The ball to throw: the cheapest it holds (Poké, then Great, then Ultra). Against a one-off (catch rate 3) the three kinds' odds are as
   2 : 3 : 5 for prices as 1 : 3 : 6, and a wild Pokémon's go about as 1 : 1.4 : 2 for the same prices: an Ultra Ball costs more
   than the catch it saves (run 6: 118 Ultra Balls, Rs 141,600, and Moltres and Zapdos still to get; the fleet's real catches after the Hall of
   Fame, runs 1, 2, 4, 5, 6: Poké Ball 2.2 throws a catch, Rs 439; Great Ball 2.1, Rs 1,239; Ultra Ball 1.6, Rs 1,926). strongest: the other way, for a shiny
   (every ball it takes: the bank keeps it). FR_BALLPOLICY (an experiment's hook): the order, by letters, "pgu" Poké, Great, Ultra. */
static int bestBall(Bot *b, FR *fr, bool strongest) {
    ballsHeld(b, fr);
    static _Thread_local const char *hook;
    static _Thread_local bool hooked;
    if (!hooked) hook = getenv("FR_BALLPOLICY"), hooked = true; /* (once: this is asked every frame of a battle) */
    const char *order = hook;
    if (!order || strlen(order) != 3) order = strongest ? "ugp" : "pgu";
    for (int i = 0; i < 3; i++) {
        int k = order[i] == 'u' ? 0 : order[i] == 'g' ? 1 : 2;
        if (frItemCount(fr, b->balls[k])) return b->balls[k];
    }
    return b->balls[2];
}

/* What the bag's balls come to, in Poké Balls: a Great Ball counts 1.5, an Ultra Ball 2.5 (their odds against a one-off, 3 and 5, to a Poké
   Ball's 2): what the stock-up errands compare to (see shop's scaling). */
static int ballsWorth(Bot *b, FR *fr) {
    ballsHeld(b, fr);
    return frItemCount(fr, b->balls[2]) + frItemCount(fr, b->balls[1]) * 3 / 2 + frItemCount(fr, b->balls[0]) * 5 / 2;
}

/* The chance one ball catches it, worked out as the game does: the catch rate times the ball's bonus (in tenths: Ultra 20,
   Great 15, Poké 10), times (3 max HP - 2 HP) / 3 max HP, twice asleep or frozen, half again poisoned, burned or paralyzed;
   then four shakes, each 1048560 / sqrt(sqrt(16711680 / that)) in 65536. A Lv 50 Articuno at 1 HP is 2 in 100 an Ultra
   Ball, asleep 4 in 100. */
static double catchOdds(Bot *b, FR *fr, int ball, int rate, int hp, int maxHp, uint32_t status) {
    ballsHeld(b, fr);
    int bonus = ball == b->balls[0] ? 20 : ball == b->balls[1] ? 15 : 10;
    if (maxHp <= 0 || hp <= 0) return 0;
    int odds = rate * bonus / 10 * (maxHp * 3 - hp * 2) / (maxHp * 3);
    if (status & 0x27) odds *= 2;
    if (status & 0xD8) odds = odds * 15 / 10;
    if (odds > 254) return 1;
    if (odds <= 0) return 0;
    double shake = 1048560 / (int)sqrt((int)sqrt(16711680 / odds)) / 65536.0;
    return shake * shake * shake * shake;
}

/* A long catch counts as progress while it's getting somewhere, so it isn't taken for a stall: run 3 threw 32 Ultra Balls at
   Articuno (at 1 HP, 2 in 100 a ball: nothing on the team could put it to sleep), more than 10 game minutes, and caught it
   just as the stall was counted (an earlier go had run out of balls the same way, and that stall came on the walk out, as
   it came up B3F's ladder: "Read on"); run 5 fished up Seaking after Seaking in the Safari Zone, a few balls at each, 10 minutes
   without one, and none of it counted (the bite's message reads as a scene, so the battle wasn't one sought out). A try is a
   ball at a one-off or a shiny weakened to half its HP or less, or asleep or paralyzed, or a Safari Zone encounter with one
   it wants (a ball or bait at it): each counts, and adds its chance of a catch to the species' tally (an encounter a quarter:
   Chansey's with bait, the hardest's). At 3, when it would have been caught 19 times in 20, or 150 balls, it's set aside for
   two game hours: not wanted by the plan (dexAside), a one-off run from as when out of balls, and no more tries counted.
   A shiny never is, nor Snorlax (in the road): past those its tries go on counting, ball by ball, or a long Snorlax catch
   would read as no progress, a stall in 10 minutes (and, before the Hall of Fame, a rush after two). */
enum { CATCH_ODDS = 3, CATCH_BALLS = 150, CATCH_ASIDE = 120 * 3600 };
static bool catchAside(const Bot *b, FR *fr, int national) {
    for (int i = 0; i < 8; i++)
        if (b->catchTally[i].species == national && frFrames(fr) < b->catchTally[i].until && b->catchTally[i].until - frFrames(fr) <= CATCH_ASIDE)
            return true;
    return false;
}
static void catchTry(Bot *b, FR *fr, int national, double odds, bool counts, bool mayAside) {
    int at = -1, free = 0;
    long now = frFrames(fr);
    for (int i = 0; i < 8; i++) { /* its entry, else the least lately tried that isn't set aside */
        bool aside = catchAside(b, fr, b->catchTally[i].species), wasAside = catchAside(b, fr, b->catchTally[free].species);
        if (b->catchTally[i].species == national) at = i;
        if (wasAside > aside || (wasAside == aside && b->catchTally[i].at < b->catchTally[free].at)) free = i;
    }
    if (at < 0) at = free, memset(&b->catchTally[at], 0, sizeof b->catchTally[at]), b->catchTally[at].species = national;
    if (catchAside(b, fr, national)) return;
    if (b->catchTally[at].until) b->catchTally[at].odds = b->catchTally[at].tries = b->catchTally[at].until = 0; /* (set aside and
                                       back: a fresh go) */
    b->catchTally[at].at = now;
    if (b->catchTally[at].odds >= CATCH_ODDS || b->catchTally[at].tries >= CATCH_BALLS) { /* (one never set aside, on past them: still
                                       progress) */
        b->catchWork += counts && !mayAside;
        return;
    }
    b->catchTally[at].odds += odds, b->catchTally[at].tries++, b->catchWork += counts;
    if ((b->catchTally[at].odds >= CATCH_ODDS || b->catchTally[at].tries >= CATCH_BALLS) && mayAside) b->catchTally[at].until = now + CATCH_ASIDE;
}

/* A move that does no damage but wins the fight: sleep (the foe loses turns), paralysis (a faster one goes after, and a
   quarter of its turns), Leech Seed and poison (HP every turn). Worth a turn only in a fight that'll go on: 3 or more of
   its best hits (4 for poison), or one being caught (asleep or paralyzed, the ball's odds go up). Twice per foe at most:
   one can miss, and an ability (Insomnia, Limber, Immunity) can make it never work. The best first: sleep, paralysis,
   Leech Seed, poison. Bulbasaur's Leech Seed, Sleep Powder and PoisonPowder went unused while it Tackled its way along.
   Worn down (wear: one that can't hurt it, and turns its hits back: see reflects), only what takes HP from it a turn at a
   time, poison, then Leech Seed, then sleep (it reflects nothing asleep), unless a hit knocks it out now: paralysis does
   nothing there, and keeps poison off (run 3's Butterfree, trapped by a wild Wobbuffet, Stun Spored it, and had nothing else
   that hurt it once Tackle's PP was gone). Nothing while Safeguard's up on its side. */
static int statusMove(Bot *b, FR *fr, const FRBattler *me, const FRBattler *foe, double best, bool catching, bool wear) {
    static const char *SLEEP[] = {"SPORE", "SLEEP POWDER", "LOVELY KISS", "HYPNOSIS", "SING", "GRASSWHISTLE"};
    static const char *PARALYZE[] = {"THUNDER WAVE", "STUN SPORE", "GLARE"};
    static const char *POISON[] = {"TOXIC", "POISONPOWDER", "POISON GAS"};
    int key = foe->species << 8 | foe->level;
    if (key != b->statusFoe) b->statusFoe = key, b->statusTries = 0;
    if (catching && frBattlerStatus(fr, 1) & 0x47) b->statusTries = 0; /* (asleep or paralyzed: it took, so once it wears off it's
                                       tried again; a one-off's catch goes on for dozens of balls, a sleep for a few turns) */
    if (b->statusTries >= 2 || me->hp <= 0 || foe->hp <= 0 || frRead(fr, frSym(fr, "gSideStatuses") + 2, 2) & 0x20) return -1; /* (SIDE_STATUS_SAFEGUARD) */
    double turns = best > 0 ? ceil(foe->hp / best) : 99;
    if (wear) turns = turns >= 2 ? 99 : 0;
    bool statused = frBattlerStatus(fr, 1) & 0xFF, seeded = frBattlerSeeded(fr, 1);
    bool is[18] = {0};
    is[foe->types[0] % 18] = is[foe->types[1] % 18] = true;
    int pick = -1, rank = 9;
    for (int i = 0; i < 4; i++) {
        if (!me->moves[i] || !me->pp[i] || me->moves[i] == me->disabled || b->refused >> i & 1) continue;
        const char *name = me->moveNames[i];
        int r = 9;
        for (int k = 0; k < 6; k++)
            if (!strcmp(name, SLEEP[k]) && !statused && (turns >= 3 || catching)) r = wear ? 2 : 0;
        for (int k = 0; k < 3; k++)
            if (!strcmp(name, PARALYZE[k]) && !statused && !(k == 0 && is[TYPE_GROUND]) && ((turns >= 3 && foe->speed > me->speed) || catching) && !wear) r = 1;
        if (!strcmp(name, "LEECH SEED") && !seeded && !is[TYPE_GRASS] && turns >= 3 && !catching) r = wear ? 1 : 2;
        for (int k = 0; k < 3; k++)
            if (!strcmp(name, POISON[k]) && !statused && !is[TYPE_POISON] && !is[TYPE_STEEL] && turns >= 4 && !catching) r = wear ? 0 : 3;
        if (r < rank) rank = r, pick = i;
    }
    return pick;
}

/* A turn passed with nothing that can come back of it, against one that turns hits back (see reflects): a move that does no
   damage (Counter and Mirror Coat fail against it, so a wild Wobbuffet's PP runs down to Struggle, and then it's hit), not one
   that costs its user (Memento, Perish Song where there's no getting away, Belly Drum, Substitute, Pain Split, a Ghost's Curse,
   a sandstorm or hail), turns into another move (Metronome, Assist, Nature Power, Sleep Talk, Mirror Move), switches out (Baton
   Pass) or gives its item away (Trick). The best first: Roar or Whirlwind (a wild one flees), a heal while it's hurt, sleep
   where it'd take (asleep, it sends nothing back), then whichever has the most PP left. -1 if none. */
static int passMove(Bot *b, FR *fr, const FRBattler *me) {
    bool stopped = frBattlerStatus(fr, 1) & 0xFF || frRead(fr, frSym(fr, "gSideStatuses") + 2, 2) & 0x20; /* (a status on it already, or
                                       its Safeguard up) */
    int pick = -1, rank = 9;
    for (int i = 0; i < 4; i++) {
        FRMove m;
        if (!me->moves[i] || !me->pp[i] || me->power[i] || me->moves[i] == me->disabled || b->refused >> i & 1 || !frMoveInfo(fr, me->moves[i], &m)) continue;
        int e = m.effect, r = 3;
        if (e == EFFECT_MIRROR_MOVE || e == EFFECT_SUBSTITUTE || e == EFFECT_METRONOME || e == EFFECT_PAIN_SPLIT || e == EFFECT_SLEEP_TALK ||
            e == EFFECT_PERISH_SONG || e == EFFECT_SANDSTORM || e == EFFECT_BATON_PASS || e == EFFECT_BELLY_DRUM || e == EFFECT_HAIL ||
            e == EFFECT_MEMENTO || e == EFFECT_NATURE_POWER || e == EFFECT_TRICK || e == EFFECT_ASSIST ||
            (e == EFFECT_CURSE && (me->types[0] == TYPE_GHOST || me->types[1] == TYPE_GHOST)))
            continue;
        if (e == EFFECT_ROAR) r = 0;
        else if ((e == EFFECT_RECOVER || e == EFFECT_SOFTBOILED || e == EFFECT_MORNING_SUN || e == EFFECT_SYNTHESIS || e == EFFECT_MOONLIGHT) && me->hp < me->maxHp) r = 1;
        else if ((e == EFFECT_SLEEP || e == EFFECT_YAWN) && !stopped) r = 2;
        if (pick < 0 || r < rank || (r == rank && me->pp[i] > me->pp[pick])) rank = r, pick = i;
    }
    return pick;
}

static bool eggIn(FR *fr, int slot);

/* The one-off whose battle's game decide's soft reset has kept, to put back (national), 0 if none or out of tries (set as each decision starts). */
static _Thread_local int reloadFor;

/* How many times one one-off's battle is put back before it's left alone: a try that ends with the foe knocked out, the team wiped or the balls gone puts
   the game back to before the battle, and each time that's one more try. It was 40, and run 2 (a rehearsal fleet's, Moltres with a Lv 55 Dragonite and a
   Lv 42 Rhydon in its party) was at 44 encounters of it with none caught: the 40th used up, no game to put it back to, the 41st knocked it out and it's gone
   for good, and so is that game's 150. Cheap balls made the tries many (a Poké Ball's odds against a catch rate of 3 are 0.8%), so: 400 of them, and then not
   fought blind: left alone ten game hours, a new count and a new kept game after. */
enum { ONEOFF_TRIES = 400, ONEOFF_REST = 600 * 3600 };
static void restOneOff(Bot *b, FR *fr, uint32_t script) { /* its errand left alone for a while (see skipped) */
    int slot = 0;
    for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
    b->skip[slot] = script, b->skipUntil[slot] = frFrames(fr) + ONEOFF_REST;
}

/* How many of the party can take a one-off's hits for a few turns more: three of its strongest (a high roll, as `danger`), counting the one
   out (at its HP in the battle, stages and all) if `out` is asked for. A long catch is as many of its turns as balls thrown (a
   Poké Ball's 1 in 120, against Moltres, is the average: 2 in 100 an Ultra Ball) and nothing heals the team meanwhile: run 6's
   Charizard Lv 96 and five far behind it (Seaking and Gyarados 66, Electabuzz and Jynx 30, Vileplume 27) went down one by one, the
   last on its 40th turn, a blackout: 3 of 20 catches with Ultra Balls, 300 of them to throw. */
static int steadyMons(FR *fr, const FRState *s, const FRBattle *bt, bool out) {
    int steady = 0;
    for (int i = 0; i < s->partyCount; i++) {
        bool outNow = i == bt->partySlot && bt->mon[0].species == s->party[i].speciesId;
        if (!s->party[i].speciesId || eggIn(fr, i) || (outNow && !out)) continue;
        FRBattler c;
        teamBattler(fr, &s->party[i], &c);
        if (outNow) c = bt->mon[0];
        double hit = 0;
        for (int k = 0; k < 4; k++) hit = fmax(hit, botExpectedDamage(fr, &bt->mon[1], &c, k) * 1.25);
        steady += c.hp > 0 && c.hp > hit * 3;
    }
    return steady;
}

static int battle(Bot *b, FR *fr) {
    FRBattle bt;
    frBattle(fr, &bt);
    if (!b->inBattle) b->runFails = 0;
    if (!b->inBattle) b->trainerBattle = bt.trainer, b->switchTo = b->forget = b->moveTried = -1, b->switched = b->running = b->cantRun = false, b->refused = b->foeSeen = b->switchTries = b->throws = b->healItem = 0, b->throwing = false,
                      b->offered = 0, b->planKey = 0, b->planCap = bt.trainer && !mustWin(fr, frOpponent(fr)) ? b->cap : 101;
    if (!b->inBattle && (b->activity == BOT_HUNT || b->activity == BOT_TRAIN)) b->progressAt = frFrames(fr); /* one sought out
                                                                      is progress (a long hunt); one met on the way, run from, isn't */
    b->inBattle = true;
    b->foeOnce = bt.once; /* (a wild one that won't come again: what a wipe is put back for, see decide) */
    /* A move the game won't take (Disable, Torment, Taunt...) sends it back to choosing a move without a new turn: leave
       that one out until the next. Disable is also read directly. */
    /* Back here after RUN: it failed. From a faster foe that's bad luck, and each try's odds climb (30 in 256 a time), so
       it keeps trying; four failed means it's trapped (Arena Trap, Mean Look), and it fights. A Lv 5 Charmander that
       fought on after one failed try lost to Route 1's Pidgey (5 a hit and first, to its 4). */
    if (bt.phase == FR_CHOOSE_ACTION) b->refused = 0, b->moveTried = -1, b->runFails += b->running, b->cantRun |= b->runFails >= 4, b->running = false;
    if (bt.phase == FR_CHOOSE_MOVE && b->moveTried >= 0) b->refused |= 1 << b->moveTried, b->moveTried = -1;
    if (bt.outcome) b->outcome = bt.outcome;
    const FRBattler *me = &bt.mon[0], *foe = &bt.mon[1];
    int foeSpecies = foe->species; /* a wild one's own species, from its party slot: Ditto's Transform puts the one it copied
                                      in its battle slot, which would pass for one already caught */
    FRMon wild[6];
    if (!bt.trainer && frEnemyParty(fr, wild) > 0 && wild[0].speciesId) foeSpecies = wild[0].speciesId;
    double danger = 0; /* the foe's strongest hit on it, on a high roll */
    for (int k = 0; k < 4; k++) danger = fmax(danger, botExpectedDamage(fr, foe, me, k) * 1.25);
    /* Trapped, as the game has it: no running (Shadow Tag on theirs, Arena Trap unless it flies or floats, Magnet Pull on a
       Steel one; Mean Look, Spider Web or Block on it, a Wrap, Bind, Fire Spin or Clamp still holding it, its own Ingrain), and
       no switching out, Run Away or not. RUN only learned it by failing four times, a turn each, and a switch by the party
       screen refusing it (run 3's Butterfree, held by a wild Wobbuffet's Shadow Tag, tried both, over and over). */
    bool flies = me->types[0] == TYPE_FLYING || me->types[1] == TYPE_FLYING, steel = me->types[0] == TYPE_STEEL || me->types[1] == TYPE_STEEL;
    bool tagged = foe->ability == 23 || (foe->ability == 71 && !flies && me->ability != FR_LEVITATE) || (foe->ability == 42 && steel); /* (Shadow
                                       Tag, Arena Trap, Magnet Pull) */
    bool held = me->status2 & 0x4000000 || frRead(fr, frSym(fr, "gStatuses3"), 4) & 0x400; /* (STATUS2_ESCAPE_PREVENTION; STATUS3_ROOTED) */
    bool wrapped = me->status2 & 0xE000; /* (STATUS2_WRAPPED: for a few turns) */
    bool lasting = !bt.trainer && me->hp > 0 && (tagged || held), penned = lasting || (!bt.trainer && me->hp > 0 && wrapped); /* (no switching) */
    bool noRun = b->cantRun || (penned && (held || wrapped || me->ability != 50)); /* (Run Away gets away from what an ability holds) */
    int reflect = reflects(fr, &bt);
    double raw[4]; /* (each move's damage, whatever comes back of it) */
    b->bestMove = 0;
    for (int i = 0; i < 4; i++) { /* (Selfdestruct only to take the foe down with it, when it's going down anyway) */
        bool usable = me->moves[i] && me->pp[i] && me->moves[i] != me->disabled && !(b->refused >> i & 1);
        b->moveScore[i] = raw[i] = usable ? botExpectedDamage(fr, me, foe, i) : -1;
        if (usable && botExplodes(fr, me->moves[i]) && !(danger >= me->hp && b->moveScore[i] * 2 * 0.85 >= foe->hp)) b->moveScore[i] = 0;
        if (usable && unsafeHit(fr, me, foe, i, reflect)) b->moveScore[i] = 0; /* (what comes back would knock it out: see reflects) */
        if (b->moveScore[i] > b->moveScore[b->bestMove]) b->bestMove = i;
    }
    double bestScore = b->moveScore[b->bestMove];
    bool wear = reflect & 3 && danger <= 0; /* (nothing hurts it but what it sends back: see statusMove) */
    int hinder = statusMove(b, fr, me, foe, bestScore, false, wear), bestPick = b->bestMove; /* (bestMove changes below to weaken one
                                                                                     being caught: then it's that, not this) */
    if (me->name[0] && foe->name[0] && (foe->hp || bt.outcome)) snprintf(b->goal, sizeof b->goal, "%s: %s vs %s", bt.trainer ? "Battle" : "Wild battle", me->name, foe->name);
    if (foe->name[0] && bt.active) {
        char trainer[32] = "wild";
        if (bt.trainer) frTrainerName(fr, frOpponent(fr), trainer);
        snprintf(b->foe, sizeof b->foe, "%s%s %s Lv %d", trainer, bt.trainer ? "'s" : "", foe->name, foe->level);
        b->foeTrainer = bt.trainer ? frOpponent(fr) : 0, b->foeSpecies = foe->species;
    }
    else snprintf(b->goal, sizeof b->goal, "Battle starting");
    /* PP left in moves that do damage, and in the strong ones (within 3/4 of its best, counting the same-type bonus):
       Scratch's PP doesn't count once Ember and Metal Claw are spent. Pokémon Centers refill it. */
    int attackPP = 0, strongPP = 0;
    double strongest = 0, strength[4] = {0};
    for (int i = 0; i < 4; i++) {
        if (!me->power[i]) continue;
        attackPP += me->pp[i];
        strength[i] = me->power[i] * (me->moveType[i] == me->types[0] || me->moveType[i] == me->types[1] ? 1.5 : 1);
        strongest = fmax(strongest, strength[i]);
    }
    int strongFull = 0; /* the strong ones' PP when full: a lone Blizzard has 5, so "under 6" was low straight from the Center (run 3's
                           Jynx went back for PP after every walk out) */
    for (int i = 0; i < 4; i++) {
        FRMove info;
        if (strength[i] < strongest * 0.75 || !strength[i]) continue;
        strongPP += me->pp[i];
        strongFull += frMoveInfo(fr, me->moves[i], &info) ? info.pp : 10;
    }
    if (me->species) b->lowPP = attackPP < 8 || strongPP < (strongFull >= 12 ? 6 : strongFull / 2);
    b->activity = BOT_BATTLE;
    if (me->moves[b->bestMove] && b->moveScore[b->bestMove] > 0) {
        double effect = frTypeEffect(fr, me->moveType[b->bestMove], foe->types[0], foe->types[1]);
        because(b, "%s does ~%.0f HP%s", me->moveNames[b->bestMove], b->moveScore[b->bestMove],
                effect > 1 ? ": super effective" : effect < 1 ? ": the best of a weak set" : ", its strongest hit");
    }
    if (bt.phase == FR_LEARN_MOVE) { /* a fifth move: YES and pick one to forget if it's better; else NO, then YES to stop */
        FRState s;
        frState(fr, &s);
        int move, who = frLearner(fr, &move);
        b->forget = who >= 0 && who < s.partyCount ? teamForget(fr, s.party[who].speciesId, s.party[who].moves, move) : -1;
        FRMove learn, old;
        frMoveInfo(fr, move, &learn);
        if (b->forget >= 0 && frMoveInfo(fr, s.party[who].moves[b->forget], &old)) {
            snprintf(b->goal, sizeof b->goal, "%s learns %s, forgetting %s", s.party[who].species, learn.name, old.name);
            return press(b, FR_A, 4, 12, "YES");
        }
        snprintf(b->goal, sizeof b->goal, "Keep %s's four moves", who >= 0 && who < s.partyCount ? s.party[who].species : me->name);
        return press(b, FR_B, 4, 12, "NO");
    }
    if (bt.phase == FR_STOP_LEARNING) return press(b, FR_A, 4, 12, "YES");
    /* "Will RED change POKéMON?": theirs is about to come out (bt.foeNext). YES if the plan (team.h) has someone else of
       ours for it: switching now, nothing hits them on the way in. NO otherwise, and to "Use next POKéMON?" in the wild. */
    if (bt.phase == FR_YES_NO) {
        if (bt.trainer && !bt.doubles && me->hp > 0 && bt.foeNext >= 0 && b->offered != bt.foeNext + 1) {
            FRState s;
            TeamPlan plan;
            frState(fr, &s);
            int lead = planFromHere(b, fr, &s, &bt, bt.partySlot, bt.foeNext, TEAM_FREE, -1, 0, &plan);
            b->offered = bt.foeNext + 1, b->switchTo = lead >= 0 && lead != bt.partySlot && s.party[lead].hp > 0 ? lead : -1, b->switchTries = 0;
            if (b->switchTo >= 0) b->switchSpecies = s.party[lead].speciesId, b->switchLevel = s.party[lead].level;
        }
        if (!bt.trainer && me->hp == 0 && b->mission == BOT_PLAY) { /* "Use next POKéMON?" against a legendary (or a shiny), with
                                       balls and someone fresh: YES, on with the balls (NO runs: run 1 got away from Moltres at 5% HP
                                       with 38 Ultra Balls left, once Alakazam fainted) */
            FRState s;
            FRMonData wild;
            frState(fr, &s);
            bool shiny = frEnemyData(fr, 0, &wild) && frShiny(wild.personality, wild.otId), fresh = false;
            for (int i = 0; i < s.partyCount; i++) fresh |= i != bt.partySlot && s.party[i].hp * 2 >= s.party[i].maxHp;
            if (bt.once && !shiny && !dexHave(fr, frNational(fr, foeSpecies))) {
                bool putBack = reloadFor && reloadFor == frNational(fr, foeSpecies); /* (a game kept to go back to: see decide's soft reset) */
                if (!ballsHeld(b, fr) && putBack) { /* no balls: the game before the battle, balls and all, not away from it (no more ball is ever thrown) */
                    b->retreat = true;
                    snprintf(b->goal, sizeof b->goal, "Put the catch back: out of balls");
                    because(b, "Not caught, and nothing left to throw: the game before the battle, the balls and all");
                    return press(b, 0, 0, 1, "-");
                }
                if (putBack) { /* a wipe is put back too (see decide), so the last ones go in as well: every ball tried before then */
                    fresh = false;
                    for (int i = 0; i < s.partyCount; i++) fresh |= i != bt.partySlot && s.party[i].hp > 0;
                } else if (fresh && steadyMons(fr, &s, &bt, false) < 1) fresh = false; /* nothing to put back to: none left that takes its hits for a few
                                       turns (see steadyMons): away, not the next one out, which could be the last, and a blackout is the game over */
            }
            if ((bt.once || shiny) && fresh && ballsHeld(b, fr) && (shiny || !catchAside(b, fr, frNational(fr, foeSpecies)))) { /* (not
                                       one set aside: see catchTry) */
                snprintf(b->goal, sizeof b->goal, "Next Pokémon out: on with the catch");
                because(b, "It won't come again: another one out, and more balls");
                return bt.yesNoCursor ? press(b, FR_UP, 4, 8, "up") : press(b, FR_A, 4, 12, "YES");
            }
            if (bt.ghost && frHasItem(fr, frItemId(fr, "SILPH SCOPE")) && fresh) { /* Pokémon Tower's Marowak: fought out, not run
                                       from (it comes back with its scene, as it was: run 6 led Vaporeon into it again) */
                snprintf(b->goal, sizeof b->goal, "Next Pokémon out: on with the fight");
                return bt.yesNoCursor ? press(b, FR_UP, 4, 8, "up") : press(b, FR_A, 4, 12, "YES");
            }
        }
        if (b->switchTo < 0) return press(b, FR_B, 4, 12, "NO");
        b->healItem = b->healSpecies = 0; /* (an item from the turn before is used: it's this screen now) */
        FRMon next[6];
        int count = frEnemyParty(fr, next);
        snprintf(b->goal, sizeof b->goal, "Switch for their %s", bt.foeNext < count ? next[bt.foeNext].species : "next one");
        because(b, "The plan has another answer for it, and switching now costs no hit");
        return bt.yesNoCursor ? press(b, FR_UP, 4, 8, "up") : press(b, FR_A, 4, 12, "YES");
    }
    /* Doubles: both of ours on the same one of theirs, the first still standing (battler 1, else 3: the one its moves were
       sized up against), so it goes down a turn sooner. Right steps through the targets; a few presses and it takes
       whichever's up (a move that can't aim at it). */
    static _Thread_local int aimed;
    if (bt.phase != FR_CHOOSE_TARGET) aimed = 0;
    if (bt.phase == FR_CHOOSE_TARGET) {
        int foe = frRead(fr, frSym(fr, "gBattleMons") + 0x58 * 1 + 0x28, 2) ? 1 : 3;
        if (frRead(fr, frSym(fr, "gMultiUsePlayerCursor"), 1) != foe && aimed++ < 4) return press(b, FR_RIGHT, 4, 12, "next target");
        return press(b, FR_A, 4, 12, "target");
    }
    b->ball = bestBall(b, fr, false);
    b->throwing = false;
    if (bt.safari) { /* no fighting here: run from what's owned; for the rest, bait the hard ones (it halves their catch odds
                        but cuts the chance they run by four) while they aren't eating, else throw; and always throw on a
                        turn it's going to run after. Rocks never pay. (Played out with the game's own odds, Seaking, 60 to
                        catch and 75 to flee, is caught in 46 encounters of 100 so, 32 with balls alone, 31 a rock first: with
                        the casts between counted, a catch comes about as soon each way.) */
        FRSpecies sp;
        frSpeciesInfo(fr, foeSpecies, &sp);
        int national = frNational(fr, foeSpecies);
        bool post = frFlag(fr, 0x82C), wanted = dexWanted(dexNow(fr), national), had = dexHave(fr, national);
        bool want = foeSpecies && (!had || (post && wanted)) && (post || wanted) && !catchAside(b, fr, national); /* (before the Hall of
                                       Fame, only what the plan wants: the team's; after it, one had that's wanted again too: a spare to
                                       lend, see dexProvide; never one that's had its tries, see catchTry) */
        int choice = !want ? 3 : !bt.fleeing && sp.catchRate <= 76 && bt.eating <= 1 ? 1 : 0;
        static const char *names[4] = {"BALL", "BAIT", "ROCK", "RUN"};
        b->activity = want ? BOT_CATCHING : BOT_BATTLE;
        snprintf(b->goal, sizeof b->goal, want ? "Catch %s: %s" : "Run from %s", foe->name, names[choice]);
        if (want) because(b, "%s %s%s", foe->name, had ? "is wanted again" : "isn't in the Pokédex", choice == 1 ? ": bait first, it's hard to catch and quick to run" : "");
        if (want && bt.phase == FR_CHOOSE_ACTION && bt.actionCursor == choice && !b->throws++) catchTry(b, fr, national, 0.25, true, true); /* (an
                                       encounter tried: progress, see catchTry) */
        if (bt.phase == FR_CHOOSE_ACTION) return pickInGrid(b, bt.actionCursor, choice, names[choice]);
        return press(b, FR_B, 4, 8, "B"); /* the text (and NO to a nickname) */
    }
    bool unseen = bt.ghost && !frHasItem(fr, frItemId(fr, "SILPH SCOPE")); /* a ghost it can't see: no catching, no hitting */
    /* No running from one that won't come again, nor from the Marowak (its scene starts over until it's beaten). */
    /* A shiny (1 in 8,192) is caught whatever it is, owned or not: never run from, never knocked out, every ball tried.
       The bank keeps every one. */
    FRMonData wildData;
    bool shiny = !bt.trainer && frEnemyData(fr, 0, &wildData) && wildData.otId == frTrainerIdNumber(fr) && frShiny(wildData.personality, wildData.otId);
    if (shiny) b->ball = bestBall(b, fr, true);
    bool stay = bt.once || shiny || (bt.ghost && !unseen);
    /* With the scope, the only ghost battle left is Pokémon Tower's Marowak: it dodges every ball, so it's fought. */
    /* Not one the fleet has already, before the Hall of Fame (it comes by trade after), unless the plan wants it (the team) */
    int national = frNational(fr, foeSpecies);
    bool fleetHas = !frFlag(fr, 0x82C) && !dexWanted(dexNow(fr), national); /* (before the Hall of Fame, none the plan doesn't
                                       want: it wants only what helps the team, see storyCatch; nothing for the Pokédex) */
    /* In Victory Road before the Plateau's been reached, none but a shiny is caught: weakening Onix and Geodude wore the lead
       down till it walked back to Viridian to heal, which sets the boulders back, and again (FireRed, from run 2's team, with
       Potions); they're a walk from the Plateau after (see boulderPuzzle) */
    FRState at;
    bool walled = !bt.trainer && !shiny && !frFlag(fr, 0x82C) && !frFlag(fr, 0x899) && (frState(fr, &at), !strncmp(frMapLabel(fr, at.mapGroup, at.mapNum), "VictoryRoad_", 12));
    bool aside = !shiny && catchAside(b, fr, national); /* (its tries had: set aside a while, see catchTry) */
    bool wanted = !walled && (b->mission == BOT_CATCH || b->mission == BOT_PLAY) && !bt.trainer && !bt.ghost && foeSpecies && foe->hp &&
                  (((!dexHave(fr, national) || dexWanted(dexNow(fr), national)) && !fleetHas) || shiny) && ballsHeld(b, fr) &&
                  (b->throws < 8 || bt.once || shiny) && !aside; /* (one caught before, wanted again: an in-game trade's bait, see dex.c) */
    /* Mewtwo: the Master Ball, kept for it, on the first turn. 3 in 255 at full HP, it outspeeds and outhits the team, and
       Recovers; weakening it is the fight that knocks it out (one Hydro Pump's critical hit did, from full HP). */
    int master = frItemId(fr, "MASTER BALL");
    if (b->mission == BOT_PLAY && bt.once && national == 150 && !dexHave(fr, 150) && foe->hp && frItemCount(fr, master)) {
        b->ball = master, b->throwing = true, b->activity = BOT_CATCHING;
        snprintf(b->goal, sizeof b->goal, "Catch %s: the Master Ball", foe->name);
        because(b, "The one sure catch, kept for it: 3 in 255 at full HP, and it hits harder than the team");
        if (bt.phase == FR_CHOOSE_ACTION) return b->throws += bt.actionCursor == 1, pickInGrid(b, bt.actionCursor, 1, "BAG");
        return press(b, FR_B, 4, 8, "B");
    }
    if (unseen && !bt.trainer) { /* run: it can't be beaten without the Silph Scope */
        snprintf(b->goal, sizeof b->goal, "Run from the ghost");
        because(b, "Without the Silph Scope it can't be hit or caught");
        if (bt.phase == FR_CHOOSE_ACTION) return b->running = bt.actionCursor == 3, pickInGrid(b, bt.actionCursor, 3, "RUN");
        if (bt.phase == FR_CHOOSE_MOVE) return press(b, FR_B, 4, 8, "B");
        return press(b, FR_B, 4, 8, "B");
    }
    /* Helpless (it can't even weaken one: run 4's Lv 7 Magikarp, in training, led into Rock Tunnel's hunt, threw balls at full HP
       and fainted, sharing no EXP): someone else out first (below, as for one outmatched), then the catch */
    bool helpless = wanted && !bt.once && !shiny && !b->switched && me->hp > 0 && foe->hp > 0 && bestScore * 8 < foe->hp;
    bool drained = false; /* a one-off's catch the team can't go on with, and no game kept to put back (a wipe would be put back: see decide) */
    if (wanted && bt.once && !shiny && b->mission == BOT_PLAY && !(reloadFor && reloadFor == national) && bt.phase == FR_CHOOSE_ACTION && me->hp > 0 && foe->hp > 0) {
        FRState rs; /* each turn: is anyone left to take another few of its hits? (see steadyMons) */
        frState(fr, &rs);
        if (steadyMons(fr, &rs, &bt, true) < 1) {
            drained = !noRun; /* (away, as from one with no balls left, and back after the Center) */
            if (drained) wanted = false;
        }
    }
    if (wanted && !helpless && (bt.once || me->hp * 100 >= me->maxHp * b->runAt)) { /* (hurt, in a once-only battle: straight to the balls) */
        /* Weaken it with the strongest move whose best roll (the average is 0.925 of that) still leaves it standing;
           throw once it's down to a third (the ball's odds climb as its HP drops), or if any hit might knock it out. */
        int weaken = -1, tick = foe->status & 0x98 ? foe->maxHp / 8 + 1 : 0; /* poisoned or burned, it loses an eighth a turn: kept above
                                       that (Nidoqueen's Poison Point poisoned Zapdos, and the poison took it from 11%, a ball unthrown) */
        double most[4];
        maxHit = true; /* by the most a hit does (a critical hit's only to choose among them: counting it alone, nothing was safe
                                       and Articuno was thrown at from 61%) */
        for (int i = 0; i < 4; i++) most[i] = b->moveScore[i] > 0 ? botExpectedDamage(fr, me, foe, i) : 0;
        maxHit = false;
        for (int crit = bt.once ? 2 : 1; crit >= 1 && weaken < 0; crit--) /* a one-off: one a critical hit (twice the most) can't knock
                                       out first, else any that won't (Hydro Pump's best was 131 of Mewtwo's 247, and its critical hit
                                       took the rest) */
            for (int i = 0; i < 4; i++)
                if (most[i] > 0 && most[i] * crit < foe->hp - tick && (weaken < 0 || most[i] > most[weaken])) weaken = i;
        /* One that only knows Teleport (Abra) leaves on its first turn: a ball goes before any move, so it's now or never. */
        bool flees = true;
        for (int i = 0; i < 4; i++)
            if (foe->moves[i] && strcmp(foe->moveNames[i], "TELEPORT")) flees = false;
        b->activity = BOT_CATCHING;
        /* A one-off (a legendary: 3 in 255 at full HP): down to an eighth, asleep or paralyzed, and only a lead about to faint
           throws early (Zapdos took 13 balls at 87%, thrown as soon as Electrode was hurt) */
        int hurtAt = bt.once ? 20 : b->runAt;
        bool ready = weaken < 0 || foe->hp * (bt.once && !tick ? 8 : 3) <= foe->maxHp; /* weakened as far as it goes */
        int calm = ready && !flees && me->hp * 100 >= me->maxHp * hurtAt ? statusMove(b, fr, me, foe, bestScore, true, false) : -1;
        if (calm >= 0) { /* asleep the ball's odds double, paralyzed half again */
            b->bestMove = calm;
            snprintf(b->goal, sizeof b->goal, "Catch %s: %s first", foe->name, me->moveNames[calm]);
            because(b, "A ball's odds are better on one that's asleep or can't move");
            if (bt.phase == FR_CHOOSE_MOVE && bt.turn != b->statusTurn) b->statusTurn = bt.turn, b->statusTries++;
        } else if (ready || flees || me->hp * 100 < me->maxHp * hurtAt) {
            b->throwing = true;
            if (shiny) because(b, "It's shiny (1 in 8,192): every ball it takes; it's at %d%% HP", foe->hp * 100 / (foe->maxHp ? foe->maxHp : 1));
            else because(b, "%s %s; it's at %d%% HP", foe->name, dexHave(fr, national) ? "is wanted again" : livingOn(fr) ? "isn't held" : "isn't in the Pokédex", foe->hp * 100 / (foe->maxHp ? foe->maxHp : 1));
            snprintf(b->goal, sizeof b->goal, "Catch %s: throw a Poké Ball", foe->name);
            if ((bt.once || shiny) && bt.phase == FR_CHOOSE_ACTION && bt.actionCursor == 1) { /* a try at a long catch (see catchTry):
                                       progress if it's weakened */
                FRSpecies sp;
                double odds = frSpeciesInfo(fr, foeSpecies, &sp) ? catchOdds(b, fr, b->ball, sp.catchRate, foe->hp, foe->maxHp, foe->status) : 0;
                catchTry(b, fr, national, odds, foe->hp * 2 <= foe->maxHp || foe->status & 0x67 || (reloadFor && reloadFor == national), !shiny && national != 143); /* (not
                                       Snorlax: it's in the road, so it's never set aside, as before: balls till they're out. With the game kept to put it back to, every ball counts:
                                       a team that can't weaken Zapdos without knocking it out throws its fifty at full HP, ten game minutes a try, and that read as a stall,
                                       two of them and the bird set aside for two hours: a rehearsal fleet's run 1) */
            }
            if (bt.phase == FR_CHOOSE_ACTION) return b->throws += bt.actionCursor == 1, pickInGrid(b, bt.actionCursor, 1, "BAG");
            if (bt.phase == FR_CHOOSE_MOVE) return press(b, FR_B, 4, 8, "B");
            return press(b, FR_B, 4, 8, "B");
        } else {
            b->bestMove = weaken;
            snprintf(b->goal, sizeof b->goal, "Catch %s: weaken it first", foe->name);
            because(b, "Balls work better at low HP: %s won't knock it out", me->moveNames[weaken]);
        }
    }
    /* On the way somewhere, a wild battle only costs HP and PP: run (catching a new one aside). Unless it's slower than
       the foe (then running can fail turn after turn, each one a free hit: two new games' Lv 5 starters went down to
       Route 1's Pidgey that way) and it'd win in two turns with HP to spare: then it's safer fought, and the EXP's free. */
    double taken = 0, hit = me->hp > 0 && foe->hp > 0 ? teamHit(fr, me->species, me->level, me->moves, foe, &taken) : 0;
    bool fight = me->speed < foe->speed && hit > 0 && ceil(foe->hp / hit) <= 2 && me->hp > taken * 3;
    bool spent = bt.once && foeSpecies && !dexHave(fr, national) && (!ballsHeld(b, fr) || aside || drained); /* a one-off out of balls (or set aside
                                       after its tries, see catchTry): away, and back with
                                       more (run 6 fought on, and knocked out Zapdos at 11%) */
    if (spent && reloadFor && reloadFor == national && b->mission == BOT_PLAY && foe->hp > 0 && bt.phase == FR_CHOOSE_ACTION) { /* (at the menu: the last ball's
                                       throw is over, and it broke free; the prompt for the next one out is the block above) */
        b->retreat = true; /* (the balls thrown are put back too: only a catch costs any) */
        snprintf(b->goal, sizeof b->goal, "Put the catch back: %s", ballsHeld(b, fr) ? "tried long enough" : "out of balls");
        because(b, "Not caught: the game before the battle, the balls and all, and another try a moment later");
        return press(b, 0, 0, 1, "-");
    }
    /* After the Hall of Fame the one put first can be one raised for the Pokédex, far under the wild ones where the story goes:
       slower and outmatched, running fails turn after turn, each a free hit. Someone who'd win quickly comes in first (once a
       battle), and runs or fights from there. Run 4's Lv 23 Slugma, on Six Island's Water Path and in Ruin Valley (Lv 40s),
       fainted and walked back to the Center again and again, and never got to Ruin Valley's door to Cut it open. */
    if (!bt.trainer && !wanted && !stay && b->passing && !b->switched && b->switchTo < 0 && frFlag(fr, 0x82C) && bt.phase == FR_CHOOSE_ACTION &&
        me->hp > 0 && foe->hp > 0 && me->speed < foe->speed && bestScore * 3 < foe->hp && !penned) {
        FRState s;
        frState(fr, &s);
        b->switchTo = bench(fr, &s, &bt, false, b->cap, 0);
        b->switched = b->switchTo >= 0;
        if (b->switchTo >= 0) b->switchSpecies = s.party[b->switchTo].speciesId, b->switchLevel = s.party[b->switchTo].level;
    }
    /* Poisoned or burned: each turn's end takes an eighth (badly poisoned, n sixteenths and climbing: its counter, if the status
       carries it), whatever else happens that turn (see ticking, below). In the wild, slower and low with healing in the bag:
       it's fought as a trainer's one is (the plan, its items) rather than run from, as each failed try costs a hit and a tick;
       held there with no running (see noRun), the same however quick it is, and the heal comes before the trapped block below
       (it returned first, so a poisoned one held by a Wobbuffet's Shadow Tag, a Dugtrio's Arena Trap or a Mean Look was never
       healed, and fainting of it as the last one standing is a blackout). */
    int tickHp = 0;
    if (me->status & 0x98) {
        int n = (int)(me->status >> 8 & 15) + 1;
        tickHp = me->maxHp / 8;
        if (me->status & 0x80 && me->maxHp * n / 16 > tickHp) tickHp = me->maxHp * n / 16;
        if (tickHp < 1) tickHp = 1;
    }
    FRMon theirParty[6];
    int theirLeft = 0;
    for (int i = 0, n = bt.trainer && tickHp ? frEnemyParty(fr, theirParty) : 0; i < n; i++) theirLeft += theirParty[i].speciesId && theirParty[i].hp > 0;
    bool lastFoe = !bt.trainer || theirLeft <= 1; /* (knocking it out ends the battle: no turn's end after) */
    bool tickRisk = !bt.trainer && !wanted && tickHp && me->hp > 0 && me->hp <= tickHp * 2 && (me->speed < foe->speed || noRun) && healsHeld(fr) > 0;
    if (!bt.trainer && !wanted && (!stay || spent) && (b->passing || spent) && (!fight || spent) && !noRun && me->hp > 0 && foe->hp > 0 &&
        !tickRisk && (b->switchTo < 0 || spent || !frFlag(fr, 0x82C))) { /* (not with that one on the way in) (a
                                       one-off is stayed in, but not out of balls: run 5 threw its last at Moltres and Surf knocked it out) (a
                                       one-off out of balls: away even when it'd go down in two, or it does: Articuno did) */
        snprintf(b->goal, sizeof b->goal, "Run from %s", foe->name);
        because(b, drained ? "No one left takes its hits for long, and a blackout is the game over: away, and back with the team healed" : spent && aside ? "Tried long enough: back in a while" : spent ? "Out of balls: back with more" : "On the way somewhere: wild battles just cost HP and PP");
        if (bt.phase == FR_CHOOSE_ACTION) return b->running = bt.actionCursor == 3, pickInGrid(b, bt.actionCursor, 3, "RUN");
        if (bt.phase == FR_CHOOSE_MOVE) return press(b, FR_B, 4, 8, "B");
    }
    /* A trainer battle, one each, once a turn: fight on, switch (once per one of theirs), a healing item on the one out,
       or a Revive on one that's fainted, whichever the plan from here (team.h) comes out best with; an item has to be
       worth a third of a Pokémon's HP more than fighting on. The healing item: the smallest that makes up what's missing
       (else the strongest held), a Full Restore if it's asleep or frozen; tried once it's under 60% HP, can't act, or their
       next hit could knock it out (run 2's Alakazam, at 60%, took Dragonite's with four Max Potions in the bag).
       Agatha's Gengar put a Lv 84 Charizard to sleep and wore it down (a Full Restore wakes it); four Potions on Kadabra
       against Mr. Mime only gave Mr. Mime free turns. healItem: the item, while it's on its way (the bag and the party
       screen below use it); switchTo: who's coming in. */
    /* Trapped (no running: see penned) with nothing that hurts it safely in 8 turns, or nothing at all to hit with. Run 3's Lv 18
       Butterfree, in training in Cerulean Cave with no balls in the bag, met wild Wobbuffets (Shadow Tag; Counter, Mirror Coat and
       Destiny Bond its only damage), Stun Spored them (which kept poison off), Tackled till Tackle's PP was gone, and passed the
       turns with String Shot, PoisonPowder and Stun Spore till Wobbuffet's own PP ran out and its Struggle ended it: 10 game
       minutes and more a battle, two stalls. This block, balls only and only after four failed RUNs, never came into it. Out, in
       order: poison or Leech Seed on it (it wears itself down, nothing comes back, and the turns after pass with a safe hit or
       what doesn't hit it: no balls spent then); balls (a catch it doesn't want, as it's the only way out); a switch to whoever
       finishes it if one's allowed (below, as for one outmatched); and, held there for good with none of those, one far under
       it hits anyway while someone else standing has a safe way to finish it: what comes back falls on it alone. One that can
       hurt it gets balls only when it's held there for good, not by a Wrap's few turns. With none of that either, and nothing
       safe that hurts it, what doesn't hit it passes the turns (see passMove) till its PP's spent and it's hit; with nothing of
       the kind, the hit that could send back least, though the last one standing uses a Revive on one fainted, or a healing item
       while it's hurt, first (it fell through to FIGHT with the first move it had, often a hit Counter or Mirror Coat sent back
       doubled past its HP: one after another could go down, and a trapper that outlasts the party is a blackout). */
    bool boxed = !bt.trainer && noRun && (!wanted || helpless || (!bt.once && me->hp * 100 < me->maxHp * b->runAt)) && me->hp > 0 && foe->hp > 0 &&
                 bestScore * 8 < foe->hp && (danger <= 0 || lasting) && !tickRisk; /* (the guard as the catch code's own, above: a wanted
                                       one it can't weaken, or with the one out low, isn't being caught there either) (poisoned or burned
                                       and low, with healing in the bag: that first, see tickRisk) */
    /* Waiting it out there: its PP running down is getting somewhere (a Wobbuffet's 70 PP take about 11 game minutes of turns,
       past the 10 a stall gets: run 3's Jumpluff, Splash after Splash till its Struggle, stalled twice) */
    static _Thread_local struct { const Bot *b; int pp; } drain;
    int foePP = 0;
    for (int k = 0; k < 4; k++) foePP += foe->moves[k] ? foe->pp[k] : 0;
    if (boxed && reflect && drain.b == b && foePP < drain.pp) b->progressAt = frFrames(fr);
    drain.b = b, drain.pp = foePP;
    int way = -1, pass = boxed && bestScore <= 0 ? passMove(b, fr, me) : -1; /* (a move that's the way out, and why; what passes the
                                       turn, nothing hitting it) */
    const char *wayWhy = "";
    bool dot = false;
    if (boxed && !wanted && danger <= 0 && (way = statusMove(b, fr, me, foe, 0, false, true)) >= 0)
        dot = true, wayWhy = "it loses some every turn now, and nothing comes back";
    bool wearing = boxed && danger <= 0 && (foe->status & 0x98 || frBattlerSeeded(fr, 1)); /* (poisoned, burned or seeded) */
    if (boxed && way < 0 && !wearing && ballsHeld(b, fr) && b->throws < 30) {
        b->throwing = true, b->activity = BOT_CATCHING;
        snprintf(b->goal, sizeof b->goal, "Catch %s: no way out", foe->name);
        because(b, "Trapped, and nothing hits it safely: a ball ends it");
        if (bt.phase == FR_CHOOSE_ACTION) return b->throws += bt.actionCursor == 1, pickInGrid(b, bt.actionCursor, 1, "BAG");
        return press(b, FR_B, 4, 8, "B");
    }
    if (wearing && way < 0 && pass >= 0) way = pass, wayWhy = "it's wearing down: the turns pass with what doesn't hit it";
    if (boxed && way < 0 && !wearing && !wanted && lasting && me->level + 10 <= foe->level) {
        FRState s;
        frState(fr, &s);
        bool finisher = false;
        for (int i = 0; i < s.partyCount && !finisher; i++) {
            FRBattler c;
            if (i == bt.partySlot || !s.party[i].speciesId || s.party[i].hp <= 0 || eggIn(fr, i)) continue;
            teamBattler(fr, &s.party[i], &c);
            for (int k = 0; k < 4; k++) finisher |= !unsafeHit(fr, &c, foe, k, reflect) && botExpectedDamage(fr, &c, foe, k) > 0;
        }
        for (int i = 0; i < 4 && finisher; i++)
            if (raw[i] > 0 && (way < 0 || raw[i] > raw[way])) way = i, wayWhy = "with no balls, what comes back falls on this one alone, and someone else can finish it";
    }
    if (boxed && way < 0 && reflect && bestScore <= 0) { /* nothing safe hurts it, and none of the above (see the block's comment) */
        if (pass >= 0) way = pass, wayWhy = "what doesn't hit it sends nothing back, and its PP runs down";
        double least = 0;
        maxHit = true;
        for (int i = 0; i < 4 && pass < 0; i++) { /* (the least a hit could do: the least to come back doubled, or to knock out one
                                       that's bonded; never Selfdestruct) */
            double most = raw[i] > 0 && !botExplodes(fr, me->moves[i]) ? botExpectedDamage(fr, me, foe, i) : 0;
            if (most > 0 && (way < 0 || most < least)) least = most, way = i, wayWhy = "nothing else to do but hit it: the hit that could send back least";
        }
        maxHit = false;
        if (pass < 0 && way >= 0) { /* the last one standing: a Revive on one fainted, else a healing item while it's hurt, first */
            FRState s;
            frState(fr, &s);
            int fallen = -1, up = 0, item = 0, revive = frItemId(fr, "MAX REVIVE");
            for (int i = 0; i < s.partyCount; i++)
                if (i != bt.partySlot && s.party[i].speciesId && !eggIn(fr, i)) {
                    if (s.party[i].hp > 0) up++;
                    else if (fallen < 0) fallen = i;
                }
            if (!frItemCount(fr, revive)) revive = frItemId(fr, "REVIVE");
            if (!up && fallen >= 0 && frItemCount(fr, revive)) item = revive;
            for (int k = HEAL_KINDS - 1; k >= 0 && !up && item != revive && me->hp < me->maxHp; k--) { /* (the smallest that makes up
                                       what's missing, else the strongest) */
                int heal = frItemId(fr, HEALS[k]);
                if (frItemCount(fr, heal) && (!item || HEALS_HP[k] >= me->maxHp - me->hp)) item = heal;
            }
            uint32_t key = (uint32_t)(bt.turn << 16 ^ bt.foeSlot << 8 ^ bt.partySlot) | 1u << 31;
            b->healItem = b->healSpecies = 0;
            if (item && !(b->itemKey == key && b->itemTries >= 2)) { /* (back on the same turn twice: it didn't take, as in the plan's) */
                char name[16];
                frItemName(fr, item, name);
                b->healItem = item, b->planKey = key, b->throwing = false;
                if (item == revive) b->healSpecies = s.party[fallen].speciesId, b->healLevel = s.party[fallen].level;
                snprintf(b->goal, sizeof b->goal, "Use a %s on %s", name, item == revive ? s.party[fallen].species : me->name);
                because(b, "Trapped, the last one standing, and any hit could come back to knock it out");
                if (bt.phase == FR_CHOOSE_ACTION) return pickInGrid(b, bt.actionCursor, 1, "BAG");
                return press(b, FR_B, 4, 8, "B");
            }
        }
    }
    if (way >= 0) {
        b->bestMove = way;
        snprintf(b->goal, sizeof b->goal, "No way out from %s: %s", foe->name, me->moveNames[way]);
        because(b, "Trapped: %s", wayWhy);
        if (bt.phase == FR_CHOOSE_ACTION) return pickInGrid(b, bt.actionCursor, 0, "FIGHT");
        if (bt.phase != FR_CHOOSE_MOVE) return press(b, FR_B, 4, 8, "B");
        if (dot && bt.turn != b->statusTurn) b->statusTurn = bt.turn, b->statusTries++;
        if (bt.moveCursor == way) b->moveTried = way;
        return pickMove(b, bt.moveCursor, way, me->moves, me->moveNames[way]);
    }
    if (bt.foeSlot + 1 != b->foeSeen) b->foeSeen = bt.foeSlot + 1, b->switched = b->switched && !bt.trainer, b->foeHeals = 0, b->reswitched = false;
    /* A wild one there's no running from and that isn't to be caught (Pokémon Tower's Marowak) is fought as a trainer's is:
       the plan's switches and items (run 6's Vaporeon fainted to it with ten Potions and a Hyper Potion in the bag). */
    bool fights = bt.trainer || (stay && !wanted && !bt.doubles) || tickRisk;
    /* A stalemate: two healing items on the one out against this one of theirs and it's no lower than at the first (Recover, a
       Super Potion: run 6's Paras, Super Potion after Super Potion while Misty's Starmie healed), or the one out can't take it
       down in 8 turns (its accuracy cut by SmokeScreen: run 6's Paras scratched at a Horsea for 30 turns). No more items for
       the one out, and a second switch against it if the plan has someone better. */
    bool stalled = fights && me->hp > 0 && foe->hp > 0 &&
                   ((b->foeHeals >= 2 && foe->hp * 1000 >= b->foeHealHp * foe->maxHp) || bestScore * 8 < foe->hp);
    /* Boosted against: theirs has raised what stands against the one out's best hit two stages or more (Calm Mind, Amnesia,
       Harden; Double Team), so its hits only shrink from here: a second switch too, if the plan (which sees the stages, and
       the boosts to come) has someone its boosts don't touch. Sabrina's Alakazam Calm Minded and Recovered against Alakazam's
       resisted Psychic (51, 34, 25, 19, 16 a hit) and swept the rest (1 timing of 24). */
    int guard = b->moveScore[b->bestMove] > 0 && me->moveType[b->bestMove] < 9 ? 2 : 5; /* (FRBattler.stages: Defense, Special Defense) */
    bool boosted = fights && me->hp > 0 && foe->hp > 0 && bestScore > 0 && (foe->stages[guard] >= 8 || foe->stages[7] >= 8);
    if ((stalled || boosted) && b->switched && !b->reswitched) b->switched = false, b->reswitched = true;
    /* Knocking it out now, for sure (the strongest hit's least roll takes the rest), before it can knock this one out (it's
       slower with no quick move that would, or this one lives through its hardest hit): no switch, no item, the hit. Run 2's
       Poliwrath, Surf for the last 64 of the Champion's Arcanine, was switched out for Alakazam, and ExtremeSpeed finished it. */
    bool finishing = false;
    uint32_t mine0 = frBattlerStatus(fr, 0);
    /* Poisoned or burned and low (two ticks of it, see tickHp): a poisoned Charmeleon, walking Route 3 to a Center with Mankey
       down, met its Bug Catchers one after another, Embered each in one hit with no item, and fainted of the poison at a turn's
       end: a blackout. Knocking one out first is still the move unless the tick would take the rest with more of theirs to
       come (the last one's knock-out ends the battle); otherwise healing comes before fighting on, unless the plan has someone
       better to switch to. */
    bool ticking = fights && tickHp && me->hp > 0 && me->hp <= tickHp * 2;
    if (fights && me->hp > 0 && foe->hp > 0 && bestScore > 0 && (mine0 & 7) <= 1 && !(mine0 & 0x20) && !(me->status2 & 7)) { /* (not asleep,
                                                                                                    frozen or confused: it acts) */
        double (^stage)(int) = ^double(int st) { return st >= 6 ? (2 + st - 6) / 2.0 : 2.0 / (2 + 6 - st); };
        double mine = me->speed * stage(me->stages[3]) * (mine0 & 0x40 ? 0.25 : 1);
        double theirs = foe->speed * stage(foe->stages[3]) * (frBattlerStatus(fr, 1) & 0x40 ? 0.25 : 1);
        bool quick = false; /* (a move that goes first: ExtremeSpeed, Quick Attack) */
        for (int k = 0; k < 4; k++) {
            FRMove mv;
            quick |= foe->moves[k] && frMoveInfo(fr, foe->moves[k], &mv) && mv.priority > 0 && botExpectedDamage(fr, foe, me, k) * 1.25 >= me->hp;
        }
        finishing = bestScore / 0.925 * 0.85 >= foe->hp && ((mine > theirs && !quick) || me->hp > danger) && !(me->hp <= tickHp && !lastFoe);
    }
    uint32_t turn = (uint32_t)(bt.turn << 16 ^ bt.foeSlot << 8 ^ bt.partySlot) | 1u << 31;
    if (fights && !bt.doubles && bt.phase == FR_CHOOSE_ACTION && me->hp > 0 && foe->hp > 0 && turn != b->planKey) {
        FRState s;
        TeamPlan plan;
        frState(fr, &s);
        b->planKey = turn, b->healItem = b->healSpecies = 0, b->switchTo = -1;
        if (finishing) because(b, "%s knocks %s out first: no switch, no item", me->name, foe->name);
        else {
        planFromHere(b, fr, &s, &bt, bt.partySlot, bt.foeSlot, TEAM_STAY, -1, 0, &plan);
        double best = plan.score, cost = 0.33;
        /* Winning anyway, an item's only worth it to keep one of ours from going down: the HP it'd add, a Center gives back
           for nothing after (one used a Potion in a won fight, then went to the Center). In the League too, while the win's
           comfortable (every answer keeps a quarter of its HP): the bag between rooms gives it back with no free hit (Revives
           mid-fight in won battles let the Champion's next hit land for nothing); a close one, items as the plan has them, and
           one out asleep or frozen loses the turn anyway (run 5's Mr. Mime, asleep: a Revive for Lapras then cost nothing). */
        int faints = plan.fainted;
        uint32_t status = frBattlerStatus(fr, 0);
        bool ailing = (status & 7) > 1 || status & 0x20; /* (asleep or frozen: Jynx's Ice Punch took a sleeping Charizard's last 129) */
        bool thrifty = best >= 100 && (strncmp(frMapLabel(fr, s.mapGroup, s.mapNum), "PokemonLeague_", 14) || (plan.margin >= TEAM_SPARE && !ailing));
        int lead = b->switched || penned ? -1 : planFromHere(b, fr, &s, &bt, bt.partySlot, bt.foeSlot, TEAM_SWITCH, -1, 0, &plan); /* (held
                                       there, the game refuses the switch every turn, and the heal waited on it) */
        if (lead >= 0 && lead != bt.partySlot && s.party[lead].hp > 0 && plan.score > best) best = plan.score, b->switchTo = lead;
        int heal = 0, restores = 0;
        for (int k = HEAL_KINDS - 1; k >= 0 && (me->hp * 10 < me->maxHp * 6 || ailing || (danger >= me->hp && me->hp * 10 < me->maxHp * 9)); k--) {
            int item = frItemId(fr, HEALS[k]);
            if (!frItemCount(fr, item) || (ailing && k != RESTORE_KIND)) continue;
            if (!heal || HEALS_HP[k] >= me->maxHp - me->hp) heal = item, restores = HEALS_HP[k];
        }
        if (heal && (!stalled || (ticking && penned))) { /* (losing either way, the plan's no guide: heal while it's low, if their next hit
                                       doesn't take it all back) (no switching from a stalemate where it's held, and the tick won't wait) */
            bool losing = best < 100, low = me->hp * 2 < me->maxHp || (danger >= me->hp && me->hp * 4 <= me->maxHp * 3);
            int back = restores < me->maxHp - me->hp ? restores : me->maxHp - me->hp;
            planFromHere(b, fr, &s, &bt, bt.partySlot, bt.foeSlot, TEAM_STAY, -1, restores, &plan);
            if ((plan.score - cost > best && (!thrifty || plan.fainted < faints)) || (losing && (ailing || (low && back * 1.25 > danger))) ||
                (ticking && b->switchTo < 0)) /* (the plan doesn't count the tick: see ticking) */
                best = fmax(best, plan.score - cost), b->healItem = heal, b->switchTo = -1;
        }
        int revive = frItemId(fr, "MAX REVIVE");
        if (!frItemCount(fr, revive)) revive = frItemId(fr, "REVIVE");
        for (int i = 0; i < s.partyCount && frItemCount(fr, revive) && !thrifty; i++) {
            if (!s.party[i].speciesId || s.party[i].hp > 0) continue;
            planFromHere(b, fr, &s, &bt, bt.partySlot, bt.foeSlot, TEAM_STAY, i, 0, &plan);
            if (plan.score - cost > best) best = plan.score - cost, b->healItem = revive, b->healSpecies = s.party[i].speciesId, b->healLevel = s.party[i].level, b->switchTo = -1;
        }
        }
        b->switched |= b->switchTo >= 0;
        if (b->switchTo >= 0) b->switchSpecies = s.party[b->switchTo].speciesId, b->switchLevel = s.party[b->switchTo].level;
        if (b->healItem && !b->healSpecies) /* (counted for the stalemate above) */
            b->foeHealHp = b->foeHeals ? b->foeHealHp : foe->hp * 1000 / (foe->maxHp ? foe->maxHp : 1), b->foeHeals++;
    }
    if (fights && !bt.doubles && bt.phase == FR_CHOOSE_ACTION && b->healItem && b->itemKey == turn && b->itemTries >= 2)
        b->healItem = b->healSpecies = 0; /* back on the same turn twice: it didn't take, so the fight (four League exam runs
                                             picked a Max Potion for a Magneton at full HP and went round the bag for good) */
    if (fights && !bt.doubles && bt.phase == FR_CHOOSE_ACTION && b->healItem) {
        char name[16];
        FRState s;
        frState(fr, &s);
        frItemName(fr, b->healItem, name);
        int on = bt.partySlot;
        for (int i = 0; i < s.partyCount && b->healSpecies; i++)
            if (s.party[i].speciesId == b->healSpecies && s.party[i].level == b->healLevel && !s.party[i].hp) on = i;
        b->throwing = false;
        snprintf(b->goal, sizeof b->goal, "Use a %s on %s", name, on >= 0 && on < s.partyCount ? s.party[on].species : me->name);
        because(b, "The plan from here comes out better for it");
        return pickInGrid(b, bt.actionCursor, 1, "BAG");
    }
    /* In the wild, outmatched (one in training, or a bad matchup): bring in someone who'd win quickly; they share the EXP.
       Out of its depth means it can't knock the foe out in 3 turns, or it'd go down first (the foe's hits, on average, till
       its own last: one down gets nothing, and walks back to heal). Once per battle. */
    double toKnockOut = bestScore > 0 ? ceil(foe->hp / bestScore) : 99, hitsTaken = me->speed > foe->speed ? toKnockOut - 1 : toKnockOut;
    bool outmatched = bestScore * 3 < foe->hp || danger / 1.25 * 1.1 * hitsTaken >= me->hp;
    if ((!wanted || helpless) && !bt.trainer && bt.phase == FR_CHOOSE_ACTION && !b->switched && me->hp > 0 && foe->hp > 0 && outmatched && !penned) {
        FRState s;
        frState(fr, &s);
        b->switchTo = bench(fr, &s, &bt, !attackPP, b->cap, stay ? ceil(foe->hp / fmax(bestScore, 0.1)) : 0); /* nothing to hit with (a
                                       Metapod being raised): whoever's best */
        b->switched = b->switchTo >= 0;
        if (b->switchTo >= 0) b->switchSpecies = s.party[b->switchTo].speciesId, b->switchLevel = s.party[b->switchTo].level;
    }
    if (b->switchTo == bt.partySlot) b->switchTo = -1, b->switchTries = 0; /* it's out */
    if (b->switchTo >= 0 && b->switchTries && bt.phase == FR_CHOOSE_ACTION) b->switchTo = -1, b->switchTries = 0; /* back here: it wouldn't go */
    if (b->switchTo >= 0) {
        FRState s;
        frState(fr, &s);
        snprintf(b->goal, sizeof b->goal, "Switch to %s", s.party[b->switchTo].species);
        if (bt.trainer) because(b, "The plan has %s answer it", s.party[b->switchTo].species);
        else because(b, "%s is outmatched by %s; they share the EXP", me->name, foe->name);
        if (bt.phase == FR_CHOOSE_ACTION) return pickInGrid(b, bt.actionCursor, 2, "POKéMON");
        return press(b, FR_B, 4, 8, "B");
    }
    if (!bt.trainer && !stay && !noRun && me->maxHp && me->hp > 0 && (me->hp * 100 < me->maxHp * b->runAt || (me->species && !attackPP))) { /* hurt, or nothing left to hit
                                                                                                                with, in a wild fight: get
                                                                                                                out (RUN is bottom right) */
        snprintf(b->goal, sizeof b->goal, attackPP ? "Run away: %s is hurt" : "Run away: %s is out of PP", me->name);
        if (bt.phase == FR_CHOOSE_ACTION) return b->running = bt.actionCursor == 3, pickInGrid(b, bt.actionCursor, 3, "RUN");
        if (bt.phase == FR_CHOOSE_MOVE) return press(b, FR_B, 4, 8, "B");
    }
    if (bt.phase == FR_CHOOSE_ACTION) return pickInGrid(b, bt.actionCursor, 0, "FIGHT");
    if (bt.phase == FR_CHOOSE_MOVE) {
        if (hinder >= 0 && b->bestMove == bestPick && !wanted) { /* fighting on: a status move first, if one's worth the turn (not
                                       on one being caught: Leech Seed drained Zapdos from 3%) */
            b->bestMove = hinder;
            because(b, "%s first: the fight will go on, and it turns it", me->moveNames[hinder]);
            if (bt.turn != b->statusTurn) b->statusTurn = bt.turn, b->statusTries++;
        }
        if (bt.moveCursor == b->bestMove) b->moveTried = b->bestMove;
        return pickMove(b, bt.moveCursor, b->bestMove, me->moves, me->moveNames[b->bestMove]);
    }
    return press(b, FR_B, 4, 8, "B");
}

static int pickInGrid(Bot *b, int cursor, int target, const char *what) {
    if (cursor == target) return press(b, FR_A, 4, 12, what);
    uint32_t key = cursor / 2 != target / 2 ? (target / 2 > cursor / 2 ? FR_DOWN : FR_UP) : target % 2 > cursor % 2 ? FR_RIGHT : FR_LEFT;
    return press(b, key, 4, 8, key == FR_DOWN ? "down" : key == FR_UP ? "up" : key == FR_RIGHT ? "right" : "left");
}

/* A move in the 2 by 2 move menu, which has only the slots the Pokémon has moves for: DOWN from the top row goes only to a slot that's there (the game's
   HandleInputChooseMove: cursor ^ 2 below the number of moves), so with three moves, from the top right to the bottom left DOWN goes nowhere, and the bot
   pressed it for good: a Lv 5 Tyrogue (Tackle, Helping Hand, Brick Break) weakening a Krabby for the Pokédex, hours of stalls ("Catch KRABBY: weaken it
   first", run 1). Sideways first, to where DOWN goes. */
static int pickMove(Bot *b, int cursor, int target, const int moves[4], const char *what) {
    if (cursor == target || cursor < 0 || cursor > 3 || target < 0 || target > 3) return pickInGrid(b, cursor, target, what);
    if (cursor / 2 != target / 2 && !moves[cursor ^ 2] && moves[cursor ^ 1]) /* (the slot above or below it isn't there: the other column's) */
        return press(b, cursor % 2 ? FR_LEFT : FR_RIGHT, 4, 8, cursor % 2 ? "left" : "right");
    return pickInGrid(b, cursor, target, what);
}

/* The TM Case's row for a TM: the HMs held come first, then the TMs by number. */
static int tmRow(FR *fr, int item) {
    int first = tmFirst(fr), row = 0;
    for (int id = first; id < first + 58; id++)
        if (frBagSlot(fr, 3, id) >= 0 && (id >= first + 50 || id < item)) row++;
    return row;
}

/* Between its screens the sale presses nothing (a message printing, a pocket turning, the TM Case loading); but one that waits for a
   press, which no task says ("MOON STONE? Oh, no. I can't buy that." when a press landed on what the game won't buy), would be waited on
   for good: a B after three game seconds of it. */
static _Thread_local long sellBusySince, sellBusyAt;

/* Selling (sellNow: see the talk to the clerk): SELL, the bag's Items pocket, a valuable, all of them, YES; then the next,
   and B out of the bag once they're gone. Only a valuable gets a YES: a press landing on the list as it came back (a
   Potion picked) gets B, and nothing's pressed while the bag's between screens. The TMs last, from the TM Case (the Key Items
   pocket's, opened from the same bag): the first TM held, all of them, YES, till none's left. Picked six times with none
   sold, or 20 game minutes since it set off to sell, it's left two hours. */
static int sell(Bot *b, FR *fr, const FRShop *sh) {
    int item = 0, worth = valuables(fr, &item);
    if (worth < b->sellWorth) b->sellWorth = worth, b->sellTries = 0; /* one sold */
    if (b->sellNow && item && (b->sellTries >= 6 || frFrames(fr) - b->sellSince > 20 * 3600)) b->sellNow = false, b->sellAfter = frFrames(fr) + 120 * 3600;
    if (!b->sellNow) item = 0;
    if (!item) b->sellNow = false, b->sellSince = 0;
    char name[16];
    frItemName(fr, item, name);
    bool tm = item && isTM(fr, item), busy = sh->phase == FR_SHOP_SELLING || sh->phase == FR_SHOP_TM_BUSY;
    if (!busy) sellBusySince = 0;
    else {
        if (!sellBusySince || frFrames(fr) - sellBusyAt > 60) sellBusySince = frFrames(fr); /* (a wait of the last Mart's, left over: from now) */
        sellBusyAt = frFrames(fr);
        if (frFrames(fr) - sellBusySince > 180) return press(b, FR_B, 4, 12, "B");
    }
    if (item) snprintf(b->goal, sizeof b->goal, "Sell the %s", name);
    else snprintf(b->goal, sizeof b->goal, "Done selling: ₽%d", frMoney(fr));
    if (item) because(b, "No trainers left to pay out after the Hall of Fame: valuables are its money (₽%d of them)", worth);
    switch (sh->phase) {
    case FR_SHOP_MENU: /* BUY, SELL, SEE YA */
        if (!item) break;
        if (sh->row != 1) return press(b, sh->row < 1 ? FR_DOWN : FR_UP, 4, 8, sh->row < 1 ? "down" : "up");
        b->sellTries++;
        return press(b, FR_A, 4, 12, "SELL");
    case FR_SHOP_SELL: {
        static _Thread_local int tmCase;
        int pocket, index, want = tm ? 1 : 0, slot = -1;
        if (tm && !tmCase) tmCase = frItemId(fr, "TM CASE");
        if (item) slot = frBagSlot(fr, want, tm ? tmCase : item);
        if (slot < 0 || !frBagCursor(fr, &pocket, &index)) return press(b, FR_B, 4, 12, "B");
        if (pocket != want) return press(b, pocket < want ? FR_RIGHT : FR_LEFT, 4, 12, pocket < want ? "right" : "left"); /* (Items, then Key Items for the TM Case) */
        if (index == slot) b->sellTries++;
        return pickRow(b, index, slot, tm ? "TM CASE" : name);
    }
    case FR_SHOP_SELL_QUANTITY: /* all of them (right: ten more, up to the most) */
    case FR_SHOP_TM_QUANTITY:
        if (!item || !isValuable(fr, sh->item)) return press(b, FR_B, 4, 12, "B");
        return sh->quantity < sh->most ? press(b, FR_RIGHT, 4, 6, "right") : press(b, FR_A, 4, 12, "A");
    case FR_SHOP_SELL_YES_NO:
    case FR_SHOP_TM_YES_NO:
        if (!item || !isValuable(fr, sh->item)) return press(b, FR_B, 4, 12, "NO");
        return sh->row ? press(b, FR_UP, 4, 8, "up") : press(b, FR_A, 4, 12, "YES");
    case FR_SHOP_SOLD:
    case FR_SHOP_TM_SOLD: return press(b, FR_A, 4, 12, "A");
    case FR_SHOP_TM_LIST: { /* the HMs first ("I can't buy that"), the TMs after: the first one held, whatever the cursor started on */
        FRMenu mu;
        if (!tm || !frMenu(fr, &mu) || mu.menu != FR_MENU_TM_CASE) return tm ? press(b, 0, 0, 4, "wait") : press(b, FR_B, 4, 12, "B");
        int row = tmRow(fr, item);
        if (mu.cursor == row) b->sellTries++;
        return pickRow(b, mu.cursor, row, name);
    }
    }
    return press(b, 0, 0, 4, "wait");
}

/* The League's stock, from the Plateau's Mart before the Elite Four: inside there's no Mart and no Center till the Champion's
   beaten, and a loss is a new game. Every lost League went in with four Max Potions and two or three Revives, and ₽130,000
   to ₽250,000 unspent. A tier at a time, so money that's short goes on some of each: Revives, healing items (Hyper Potion
   and up: a Full Restore while the money's there for those still wanted, else a Max Potion), Full Heals. Run 3 went in with
   at most 10 Revives and 20 healing items, had none left for the Champion (Parasect fainted going in) and ₽160,000 unspent:
   while the money lasts, 30 and 15. */
enum { LEAGUE_TIERS = 8 };
static const struct { const char *item; int count; } LEAGUE_STOCK[LEAGUE_TIERS] = { /* (NULL: healing items) */
    {"REVIVE", 5}, {NULL, 12}, {"FULL HEAL", 3}, {NULL, 20}, {"REVIVE", 10}, {"REVIVE", 15}, {"FULL HEAL", 5}, {NULL, 30}}; /* (fifteen Revives before the last healing
                                       items and the Full Heals: rematchStocked asks for them, fifteen and twenty, and the money that fills the first tiers first had
                                       a run ₽50,000 down at the door one Revive short) */
static int leagueKeep(FR *fr) { return frFlag(fr, 0x82C) ? 10000 : 3000; } /* (after the Hall of Fame, balls for what's left) */
static int leagueHas(FR *fr, const char *item) {
    if (!item) return frItemCount(fr, frItemId(fr, "HYPER POTION")) + frItemCount(fr, frItemId(fr, "MAX POTION")) + frItemCount(fr, frItemId(fr, "FULL RESTORE"));
    if (!strcmp(item, "REVIVE")) return frItemCount(fr, frItemId(fr, "REVIVE")) + frItemCount(fr, frItemId(fr, "MAX REVIVE"));
    return frItemCount(fr, frItemId(fr, item));
}
/* The first tier that's short and the money buys one of: the item, and how many (want); 0 if none. */
static int leagueNeed(FR *fr, int *want) {
    for (int t = 0; t < LEAGUE_TIERS; t++) {
        int have = leagueHas(fr, LEAGUE_STOCK[t].item), item = frItemId(fr, LEAGUE_STOCK[t].item ? LEAGUE_STOCK[t].item : "FULL RESTORE");
        if (have >= LEAGUE_STOCK[t].count) continue;
        if (!LEAGUE_STOCK[t].item && frMoney(fr) - leagueKeep(fr) < frItemPrice(fr, item) * (LEAGUE_STOCK[t].count - have)) item = frItemId(fr, "MAX POTION");
        if (frMoney(fr) - leagueKeep(fr) < frItemPrice(fr, item) || !bagRoom(fr, item)) continue;
        *want = LEAGUE_STOCK[t].count - have;
        return item;
    }
    return 0;
}

/* The League again (Oak's National Dex scene, and the prize money if it's ever turned on: see moneyRematch) only with its stock in the
   bag, or the money for the Plateau's Mart to make it up (leagueNeed's trip). Inside, its doors shut behind and there's no Center or Mart
   till the Champion's down, so the bag is all the healing the five fights get, and leagueReady (each fight from a full heal, no bag,
   no carry-over) can't see them wear the team down one after another: the plan said Blastoise ended Lorelei at 93% and it ended her at
   36%. Run 3 went in with ten Potions (20 HP each) and two Revives, all six Lv 78-89 and "ready", and lost the Champion at ₽30,108 (a game
   with 120 of the 150, its Hall of Fame six times over). Replayed at Lv 77 from Lorelei's door, run 1's team won 1 of 8 with no Revives, 6 of 8
   with ten, 8 of 8 with eighteen; over three teams 13 of 24 were lost with none and none of 16 with sixteen or more. Replayed from the Plateau's
   Center, the whole chain: run 2's team won 3 of 6 with an empty bag, 3 of 6 with five Revives and five Max Potions, and 5 of 5 only with ten
   Revives and fifteen Max Potions. So: the top of LEAGUE_STOCK's Revives (fifteen, Max Revives counted) and twenty healing items of 200 HP and
   up (Hyper Potion, Max Potion, Full Restore: a Potion is 20), which the first clear goes in with at best. */
enum { REMATCH_REVIVES = 15, REMATCH_HEALS = 20 };
static bool rematchStocked(FR *fr) {
    int revives = leagueHas(fr, "REVIVE"), heals = leagueHas(fr, NULL);
    if (revives >= REMATCH_REVIVES && heals >= REMATCH_HEALS) return true;
    long cost = (long)(revives < REMATCH_REVIVES ? REMATCH_REVIVES - revives : 0) * frItemPrice(fr, frItemId(fr, "REVIVE")) +
                (long)(heals < REMATCH_HEALS ? REMATCH_HEALS - heals : 0) * frItemPrice(fr, frItemId(fr, "FULL RESTORE")) + /* (what the trip buys while the money's there) */
                (long)(3 - frItemCount(fr, frItemId(fr, "FULL HEAL")) > 0 ? 3 - frItemCount(fr, frItemId(fr, "FULL HEAL")) : 0) * frItemPrice(fr, frItemId(fr, "FULL HEAL"));
    return frMoney(fr) - leagueKeep(fr) >= cost; /* (the money for all that's short, not for one more item of it: the Plateau's trip buys its tiers in order, Revives
                                       to fifteen before the rest, and then it's this again at the door) */
}

/* At a Poké Mart's counter: BUY, balls (the cheapest kind on sale: Ultra only where nothing else is sold, or for a shiny; a legendary's
   stock is fifty Poké Balls' worth of whatever it is: see stockFor), as many as wanted, YES, and out again, by what's on screen. A press the game wasn't ready for (the list fades in) just gets
   made again. A says YES and reads on; B only leaves. Valuables are sold first, when they're to be (see sell). On a trip
   for the League's stock (leagueStock), that first. */
static int shop(Bot *b, FR *fr, const FRShop *sh) {
    b->activity = BOT_SHOP;
    if (b->leagueStock && (sh->phase == FR_SHOP_MENU || sh->phase == FR_SHOP_LIST)) b->leagueShopAt = frFrames(fr), b->leagueTalks = 0;
    int left = 0;
    if (b->sellNow && sh->buying && valuables(fr, &left) && left) /* a press landed on BUY as the menu came up (its A for the clerk's words, the frame the menu
                                       was made: more of them with text fast), and valuables are still to sell: out of it, B by B, to the SELL row (in
                                       the Buy screen's YES / NO "wait" below was for the bag's, and stood there till the 20 minutes were up) */
        return press(b, FR_B, 4, 12, "B");
    if (sh->phase >= FR_SHOP_SELL) return sell(b, fr, sh);
    if (b->sellNow && (sh->phase == FR_SHOP_MENU || sh->phase == FR_SHOP_NONE)) { /* (none left to sell: on to buying) */
        int pressed = sell(b, fr, sh); /* between the menu and the bag: A for the clerk's words, nothing while the screen changes */
        if (b->sellNow) return sh->phase == FR_SHOP_MENU ? pressed : frScreen(fr) == FR_SCREEN_FIELD ? press(b, FR_A, 4, 12, "A") : press(b, 0, 0, 4, "wait");
    }
    int balls = ballsHeld(b, fr), heals = healsHeld(fr), row = -1, item = 0, want = 0, keep = 0;
    if (b->buyItem && frHasItem(fr, b->buyItem)) b->buyItem = 0; /* (got it) */
    for (int i = 0; b->buyItem && i < sh->itemCount; i++) /* one thing asked for (a stone): just that */
        if (sh->items[i] == b->buyItem) row = i, item = b->buyItem, want = 1;
    for (int k = 2; k >= 0 && row < 0; k--) /* the cheapest kind on sale: Poké Balls are only Viridian's, Pewter's, Cerulean's and Vermilion's, the rest sell Great
                                       Balls (Ultra Balls too) and the Sevii Marts Ultra Balls: Ultra Balls cost more than the catches they save (see bestBall) */
        for (int i = 0; i < sh->itemCount; i++)
            if (sh->items[i] == b->balls[k] && bagRoom(fr, sh->items[i])) row = i, b->ball = b->balls[k];
    int ballsFor = b->shopFor > 5 ? b->shopFor : 5; /* never under five: a shiny can come any time (run 2, 8 badges, carried none) */
    if (row >= 0 && b->ball == b->balls[2] && (b->wantBalls || balls < 5) && ballsFor < 50)
        ballsFor = 50; /* (a trip to a Mart that sells Poké Balls, ₽200 each, is for fifty: the next one's a long way, and the money's ₽10,000 at most) */
    if (b->stockFor > 0 && row >= 0) { /* a one-off's stock: that many Poké Balls' worth (see ballsWorth) in the kind on sale (a Great Ball counts 1.5, an Ultra
                                       Ball 2.5), not the ten more of a plain trip */
        int per = b->ball == b->balls[2] ? 2 : b->ball == b->balls[1] ? 3 : 5; /* (halves of a Poké Ball) */
        int have = frItemCount(fr, b->balls[2]) * 2 + frItemCount(fr, b->balls[1]) * 3 + frItemCount(fr, b->balls[0]) * 5, lack = b->stockFor * 2 - have;
        ballsFor = balls + (lack > 0 ? (lack + per - 1) / per : 0);
        if (ballsFor < 5) ballsFor = 5;
    }
    bool cureShort = false; /* before the first badge, two Antidotes before more balls too (Weedle's poison) */
    for (int i = 0; i < sh->itemCount && !frFlag(fr, 0x820); i++)
        cureShort |= sh->items[i] == frItemId(fr, "ANTIDOTE") && frItemCount(fr, sh->items[i]) < 2 && frMoney(fr) - shopReserve(fr) >= frItemPrice(fr, sh->items[i]);
    int stock = 0, stockWant = 0;
    if (b->leagueStock && !item && (stock = leagueNeed(fr, &stockWant)))
        for (int i = 0; i < sh->itemCount; i++)
            if (sh->items[i] == stock) row = i, item = stock, want = stockWant, keep = leagueKeep(fr);
    if (item) {}
    else if (balls < ballsFor && row >= 0 && ((heals >= 3 && !cureShort) || !balls)) /* (healing items first when short: run 2's
                                       ¥3000 went on ten balls and a Potion, and Weedle's poison did the rest) */
        item = b->ball, want = ballsFor - balls, keep = shopReserve(fr); /* balls keep some back too, past the five always carried
                                       (see afford): run 2's stock-ups for legendaries after the Hall of Fame spent ₽37,000 down to
                                       ₽28, and a Safari Zone trip was out of reach for good */
    else { /* then healing items, the strongest sold that the money stretches to, keeping some back */
        row = -1, keep = shopReserve(fr);
        static const int POST[HEAL_KINDS] = {2, 3, 4, 1, 0}; /* after the Hall of Fame no money comes in, and a Hyper Potion is ₽6 an HP (a Full Restore ₽12, a Super Potion ₽14): the
                                       dearest only when there's nothing else (Four Island's Mart sells no Hyper Potion) */
        bool post = frFlag(fr, 0x82C) && !b->leagueStock;
        for (int j = 0; j < HEAL_KINDS && !item; j++) {
            int k = post ? POST[j] : HEAL_KINDS - 1 - j;
            for (int i = 0; i < sh->itemCount; i++)
                if (sh->items[i] == frItemId(fr, HEALS[k]) && bagRoom(fr, sh->items[i]) && frMoney(fr) - keep >= frItemPrice(fr, sh->items[i])) row = i, item = sh->items[i];
        }
        int target = frFlag(fr, 0x820) ? b->healFor : 4; /* (before the first badge four, and then Antidotes: the money's short) */
        if (post && item && frMoney(fr) < 80000 && target * frItemPrice(fr, item) > 8000) /* ten Full Restores were ₽30,000 of a run's ₽171,000 in one visit, every half hour (a
                                       rehearsal fleet's runs 2, 4 and 6 spent ₽70,000 to ₽83,000 of it on healing items in fourteen to twenty-three game hours, and ended at
                                       ₽8 to ₽558 with five to twelve species missing): a stock of ₽8,000's worth while the money's under ₽80,000, the Center's free. The
                                       stock, not a size for each purchase: shop() is asked again after every one, and a cap on what's wanted bought ten Max Potions, three
                                       at a time (₽49,000 of ₽60,000 at Six Island with the balls) */
            target = 8000 / frItemPrice(fr, item) > 3 ? 8000 / frItemPrice(fr, item) : 3; /* (3 is what a trip starts at: see healsHeld) */
        want = target - heals;
        int revives = frItemCount(fr, frItemId(fr, "REVIVE"));
        for (int i = 0; i < sh->itemCount && (!item || want <= 0) && revives < 3; i++) /* and a few Revives */
            if (sh->items[i] == frItemId(fr, "REVIVE") && bagRoom(fr, sh->items[i]) && frMoney(fr) - keep >= frItemPrice(fr, sh->items[i]))
                row = i, item = sh->items[i], want = 3 - revives;
        int antidotes = frItemCount(fr, frItemId(fr, "ANTIDOTE"));
        for (int i = 0; i < sh->itemCount && (!item || want <= 0) && antidotes < 2; i++) /* and two Antidotes (see fieldHeal) */
            if (sh->items[i] == frItemId(fr, "ANTIDOTE") && bagRoom(fr, sh->items[i]) && frMoney(fr) - keep >= frItemPrice(fr, sh->items[i]))
                row = i, item = sh->items[i], want = 2 - antidotes;
    }
    int price = item ? frItemPrice(fr, item) : 0, afford = price ? (frMoney(fr) - keep) / price : 0;
    if (price && item == b->ball && balls < 5 && afford < 5 - balls) /* the five always carried (a shiny can come any time): out of
                                       what's kept back, if need be */
        afford = 5 - balls < frMoney(fr) / price ? 5 - balls : frMoney(fr) / price;
    bool enough = !item || want <= 0 || !price || afford <= 0;
    if (enough) snprintf(b->goal, sizeof b->goal, "Done shopping: %d balls, %d healing items", balls, heals);
    else if (item == b->buyItem) {
        char name[16];
        frItemName(fr, item, name);
        snprintf(b->goal, sizeof b->goal, "Buy a %s", name);
    } else snprintf(b->goal, sizeof b->goal, "Buy %d %s", want, item == b->ball ? "balls" : "healing items");
    if (sh->phase == FR_SHOP_MENU && enough && !balls && b->wantBalls && !b->leagueStock) martBare.b = b, martBare.until = frFrames(fr) + 20 * 3600; /* (leaving ballless: see martBare) */
    if (sh->phase == FR_SHOP_MENU) return enough ? press(b, FR_B, 4, 12, "SEE YA") : sh->row > 0 ? press(b, FR_UP, 4, 8, "up") : press(b, FR_A, 4, 12, "BUY");
    if (sh->phase == FR_SHOP_LIST) {
        if (enough || row < 0) return press(b, FR_B, 4, 12, "B");
        if (sh->row != row) return press(b, sh->row < row ? FR_DOWN : FR_UP, 4, 8, sh->row < row ? "down" : "up");
        return press(b, FR_A, 4, 12, "A");
    }
    if (sh->phase == FR_SHOP_QUANTITY) {
        if (enough) return press(b, FR_B, 4, 12, "B");
        if (want > afford) want = afford;
        if (sh->quantity != want) return press(b, sh->quantity < want ? FR_UP : FR_DOWN, 4, 6, sh->quantity < want ? "up" : "down");
        return press(b, FR_A, 4, 12, "A");
    }
    return press(b, FR_A, 4, 12, "A");
}

/* Getting the gym's pick (b->pick) to lead the party: from the PC, storing someone first if the party's full, then the
   party screen's SWITCH. Each menu is read from memory and stepped through one press at a time. */
enum { TEAM_NONE, TEAM_FETCH, TEAM_LEAD, TEAM_PARTNER }; /* PARTNER: the strongest after the lead to slot 1 (doubles) */

/* A double battle sends out the first two: the strongest standing after the lead (by level) should be the second, not
   whoever was caught last. Its slot, or -1. */
static int partnerFor(const FRState *s) {
    int best = -1;
    for (int i = 1; i < s->partyCount; i++)
        if (s->party[i].speciesId && s->party[i].hp > 0 && (best < 0 || s->party[i].level > s->party[best].level)) best = i;
    return best;
}

static int pickRow(Bot *b, int cursor, int target, const char *what) {
    if (cursor == target) return press(b, FR_A, 4, 12, what);
    return press(b, cursor < target ? FR_DOWN : FR_UP, 4, 8, cursor < target ? "down" : "up");
}

static bool stillStored(FR *fr, const TeamPick *p) {
    static _Thread_local FRStored st[420]; /* (every box: run 4's Spearow was its 70th, past a 64 this once read, and its PC opened
                                              and shut for good) */
    int n = frStored(fr, st, 420);
    for (int i = 0; i < n; i++)
        if (st[i].box == p->box && st[i].slot == p->boxSlot && st[i].speciesId == p->species) return true;
    return false;
}

/* Holding Mail: the PC won't take it (the in-game trade's Jynx comes with Fab Mail, and run 5 tried to store it for good). */
static bool holdsMail(FR *fr, int slot) {
    FRMonData d;
    char name[16];
    if (!frPartyData(fr, slot, &d) || !d.item) return false;
    frItemName(fr, d.item, name);
    return strstr(name, "MAIL") != NULL;
}

static bool eggIn(FR *fr, int slot) { /* an egg in that party slot (FRState's party has it as what it'll hatch as, Lv 5) */
    FRMonData d;
    return frPartyData(fr, slot, &d) && d.egg;
}

/* Breeding's steps (see breedJob, below) */
enum { BREED_NONE, BREED_FETCH, BREED_STORE, BREED_DEPOSIT, BREED_EGG, BREED_RETRIEVE, BREED_WALK, BREED_REJECT };

static int organize(Bot *b, FR *fr, const FRState *s, const FRMenu *mu) {
    const TeamPick *p = b->swapping ? &b->fetch : b->raising ? &b->raise : b->opening ? &b->opener : &b->pick; /* (a fetch first: run 4
                                       took Spearow out for Farfetch'd's trade with a raise on, looked for the raise's, and closed the PC) */
    int members = 0; /* the party's count only catches up once the box screen closes */
    for (int i = 0; i < s->partyCount; i++) members += s->party[i].speciesId != 0;
    bool fetch = b->teamOp == TEAM_FETCH && p->partySlot < 0 && stillStored(fr, p), store = fetch && members == 6;
    int put = -1; /* a store on its own (b->breedStore: room at the Day Care for an egg, or the parent back): who, while it's there */
    for (int i = 0; b->breedStore && !fetch && i < s->partyCount; i++)
        if (s->party[i].speciesId && s->party[i].speciesId == b->storeSpecies && s->party[i].level == b->storeLevel && !holdsMail(fr, i)) put = i;
    bool deposit = put >= 0;
    int slot = -1; /* the pick's party slot, if it's in the party */
    for (int i = 0; i < s->partyCount && b->teamOp == TEAM_LEAD; i++) /* of two the same, the one nearest its level, not by its old slot
                                       (run 4's Fearows, 37 and 33, swapped places for hours: once swapped, slot 5 held the other) */
        if (s->party[i].speciesId == p->species && s->party[i].level >= p->level &&
            (slot < 0 || s->party[i].level < s->party[slot].level || (s->party[i].level == s->party[slot].level && i == p->partySlot))) slot = i;
    bool lead = b->teamOp == TEAM_LEAD && slot > 0;
    int partner = b->teamOp == TEAM_PARTNER ? partnerFor(s) : -1;
    bool pair = partner > 1 && s->party[partner].level > s->party[1].level; /* (a tie: it's as good where it is) */
    b->activity = BOT_TEAM;
    b->pcRound = true; /* (see botStep's loop watchdog) */
    if (store) snprintf(b->goal, sizeof b->goal, "Make room: store a Pokémon in the PC");
    else if (deposit) snprintf(b->goal, sizeof b->goal, "Make room: store %s in the PC", s->party[put].species);
    else if (fetch) snprintf(b->goal, sizeof b->goal, "Take %s out of the PC", p->name);
    else if (lead) snprintf(b->goal, sizeof b->goal, "Put %s first in the party", p->name);
    else if (pair) snprintf(b->goal, sizeof b->goal, "Put %s second, for a double battle", s->party[partner].species);
    else snprintf(b->goal, sizeof b->goal, "Close the menus");
    /* A watchdog for PC loops, whatever's behind them (two jobs putting one in and taking it out, a fetch that can't): the PC
       opened 4 times in 10 game minutes and it backs out, and every job that goes to it rests half an hour (three runs went
       round their PCs for hours, each loop a new cause). Last seen at any of its screens: a long while in the boxes and back
       to its menu is the same time at it. */
    if (mu->menu >= FR_MENU_CHOICE && mu->menu <= FR_MENU_BOX_EXIT) {
        if ((mu->menu == FR_MENU_CHOICE || mu->menu == FR_MENU_PC) && frFrames(fr) - b->pcSeenAt > 600) { /* (a new time at it) */
            b->pcOpens[b->pcOpenIx++ % 4] = frFrames(fr);
            long oldest = b->pcOpens[0];
            for (int i = 1; i < 4; i++) oldest = b->pcOpens[i] < oldest ? b->pcOpens[i] : oldest;
            if (b->pcOpenIx >= 4 && frFrames(fr) - oldest < 10 * 3600 && frFrames(fr) >= b->pcBlockUntil)
                b->pcBlockUntil = b->quietUntil = b->teachRetry = frFrames(fr) + 30 * 3600, b->pcLoops++;
        }
        b->pcSeenAt = frFrames(fr);
    }
    if (frFrames(fr) < b->pcBlockUntil && mu->menu >= FR_MENU_CHOICE && mu->menu <= FR_MENU_BOX_EXIT) {
        snprintf(b->goal, sizeof b->goal, "A PC loop: out of it, and the jobs at it rest");
        because(b, "It opened the PC 4 times in 10 game minutes");
        b->talking = false; /* (B through what's left, not A: see logging off, below) */
        return press(b, FR_B, 4, 12, "B");
    }
    if ((mu->menu == FR_MENU_CHOICE || mu->menu == FR_MENU_PC) && !fetch && !deposit)
        b->talking = false; /* (logging off: B for what's left of it, not A, which held into the field once the PC let go of it
                               opened it again, and round: runs 1 and 3 at Four Island's PC for hours, never back on the field) */
    switch (mu->menu) {
    case FR_MENU_CHOICE: /* "Which PC should be accessed?": someone's (later Bill's) PC is first; B logs off */
        return fetch || deposit ? pickRow(b, mu->cursor, 0, "SOMEONE'S PC") : press(b, FR_B, 4, 12, "LOG OFF");
    case FR_MENU_PC:
        if (deposit) return pickRow(b, mu->cursor, 1, "DEPOSIT");
        return fetch ? pickRow(b, mu->cursor, store ? 1 : 0, store ? "DEPOSIT" : "WITHDRAW") : press(b, FR_B, 4, 12, "SEE YA!");
    case FR_MENU_BOXES: {
        int target = -1;
        if (deposit) return mu->area == 1 ? pickRow(b, mu->cursor, put, "STORE") : press(b, FR_B, 4, 12, "B");
        if (fetch && !store && (mu->area == 2 || (mu->area == 0 && frBox(fr) != p->box))) { /* its box first: up to the box's
                                                                         name (area 2), where left and right turn the boxes */
            int ahead = (p->box - frBox(fr) + 14) % 14;
            if (mu->area == 0) return press(b, FR_UP, 4, 8, "up");
            if (!ahead) return press(b, FR_DOWN, 4, 8, "down");
            return press(b, ahead <= 7 ? FR_RIGHT : FR_LEFT, 4, 24, ahead <= 7 ? "next box" : "box before");
        }
        for (int i = 0; store && mu->area == 1 && b->swapping && i < s->partyCount; i++) /* the one the six leave out */
            if (s->party[i].speciesId == b->storeSpecies && s->party[i].level == b->storeLevel && !holdsMail(fr, i)) target = i;
        if (store && mu->area == 1 && target < 0) { /* the lowest-level Pokémon after the lead, not one with a field move (Cut, Surf...:
                                         they only work from the party) unless all are */
            bool (^field)(int) = ^bool(int i) {
                for (int k = 0; k < 4; k++)
                    if (teamHM(s->party[i].moves[k])) return true;
                return false;
            };
            for (int pass = 0; pass < 2 && target < 0; pass++) /* (never an egg: in the PC it doesn't hatch) */
                for (int i = 1; i < s->partyCount; i++)
                    if (s->party[i].speciesId && (pass || !field(i)) && !holdsMail(fr, i) && !eggIn(fr, i) && (target < 0 || s->party[i].level <= s->party[target].level))
                        target = i;
        } else if (fetch && !store && mu->area == 0)
            target = p->boxSlot;
        if (target < 0) return press(b, FR_B, 4, 12, "B");
        if (mu->area == 1) return pickRow(b, mu->cursor, target, store ? "STORE" : "A");
        if (mu->cursor / 6 != target / 6) return press(b, mu->cursor / 6 < target / 6 ? FR_DOWN : FR_UP, 4, 8, mu->cursor / 6 < target / 6 ? "down" : "up");
        if (mu->cursor != target) return press(b, mu->cursor < target ? FR_RIGHT : FR_LEFT, 4, 8, mu->cursor < target ? "right" : "left");
        if (fetch && !store) b->tookSpecies = p->species, b->tookAt = frFrames(fr);
        return press(b, FR_A, 4, 12, p->name);
    }
    case FR_MENU_BOX_ACTIONS: return fetch || deposit ? pickRow(b, mu->cursor, 0, store || deposit ? "STORE" : "WITHDRAW") : press(b, FR_B, 4, 12, "CANCEL");
    case FR_MENU_BOX_DEPOSIT: { /* the first box with room, from the one it opens on ("The BOX is full.") */
        int held[14], at = frChosenBox(fr), want = -1;
        frBoxCounts(fr, held); /* (eggs too: one in BOX2, 29 and an egg, read as room, and "The BOX is full." came back to every A: run 2 stood at it for good) */
        for (int k = 0; k < 14 && want < 0; k++)
            if (held[(frBox(fr) + k) % 14] < 30) want = (frBox(fr) + k) % 14;
        if (at < 0 || want < 0 || at == want) return press(b, FR_A, 4, 12, "this box");
        return press(b, FR_RIGHT, 4, 12, "next box");
    }
    case FR_MENU_BOX_EXIT: return pickRow(b, mu->cursor, 1, "NO"); /* "Continue BOX operations?" no: the PC's menu decides what's next */
    case FR_MENU_START: {
        int row = -1;
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_START_POKEMON) row = i;
        return (lead || pair) && row >= 0 ? pickRow(b, mu->cursor, row, "POKéMON") : press(b, FR_B, 4, 12, "B");
    }
    case FR_MENU_PARTY:
        if (pair) return pickRow(b, mu->cursor, mu->switching ? 1 : partner, mu->switching ? "here" : s->party[partner].species);
        if (!lead) return press(b, FR_B, 4, 12, "B");
        return pickRow(b, mu->cursor, mu->switching ? 0 : slot, mu->switching ? "here" : p->name);
    case FR_MENU_PARTY_ACTIONS: {
        int row = -1, chosen = pair ? partner : slot, fields = 0;
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_ACTION_SWITCH) row = i;
        static const char *FIELD[12] = {"FLASH", "CUT", "FLY", "STRENGTH", "SURF", "ROCK SMASH", "WATERFALL", "TELEPORT", "DIG", "MILK DRINK", "SOFTBOILED", "SWEET SCENT"};
        for (int k = 0; chosen >= 0 && chosen < s->partyCount && k < 4; k++) {
            FRMove mv;
            for (int f = 0; s->party[chosen].moves[k] && f < 12 && frMoveInfo(fr, s->party[chosen].moves[k], &mv); f++) fields += !strcmp(mv.name, FIELD[f]);
        }
        static _Thread_local int waits;
        if ((lead || pair) && mu->count < 4 + fields && waits++ < 20) return press(b, 0, 0, 2, "wait"); /* the list still being made (its
                                       field moves come in after: run 4 read four rows for a Fearow with Fly, picked SUMMARY for SWITCH,
                                       and went round the party menu for hours) */
        waits = 0;
        if ((!lead && !pair) || row < 0) return press(b, FR_B, 4, 12, "B");
        return pickRow(b, mu->cursor, row, "SWITCH");
    }
    }
    return press(b, FR_B, 4, 12, "B");
}

/* Where the object placed with that script stands (a person, or the starters' Poké Balls): where it is now if it's
   spawned, or where it was placed if it's just too far from the camera to be, unless its flag hides it. */
static bool findPerson(FR *fr, const FRMap *m, uint32_t script, int *x, int *y) {
    for (int i = 0; script && i < m->templateCount; i++) {
        if (m->templates[i].script != script) continue;
        for (int j = 0; j < m->liveCount; j++)
            if (m->live[j].localId == m->templates[i].localId) return *x = m->live[j].x, *y = m->live[j].y, true;
        if (!m->templates[i].flag || !frFlag(fr, m->templates[i].flag)) return *x = m->templates[i].x, *y = m->templates[i].y, true;
    }
    return false;
}

/* Tiles to talk from: next to them, or across a counter (Pokémon Centers, shops). */
static void talkGoals(FR *fr, const FRMap *m, const Bot *b, int tx, int ty, uint8_t *goal) {
    int level = tx >= 0 && ty >= 0 && tx < m->width && ty < m->height ? m->elevation[ty * m->width + tx] : 0;
    for (int d = 0; d < 4; d++) {
        int x = tx + DX[d], y = ty + DY[d];
        if (!blocked(m, b, x, y) && frLevels(level, m->elevation[y * m->width + x])) goal[y * m->width + x] = 1; /* (not from a
                                                                                       platform beside them, or below one) */
        else if (x >= 0 && y >= 0 && x < m->width && y < m->height && frCounter(fr, m->behavior[y * m->width + x]) && !blocked(m, b, x + DX[d], y + DY[d]))
            goal[(y + DY[d]) * m->width + x + DX[d]] = 1;
    }
}

/* A door as a goal, unless it was crossed off as one that does nothing, or it's on plain floor (behavior 0: only an
   arrival spot, like the dead tiles either side of an exit mat's arrow). */
static void doorGoal(const FRMap *m, const Bot *b, int i, uint8_t *goal) {
    int x = m->warps[i].x, y = m->warps[i].y;
    if (x < 0 || y < 0 || x >= m->width || y >= m->height || !m->behavior[y * m->width + x]) return;
    if (!avoided(b, x, y)) goal[y * m->width + x] = 1;
}

/* The tiles along a map edge that lead onto the connected map (it starts `offset` tiles along the edge) and into the
   area the route wants there; returns the direction to push off it. */
static int edgeGoal(FR *fr, const FRMap *m, const Bot *b, const FRExit *e, int toArea, uint8_t *goal) {
    int nw = 0, nh = 0;
    frMapSize(fr, e->group, e->num, &nw, &nh);
    bool across = e->dir == FR_NORTH || e->dir == FR_SOUTH;
    int length = across ? m->width : m->height, first = e->offset > 0 ? e->offset : 0, last = (across ? nw : nh) + e->offset;
    if (last > length) last = length;
    for (int i = first; i < last; i++) {
        int x = across ? i : e->dir == FR_WEST ? 0 : m->width - 1, y = across ? (e->dir == FR_NORTH ? 0 : m->height - 1) : i;
        int k = i - e->offset, nx = across ? k : e->dir == FR_WEST ? nw - 1 : 0, ny = across ? (e->dir == FR_NORTH ? nh - 1 : 0) : k;
        if (!blocked(m, b, x, y) && worldArea(fr, e->group << 8 | e->num, nx, ny, false) == toArea) goal[y * m->width + x] = 1;
    }
    return e->dir == FR_SOUTH ? 0 : e->dir == FR_NORTH ? 1 : e->dir == FR_WEST ? 2 : 3;
}

/* Over a map edge from land at (x, y) onto water there (on the map it leads to, lined up as edgeGoal has it): walking only
   bumps into it, so it's Surf first, facing it, as onto water on the same map. The planner links an edge's areas whatever
   they are, and edgeGoal's tiles include land with water across: run 3, on Cinnabar's north shore at (15,0) under Route 21's
   sea, pushed north for twenty game minutes, a minute at a time, the edge given up on and taken again from the water beside
   it, the nearest tile still (15,0) (stuck-03-1-6: "Raise DROWZEE into HYPNO", in the fleet). */
static bool waterAcross(FR *fr, const FRMap *m, const FRExit *e, int x, int y) {
    static _Thread_local FRMap there;
    if (!e->edge || x < 0 || y < 0 || x >= m->width || y >= m->height || m->water[y * m->width + x] || !frMapAt(fr, e->group, e->num, &there))
        return false;
    bool across = e->dir == FR_NORTH || e->dir == FR_SOUTH;
    int k = (across ? x : y) - e->offset;
    int nx = across ? k : e->dir == FR_WEST ? there.width - 1 : 0, ny = across ? (e->dir == FR_NORTH ? there.height - 1 : 0) : k;
    if (nx < 0 || ny < 0 || nx >= there.width || ny >= there.height) return false;
    int i = ny * there.width + nx;
    return there.water[i] && !there.wall[i] && !frRough(there.behavior[i]);
}

static bool labelEndsWith(FR *fr, int map, const char *suffix) {
    const char *label = frMapLabel(fr, map >> 8, map & 255);
    if (!strcmp(suffix, "_PokeMart")) /* the four Marts that sell Poké Balls (₽200): the others' cheapest is a Great Ball (₽600), and Three, Four and Six Island's only Ultra Balls (₽1,200) */
        return !strcmp(label, "ViridianCity_Mart") || !strcmp(label, "PewterCity_Mart") || !strcmp(label, "CeruleanCity_Mart") || !strcmp(label, "VermilionCity_Mart");
    size_t a = strlen(label), b = strlen(suffix);
    return a >= b && !strcmp(label + a - b, suffix);
}

/* Where to go for balls: a Mart that sells Poké Balls if there's a way there from here (walked or flown: see labelEndsWith's "_PokeMart"), else the
   nearest Mart of any kind. A catch costs about ₽440 in Poké Balls, ₽1,240 in Great Balls and ₽1,930 in Ultra Balls (the fleet's own after the Hall of Fame),
   and Four Island's Mart, where the Day Care keeps them, sells only Ultra Balls: a rehearsal fleet's runs 2, 4 and 6 spent ₽66,600, ₽86,600 and ₽72,000 on balls
   in fourteen to twenty-three game hours. */
static const char *ballMart(Bot *b, FR *fr, int here, int x, int y) {
    WorldRoute r;
    (void)b;
    static _Thread_local int off = -1;
    if (off < 0) off = getenv("FR_NO_POKEMART") != NULL; /* (TEST: the nearest Mart as before, for a scenario about one that can't sell what the bag can pay for: see martBare) */
    if (off) return "_Mart";
    return worldRoute(fr, here, x, y, 24, ^bool(int map, int area) { (void)area; return labelEndsWith(fr, map, "_PokeMart"); }, &r) ? "_PokeMart" : "_Mart"; /* (from the
                                       islands, no walk reaches one: the nearest Mart, as before: sailing for balls was tried, and the Seagallop's walk to its port came
                                       and went with the tile, "no way there from here", for good) */
}

static _Thread_local bool ghostsHidden; /* no Silph Scope: Pokémon Tower's ghosts can't be caught (set as each decision starts) */
static _Thread_local int planned;       /* this decision picked a goal on the field (not a menu, a battle, a message): 1, or 2
                                           back from the PC or the field's menus (see botStep's loop watchdog) */

/* What the Pokédex plan wants caught now (dex.h) that an area of a map can get at, as their summed odds: in its grass (or
   a cave's floor), on its water (an area of water: with Surf), or from its shore with a rod it has; the best of those,
   and how. A rare one that can be got later some other way isn't wanted, so it isn't hunted. */
static int huntOdds(FR *fr, int map, int area, int *how) {
    int best = 0, way = DEX_GRASS;
    if (frFlag(fr, 0x82C) && !frFlag(fr, 0x2D3) && !dexHave(fr, 144) && !strncmp(frMapLabel(fr, map >> 8, map & 255), "SeafoamIslands_", 15))
        return how ? *how = way, 0 : 0; /* (Seafoam's puzzle first: a hunt there went in and out between its boulders, see boulderPuzzle) */
    for (int h = DEX_GRASS; h <= DEX_SUPER_ROD; h++) {
        if (!(h == DEX_GRASS ? worldGrass(fr, map, area) : h == DEX_SURF ? worldWet(fr, map, area) : worldShore(fr, map, area))) continue;
        int odds = dexWantedThere(fr, map, h, NULL, 0);
        if (odds > best) best = odds, way = h;
    }
    if (how) *how = way;
    return best;
}

/* After the Hall of Fame, a hunt with nothing it wants a walk away (`near`: the best odds in reach): the map anywhere whose wild
   ones it wants most (their summed odds, by a way of meeting them that's open), to fly or sail to; -1 for none (or with some in
   reach). On One Island with everything it wanted in Kanto (Clefairy, Rhyhorn, Ditto; Haunter on Five Island for run 4), runs 1
   and 4 stood in its Center for good, "Nowhere to hunt from here" every 10 game minutes, and no run held one to lend. One set off
   for and not hunted at in 20 game minutes, or got to with nothing in reach to hunt, is passed over for two hours. names: what's
   wanted there. */
static int farHunt(Bot *b, FR *fr, int here, int near, char *names, size_t size) {
    static _Thread_local struct { const Bot *b; FR *fr; int map, how, odds; long since, at; int bad[4]; long until[4]; } far;
    long f = frFrames(fr);
    if (far.b != b || far.fr != fr || f < far.since) memset(&far, 0, sizeof far), far.b = b, far.fr = fr, far.map = -1, far.at = -1000;
    bool living = livingOn(fr); /* (the living dex wants dozens at once: a place with a few percent in reach isn't one to stay at while another's
                                   three times better, as Four Island's Icefall Cave, 4% for a Tentacruel, with Viridian Forest's 40s a flight away) */
    if (near > 0 && (!living || near >= 25)) return far.map = -1; /* (hunting a walk away: a trip's over) */
    if (far.map >= 0 && here == far.map && near > 0) far.map = -1; /* (got there, and there's something to hunt: the trip's over) */
    if (far.map >= 0 && (here == far.map || f - far.since > 20 * 3600)) { /* there, with nothing to hunt; or never got there */
        int k = 0;
        for (int i = 1; i < 4; i++) k = far.until[i] < far.until[k] ? i : k;
        far.bad[k] = far.map, far.until[k] = f + 120 * 3600, far.map = -1, far.at = -1000;
    }
    if (f - far.at >= 60 || f < far.at) { /* (worked out once a game second) */
        const DexTable *t = dexTable(fr);
        int best = 0, pick = -1, how = DEX_GRASS;
        bool deskWall = frMoney(fr) < WORLD_SAFARI_FEE && strncmp(frMapLabel(fr, here >> 8, here & 255), "SafariZone_", 11); /* (the Safari Zone's desk is a wall without the fee, from
                                       outside: run 2, ₽8 and six Great Balls, set off for Tauros and found no way, stalls at 7,220 and 14,440 frames, four in seven game hours) */
        for (int map = 0; map < 43 << 8; map++) {
            if (!t->wildCount[map] || map == here) continue;
            bool bad = false;
            for (int k = 0; k < 4; k++) bad |= far.bad[k] == map && f < far.until[k];
            if (bad || (!frFlag(fr, 0x2D3) && !dexHave(fr, 144) && !strncmp(frMapLabel(fr, map >> 8, map & 255), "SeafoamIslands_", 15))) continue;
            if (deskWall && !strncmp(frMapLabel(fr, map >> 8, map & 255), "SafariZone_", 11)) continue;
            for (int h = DEX_GRASS; h <= DEX_SUPER_ROD; h++) { /* (Seafoam's puzzle first, as huntOdds has it) */
                int odds = dexWantedThere(fr, map, h, NULL, 0);
                if (odds > best) best = odds, pick = map, how = h;
            }
        }
        if (pick != far.map) far.map = pick, far.since = f;
        far.how = how, far.at = f, far.odds = best;
    }
    if (near > 0 && far.odds < near * 3) return far.map = -1; /* (living: only for much better) */
    if (names) names[0] = 0;
    if (far.map >= 0 && names) dexWantedThere(fr, far.map, far.how, names, size);
    return far.map;
}

/* The story, in order. A step is done with its badge, its item, its flag, or (teach) once someone knows the move its
   item teaches; until then, once everything in reach is done, the bot goes to its map and talks to the first of its targets
   that's there (a person, or a sign-like thing such as Bill's computer). A gym's leader gets a fighter first (team.h),
   trained to the level it'd win at; levels: the lead's level to fall back on if no one can, by starter. */
enum { STEP_TALK, STEP_GYM, STEP_TEACH, STEP_BOULDER, STEP_GO, STEP_FIELD }; /* STEP_GO: just get there (what happens on arriving does
                                                                    the rest); with targets, onto its trigger tiles (their scripts).
                                                                    STEP_FIELD: its move from the party menu, on its tile (toX, toY)
                                                                    facing north (see fieldMenus) */
static const struct {
    int kind;
    const char *name, *map, *targets[4];
    int badge;
    const char *item, *move;
    int levels[3], flag;
    int boulder, toX, toY, var, value; /* STEP_BOULDER: push that boulder (its local id) onto that tile with Strength; done
                                          once the var has that value (its switch's), or the flag's set (into a hole) */
    int after; /* a flag the step waits on: nothing to do there (done) till it's set */
} STORY[] = {
    {STEP_GYM, "Pewter Gym · Brock", "PewterCity_Gym", {"_EventScript_Brock"}, 1, NULL, NULL, {14, 14, 18}},
    {STEP_GYM, "Cerulean Gym · Misty", "CeruleanCity_Gym", {"_EventScript_Misty"}, 2, NULL, NULL, {21, 22, 25}},
    {STEP_TALK, "Bill · the S.S. Ticket", "Route25_SeaCottage", {"_EventScript_Bill", "_EventScript_Computer"}, 0, "S.S. TICKET"},
    {STEP_TALK, "S.S. Anne · HM01 Cut", "SSAnne_CaptainsOffice", {"_EventScript_Captain"}, 0, "HM01"},
    {STEP_TEACH, "Teach Cut", NULL, {NULL}, 0, "HM01", "CUT"},
    {STEP_GYM, "Vermilion Gym · Lt. Surge", "VermilionCity_Gym", {"_EventScript_LtSurge"}, 3, NULL, NULL, {24, 30, 28}},
    /* The rods, from the Fishing Guru and his brothers (YES, you like to fish): where the Pokédex plan fishes (dex.h) */
    {STEP_TALK, "Vermilion · the Old Rod", "VermilionCity_House1", {"_EventScript_FishingGuru"}, 0, "OLD ROD"},
    {STEP_GYM, "Celadon Gym · Erika", "CeladonCity_Gym", {"_EventScript_Erika"}, 4, NULL, NULL, {32, 36, 30}},
    /* Fly, from the girl in Route 16's house (behind a tree to Cut), and someone to know it: from then on a long way goes
       by air (flyTarget). Errands: on with the story without them if there's no way, or no one to learn it yet. */
    {STEP_TALK, "Route 16 · HM02 Fly", "Route16_House", {"_EventScript_Woman"}, 0, "HM02"},
    {STEP_TEACH, "Teach Fly", NULL, {NULL}, 0, "HM02", "FLY"},
    /* the Poké Flute, to wake the Snorlax on the way to Fuchsia: the Game Corner's poster opens the Rocket Hideout; a
       grunt there drops the Lift Key for the elevator down to Giovanni and the Silph Scope; with it, Pokémon Tower's ghosts
       show themselves and Mr. Fuji can be rescued; he gives the Flute at home */
    {STEP_TALK, "Game Corner · the poster's switch", "CeladonCity_GameCorner", {"_EventScript_RocketGrunt", "_EventScript_Poster"}, 0, NULL, NULL, {0}, 0x26D}, /* he guards it */
    {STEP_TALK, "Rocket Hideout · the Lift Key", "RocketHideout_B4F", {"_EventScript_LiftKey", "_EventScript_Grunt1"}, 0, "LIFT KEY"}, /* he drops it */
    {STEP_TALK, "Rocket Hideout · Giovanni", "RocketHideout_B4F", {"_EventScript_Grunt2", "_EventScript_Grunt3", "_EventScript_Giovanni", "_EventScript_SilphScope"},
     0, "SILPH SCOPE"}, /* the two guard his door */
    {STEP_TALK, "Pokémon Tower · Mr. Fuji", "PokemonTower_7F", {"_EventScript_MrFuji"}, 0, NULL, NULL, {0}, 0x34},
    {STEP_TALK, "Mr. Fuji · the Poké Flute", "LavenderTown_VolunteerPokemonHouse", {"_EventScript_MrFuji"}, 0, "POKé FLUTE"},
    {STEP_TALK, "Route 16 · HM02 Fly", "Route16_House", {"_EventScript_Woman"}, 0, NULL, NULL, {0}, 0x238}, /* a gift, past
                                                                                         Celadon's Cut tree */
    {STEP_TALK, "Route 12 gate · TM27 Return", "Route12_NorthEntrance_2F", {"_EventScript_Lass"}, 0, NULL, NULL, {0}, 0x25B},
    {STEP_TALK, "Route 12 · Snorlax", "Route12", {"_EventScript_Snorlax"}, 0, NULL, NULL, {0}, 0x54},
    {STEP_TALK, "Route 12 · the Super Rod", "Route12_FishingHouse", {"_EventScript_FishingGuruBrother"}, 0, "SUPER ROD"},
    {STEP_GYM, "Fuchsia Gym · Koga", "FuchsiaCity_Gym", {"_EventScript_Koga"}, 5, NULL, NULL, {40, 40, 40}},
    {STEP_TALK, "Fuchsia · the Good Rod", "FuchsiaCity_House2", {"_EventScript_FishingGurusBrother"}, 0, "GOOD ROD"},
    /* The Safari Zone ($500 and 600 steps a trip): the Gold Teeth (done by its ball's flag: the Warden takes them) and HM03
       in the West area's Secret House; the Warden swaps the teeth for HM04. */
    {STEP_TALK, "Safari Zone · the Gold Teeth", "SafariZone_West", {"_EventScript_ItemGoldTeeth"}, 0, NULL, NULL, {0}, 0x189},
    {STEP_TALK, "Safari Zone · HM03 Surf", "SafariZone_SecretHouse", {"_EventScript_Attendant"}, 0, "HM03"},
    {STEP_TALK, "The Warden · HM04 Strength", "FuchsiaCity_WardensHouse", {"_EventScript_Warden"}, 0, "HM04"},
    {STEP_TEACH, "Teach Strength", NULL, {NULL}, 0, "HM04", "STRENGTH"},
    /* Saffron: the gate guards want a drink; the old lady in Celadon Mansion has Tea (stepping on a gate's trigger with it
       opens all four). Silph Co: the Card Key on 5F (through the 5F-9F warp pad), 3F's card-key door to the pad up to 7F
       (the rival's waiting), Lapras there, 7F's pad to 11F, its card-key door, Giovanni, the President's Master Ball. */
    {STEP_TALK, "Celadon Mansion · Tea", "CeladonCity_Condominiums_1F", {"_EventScript_TeaWoman"}, 0, NULL, NULL, {0}, 0x2A6},
    {STEP_TALK, "Mr. Psychic · TM29", "SaffronCity_MrPsychicsHouse", {"_EventScript_MrPsychic"}, 0, NULL, NULL, {0}, 0x245},
    {STEP_TALK, "Fighting Dojo · Hitmonlee or Hitmonchan", "SaffronCity_Dojo", {"_EventScript_MasterKoichi", "_EventScript_HitmonleeBall",
                                                                   "_EventScript_HitmonchanBall"}, 0, NULL, NULL, {0}, 0x278}, /* (the ball
                                       this run's slot takes: see notMine) */
    {STEP_TALK, "Silph Co · the Card Key", "SilphCo_5F", {"_EventScript_ItemCardKey"}, 0, "CARD KEY"},
    {STEP_TALK, "Silph Co 3F · the card-key door", "SilphCo_3F", {"_EventScript_Door2"}, 0, NULL, NULL, {0}, 0x27D},
    {STEP_TALK, "Silph Co 7F · Lapras", "SilphCo_7F", {"_EventScript_LaprasGuy"}, 0, NULL, NULL, {0}, 0x246},
    {STEP_TEACH, "Teach Surf", NULL, {NULL}, 0, "HM03", "SURF"}, /* Lapras can, if no one else */
    {STEP_TALK, "Silph Co 11F · the card-key door", "SilphCo_11F", {"_EventScript_Door"}, 0, NULL, NULL, {0}, 0x28D},
    {STEP_TALK, "Silph Co · Giovanni", "SilphCo_11F", {"_EventScript_President"}, 0, NULL, NULL, {0}, 0x3E},
    {STEP_TALK, "Silph Co · the Master Ball", "SilphCo_11F", {"_EventScript_President"}, 0, NULL, NULL, {0}, 0x250},
    {STEP_GYM, "Saffron Gym · Sabrina", "SaffronCity_Gym", {"_EventScript_Sabrina"}, 6, NULL, NULL, {47, 44, 44}},
    /* Cinnabar, by Surf south from Pallet (Seafoam's currents need a boulder puzzle): the Secret Key is in the Pokémon
       Mansion's basement, through its statue switches (mansionStatue); it opens Blaine's gym. Then Giovanni's, which opens
       once you come into Viridian with badges 2 to 7. */
    {STEP_TALK, "Pokémon Mansion · the Secret Key", "PokemonMansion_B1F", {"_EventScript_ItemSecretKey"}, 0, "SECRET KEY"},
    {STEP_GYM, "Cinnabar Gym · Blaine", "CinnabarIsland_Gym", {"_EventScript_Blaine"}, 7, NULL, NULL, {52, 46, 49}},
    {STEP_GYM, "Viridian Gym · Giovanni", "ViridianCity_Gym", {"_EventScript_Giovanni"}, 8, NULL, NULL, {48, 48, 53}},
    /* Route 22's rival waits on the only way (the ambush check sizes him up); Route 23's guards check the badges. Victory
       Road's barriers come down as boulders are pushed onto their switches (solved: 1F's, 2F's, 3F's, then 3F's down
       the hole, falling after it to 2F for the last). Leaving for Route 23 sets them all back. */
    {STEP_BOULDER, "Victory Road 1F · a boulder to the switch", "VictoryRoad_1F", {NULL}, 0, NULL, NULL, {0}, 0, 5, 20, 16, 0x4064, 100},
    {STEP_BOULDER, "Victory Road 2F · a boulder to the switch", "VictoryRoad_2F", {NULL}, 0, NULL, NULL, {0}, 0, 11, 2, 19, 0x4065, 100},
    {STEP_BOULDER, "Victory Road 3F · a boulder to the switch", "VictoryRoad_3F", {NULL}, 0, NULL, NULL, {0}, 0, 10, 7, 7, 0x4067, 100},
    {STEP_BOULDER, "Victory Road 3F · a boulder down the hole", "VictoryRoad_3F", {NULL}, 0, NULL, NULL, {0}, 0x59, 8, 34, 18},
    {STEP_BOULDER, "Victory Road 2F · a boulder to the other switch", "VictoryRoad_2F", {NULL}, 0, NULL, NULL, {0}, 0, 12, 14, 19, 0x4066, 100},
    /* The League: the Elite Four one room after another, no way out till the Champion's beaten (a loss sets them all back,
       and so do their flags), whose battle starts as you walk in. The game's beaten: 0x82C. */
    {STEP_GYM, "Elite Four · Lorelei", "PokemonLeague_LoreleisRoom", {"_EventScript_Lorelei"}, 0, NULL, NULL, {58, 55, 57}, 0x4B8},
    {STEP_GYM, "Elite Four · Bruno", "PokemonLeague_BrunosRoom", {"_EventScript_Bruno"}, 0, NULL, NULL, {57, 56, 57}, 0x4B9},
    {STEP_GYM, "Elite Four · Agatha", "PokemonLeague_AgathasRoom", {"_EventScript_Agatha"}, 0, NULL, NULL, {59, 59, 59}, 0x4BA},
    {STEP_GYM, "Elite Four · Lance", "PokemonLeague_LancesRoom", {"_EventScript_Lance"}, 0, NULL, NULL, {62, 62, 60}, 0x4BB},
    {STEP_GO, "The Champion", "PokemonLeague_ChampionsRoom", {NULL}, 0, NULL, NULL, {64, 64, 64}, 0x82C},
    /* After the Hall of Fame: Seafoam Islands' boulders, two down each floor's holes, which on B3F stop its current and on B4F
       Articuno's (done once Articuno's caught). Each boulder's flag is set as it falls. */
    {STEP_BOULDER, "Seafoam Islands 1F · a boulder down a hole", "SeafoamIslands_1F", {NULL}, 0, NULL, NULL, {0}, 0x40, 1, 21, 8},
    {STEP_BOULDER, "Seafoam Islands 1F · the other boulder down", "SeafoamIslands_1F", {NULL}, 0, NULL, NULL, {0}, 0x41, 2, 30, 8},
    {STEP_BOULDER, "Seafoam Islands B1F · a boulder down a hole", "SeafoamIslands_B1F", {NULL}, 0, NULL, NULL, {0}, 0x42, 1, 23, 8},
    {STEP_BOULDER, "Seafoam Islands B1F · the other boulder down", "SeafoamIslands_B1F", {NULL}, 0, NULL, NULL, {0}, 0x43, 2, 28, 8},
    {STEP_BOULDER, "Seafoam Islands B2F · a boulder down a hole", "SeafoamIslands_B2F", {NULL}, 0, NULL, NULL, {0}, 0x44, 1, 24, 8},
    {STEP_BOULDER, "Seafoam Islands B2F · the other boulder down", "SeafoamIslands_B2F", {NULL}, 0, NULL, NULL, {0}, 0x45, 2, 27, 8},
    /* B3F's: (6,17)'s; then (12,16)'s down its hole, by (10,17), once (9,16)'s is out of its way to the left and (13,16)'s up
       two (so the tile above (12,16) can be reached), all in one visit (see boulderPuzzle). The first two are done when there, or once that hole's done (0x4A);
       the boulders go back if it leaves, so they're redone (value 1: a boulder put out of the way). */
    {STEP_BOULDER, "Seafoam Islands B3F · a boulder down a hole", "SeafoamIslands_B3F", {NULL}, 0, NULL, NULL, {0}, 0x48, 6, 6, 18},
    {STEP_BOULDER, "Seafoam Islands B3F · a boulder out of the way", "SeafoamIslands_B3F", {NULL}, 0, NULL, NULL, {0}, 0x4A, 5, 7, 16, 0, 1},
    {STEP_BOULDER, "Seafoam Islands B3F · another out of the way", "SeafoamIslands_B3F", {NULL}, 0, NULL, NULL, {0}, 0x4A, 4, 13, 14, 0, 1},
    {STEP_BOULDER, "Seafoam Islands B3F · the other boulder down", "SeafoamIslands_B3F", {NULL}, 0, NULL, NULL, {0}, 0x4A, 3, 9, 18},
    {STEP_GO, "Seafoam Islands B4F · the current stopped", "SeafoamIslands_B4F", {NULL}, 0, NULL, NULL, {0}, 0x2D3}, /* (it's only seen
                                       to be on arriving: its map's script sets 0x2D3, and then Articuno's in reach) */
    /* The Sevii Islands, after the Hall of Fame: Bill in Cinnabar's Center sails to One Island (YES: a talk it started), Celio
       gives the Tri-Pass; Kindle Road's spa gives HM06, Rock Smash, for Mt. Ember (Moltres, LeafGreen's Magmar). Bill only
       sails back once the Lostelle errand's done on Two and Three Islands (see below). */
    {STEP_TALK, "Sevii · Bill sails to One Island", "CinnabarIsland_PokemonCenter_1F", {"_EventScript_Bill"}, 0, "TRI-PASS"},
    {STEP_TALK, "Kindle Road · HM06 at the spa", "OneIsland_KindleRoad_EmberSpa", {"_EventScript_RockSmashMan"}, 0, "HM06"},
    {STEP_TEACH, "Teach Rock Smash", NULL, {NULL}, 0, "HM06", "ROCK SMASH"},
    /* Lostelle, before Bill sails home (the islands are joined only by the Seagallop: see seagallop). Two Island's Joyful Game
       Corner, where walking in has her father ask for help (0x4079 at 1); Three Island's bikers, from their trigger tiles (the
       boss's word, then YES and four battles in a row: 0x407B at 4); Lostelle in Berry Forest, over Bond Bridge (a wild Hypno,
       then she's home: 0x4079 at 2); her father takes the Meteorite for a Moon Stone (0x4076 at 2); then Bill waits by One
       Island Center's door, and stepping up to him sails to Cinnabar (0x4071 at 4; the Seagallop lists Vermilion from then). */
    {STEP_GO, "Sevii · Two Island, Lostelle's lost", "TwoIsland_JoyfulGameCorner", {NULL}, 0, NULL, NULL, {0}, 0, 0, 0, 0, 0x4079, 1},
    {STEP_GO, "Sevii · Three Island's bikers", "ThreeIsland", {"_EventScript_BikerBossIntroTrigger", "_EventScript_BattleBikersTrigger"},
     0, NULL, NULL, {0}, 0, 0, 0, 0, 0x407B, 4},
    {STEP_TALK, "Sevii · Berry Forest, Lostelle", "ThreeIsland_BerryForest", {"_EventScript_Lostelle"}, 0, NULL, NULL, {0}, 0, 0, 0, 0, 0x4079, 2},
    {STEP_TALK, "Sevii · Lostelle's father, a Moon Stone", "TwoIsland_JoyfulGameCorner", {"_EventScript_LostellesDaddy"}, 0, NULL, NULL, {0},
     0, 0, 0, 0, 0x4076, 2},
    {STEP_GO, "Sevii · Bill sails home", "OneIsland_PokemonCenter_1F", {"_EventScript_LeaveOneIslandTrigger"}, 0, NULL, NULL, {0}, 0, 0, 0, 0, 0x4071, 4},
    /* Mt. Ember: its grass (Magmar) and the way up (Moltres) are past two boulders at its foot, (22,45) left three into the
       pocket behind, then (17,46) left three. After Lostelle's errand (so a run can always sail home first; the Seagallop from
       Vermilion brings it back). They're back where they were each time it's left: done when there, or once
       it's past them (see stepDone), or once both are caught. */
    {STEP_BOULDER, "Sevii · Mt. Ember, a boulder aside", "MtEmber_Exterior", {NULL}, 0, NULL, NULL, {0}, 0, 9, 19, 45, 0, 1},
    {STEP_BOULDER, "Sevii · Mt. Ember, the other aside", "MtEmber_Exterior", {NULL}, 0, NULL, NULL, {0}, 0, 10, 14, 46, 0, 1}, /* (three left:
                                       fewer leave the boulder in the only way north, or it standing where the boulder was) */
    /* The summit: (10,12)'s up, (9,12)'s left, (8,11)'s left, (8,10)'s up then right twice, and (9,8) leads up to Moltres at
       (9,6). Each done when there, or once Moltres is gone for good: fought (its script's 0x2BD, knocked out or caught). Not by
       its object's flag (0x52), which running from it sets too, till the summit's loaded again: run 6, out of balls, ran from
       it, and with the summit's steps done that way, never went back. */
    {STEP_BOULDER, "Sevii · Mt. Ember summit, a boulder up", "MtEmber_Summit", {NULL}, 0, NULL, NULL, {0}, 0x2BD, 2, 10, 11, 0, 1},
    {STEP_BOULDER, "Sevii · Mt. Ember summit, one left", "MtEmber_Summit", {NULL}, 0, NULL, NULL, {0}, 0x2BD, 3, 8, 12, 0, 1},
    {STEP_BOULDER, "Sevii · Mt. Ember summit, another left", "MtEmber_Summit", {NULL}, 0, NULL, NULL, {0}, 0x2BD, 4, 7, 11, 0, 1},
    {STEP_BOULDER, "Sevii · Mt. Ember summit, the last aside", "MtEmber_Summit", {NULL}, 0, NULL, NULL, {0}, 0x2BD, 5, 10, 9, 0, 1},
    /* Sevii after the League again: Oak's National Dex, Celio's Ruby, the Rainbow Pass. Oak's scene, on coming into Pallet
       Town, plays while VAR 0x4050 is 2, which only the Hall of Fame sets (each time, till the National Dex); with One Island
       visited (0x89B) and 60 Kanto Pokémon owned he takes you to the lab for it (0x4055 at 8), else it's spent (0x4050 at 3)
       till the League's won again (see dexRematch, notYet). With it Celio asks for the Ruby (0x4076 at 4), which opens Mt.
       Ember's cave at (42,39); the two grunts by it fight only then, and go once both are beaten (0x89). */
    {STEP_GO, "Sevii · Pallet Town, the National Dex", "PalletTown", {NULL}, 0, NULL, NULL, {0}, 0, 0, 0, 0, 0x4055, 8},
    {STEP_TALK, "Sevii · Celio asks for the Ruby", "OneIsland_PokemonCenter_1F", {"_EventScript_Celio"}, 0, NULL, NULL, {0}, 0, 0, 0, 0, 0x4076, 4},
    {STEP_TALK, "Sevii · Mt. Ember's Rocket grunts", "MtEmber_Exterior", {"_EventScript_Grunt1", "_EventScript_Grunt2"}, 0, NULL, NULL, {0}, 0x89},
    /* The Ruby Path: 1F, B1F, then B2F's boulders, (9,3) right two, (12,5) right and (12,2) up, onto the east side's way
       down; B3F's (10,4) right and then down into the nook below (right, it shuts the only way east), and (15,13) left
       nine along the one-wide way west to the stairs at (5,19); B4F, B5F's Ruby. They're back where they were each time a
       floor's left: done when there, past them (see stepDone), or with the Ruby (0x2DD). */
    {STEP_BOULDER, "Sevii · Ruby Path B2F, a boulder right", "MtEmber_RubyPath_B2F", {NULL}, 0, NULL, NULL, {0}, 0x2DD, 1, 11, 3, 0, 1},
    {STEP_BOULDER, "Sevii · Ruby Path B2F, the next right", "MtEmber_RubyPath_B2F", {NULL}, 0, NULL, NULL, {0}, 0x2DD, 2, 13, 5, 0, 1},
    {STEP_BOULDER, "Sevii · Ruby Path B2F, the last up", "MtEmber_RubyPath_B2F", {NULL}, 0, NULL, NULL, {0}, 0x2DD, 3, 12, 1, 0, 1},
    {STEP_BOULDER, "Sevii · Ruby Path B3F, a boulder right and down", "MtEmber_RubyPath_B3F", {NULL}, 0, NULL, NULL, {0}, 0x2DD, 1, 11, 5, 0, 1},
    {STEP_BOULDER, "Sevii · Ruby Path B3F, one left to the stairs", "MtEmber_RubyPath_B3F", {NULL}, 0, NULL, NULL, {0}, 0x2DD, 10, 6, 13, 0, 1},
    {STEP_TALK, "Sevii · Ruby Path B5F, the Ruby", "MtEmber_RubyPath_B5F", {"_EventScript_Ruby"}, 0, NULL, NULL, {0}, 0x2DD},
    /* Back up, as the way down shuts behind it (B2F's boulders only go one way): B3F's (15,13) right three from the west, to
       the east side; (28,8) right, down the nook below it, and (26,12) left, onto the way to the stairs at (19,19) up to the
       side stairs' floors and 1F's ledges by the way in. Done off those floors, or with a walk to those stairs. */
    {STEP_BOULDER, "Sevii · Ruby Path B3F back, a boulder right", "MtEmber_RubyPath_B3F", {NULL}, 0, NULL, NULL, {0}, 0, 10, 18, 13, 0, 1},
    {STEP_BOULDER, "Sevii · Ruby Path B3F back, the east one right", "MtEmber_RubyPath_B3F", {NULL}, 0, NULL, NULL, {0}, 0, 3, 29, 8, 0, 1},
    {STEP_BOULDER, "Sevii · Ruby Path B3F back, the last left", "MtEmber_RubyPath_B3F", {NULL}, 0, NULL, NULL, {0}, 0, 2, 25, 12, 0, 1},
    /* Celio puts it in his machine, and asks one more favour (YES): the Tri-Pass for the Rainbow Pass (0x4076 at 5) */
    {STEP_TALK, "Sevii · Celio, the Rainbow Pass", "OneIsland_PokemonCenter_1F", {"_EventScript_Celio"}, 0, NULL, NULL, {0}, 0, 0, 0, 0, 0x4076, 5},
    /* Sevii: the Rainbow Pass islands (passed over till Celio's swapped the Tri-Pass for it: then the Seagallop's list has all
       seven, see ferryRows). Four Island's Icefall Cave: HM07 is on 1F past its thin ice, which cracks underfoot and gives way
       the second time (down to B1F, as world.c links it), then B1F's sliding ice and the ladder at its far end. With Waterfall
       (the Volcano Badge) up the Entrance's falls, round by 1F to the Back: Lorelei and the poachers, a battle as you step up
       to them (0x8E). That moves Ruin Valley's scientist (Six Island) off the tile its door is cut open from: Cut from the party
       menu there, facing north (0x2E3). Then down the Dotted Hole's holes to the Sapphire, which a thief takes (0x2D8). Each
       waits on the one before (after): set aside by its stalls, the next has no way there (run 4 stood on Six Island, "Dotted
       Hole, the Sapphire (no way there from here)", for an hour, its door never cut open). */
    {STEP_TALK, "Sevii · Icefall Cave, HM07", "FourIsland_IcefallCave_1F", {"_EventScript_ItemHM07"}, 0, "HM07"},
    {STEP_TEACH, "Teach Waterfall", NULL, {NULL}, 0, "HM07", "WATERFALL"},
    {STEP_GO, "Sevii · Icefall Cave, Lorelei", "FourIsland_IcefallCave_Back", {"_EventScript_LoreleiRocketsScene"}, 0, NULL, NULL, {0}, 0x8E},
    {STEP_FIELD, "Sevii · Ruin Valley, Cut the door open", "SixIsland_RuinValley", {NULL}, 0, NULL, "CUT", {0}, 0x2E3, 0, 24, 25, 0, 0, 0x8E},
    {STEP_TALK, "Sevii · Dotted Hole, the Sapphire", "SixIsland_DottedHole_SapphireRoom", {"_EventScript_Sapphire"}, 0, NULL, NULL, {0}, 0x2D8,
     0, 0, 0, 0, 0, 0x2E3},
    /* Sevii: the Sapphire and Mewtwo. Once the Sapphire's stolen in Dotted Hole (0x2D8), Five Isle Meadow's warehouse door opens
       to a word with it (no password then: 0x2D6). Inside, past the spin tiles and the Rockets, Gideon has it (0x2DC); Celio in One
       Island's Center takes it, which sends Cerulean Cave's guard home (his flag, 0x5C; see dex.c and worldObstacle). Then Mewtwo
       on B1F, over the water: fought (0x2BC), caught or knocked out (then back after the League again, see rematching). Near
       enough, the one-off battle's errand gets there first (getErrand); the step brings a run home from the islands for it. */
    {STEP_TALK, "Sevii · Five Isle Meadow, the warehouse door", "FiveIsland_Meadow", {"_EventScript_WarehouseDoor"}, 0, NULL, NULL, {0}, 0x2D6,
     0, 0, 0, 0, 0, 0x2D8},
    {STEP_TALK, "Sevii · the Rocket Warehouse, Gideon", "FiveIsland_RocketWarehouse", {"_EventScript_Gideon"}, 0, NULL, NULL, {0}, 0x2DC,
     0, 0, 0, 0, 0, 0x2D8},
    {STEP_TALK, "Sevii · Celio, the Sapphire", "OneIsland_PokemonCenter_1F", {"_EventScript_Celio"}, 0, NULL, NULL, {0}, 0x5C, 0, 0, 0, 0, 0, 0x2DC},
    {STEP_TALK, "Sevii · Cerulean Cave, Mewtwo", "CeruleanCave_B1F", {"_EventScript_Mewtwo"}, 0, NULL, NULL, {0}, 0x2BC, 0, 0, 0, 0, 0, 0x5C},
};
enum { STORY_COUNT = sizeof STORY / sizeof STORY[0] };

int botStoryCount(void) { return STORY_COUNT; }
const char *botStoryName(int step) { return step >= 0 && step < STORY_COUNT ? STORY[step].name : NULL; }

bool botStoryMark(int step, int *badge, int *var, int *value, int *flag, const char **move, const char **item) {
    if (step < 0 || step >= STORY_COUNT) return false;
    *badge = STORY[step].badge, *var = STORY[step].var, *value = STORY[step].value, *flag = STORY[step].flag;
    *move = STORY[step].move, *item = STORY[step].item;
    return true;
}

static bool knows(FR *fr, const FRState *s, const char *move) {
    for (int i = 0; i < s->partyCount; i++)
        for (int k = 0; k < 4; k++) {
            FRMove m;
            if (s->party[i].moves[k] && frMoveInfo(fr, s->party[i].moves[k], &m) && !strcmp(m.name, move)) return true;
        }
    return false;
}

static _Thread_local int storyFrom; /* tests: the steps before this one count as done (Bot.storyFrom) */

/* Through Victory Road: the Indigo Plateau's been reached (its fly flag, 0x899), or it's in reach from here. Leaving by
   the north exit sets the boulder switches back just as leaving south does, so without this the steps come undone on the
   plateau's doorstep and it turns back for 1F's boulder. */
static bool pastVictoryRoad(FR *fr, const FRState *s) {
    if (frFlag(fr, 0x899)) return true;
    const char *label = frMapLabel(fr, s->mapGroup, s->mapNum);
    int g, n;
    if ((strcmp(label, "Route23") && strncmp(label, "VictoryRoad_", 12)) || !frFindMap(fr, "IndigoPlateau_Exterior", &g, &n)) return false;
    WorldRoute r; /* (5 doors: from 2F's last switch it's up through 3F to 2F's far side, then out, 4; at 3 it went back south) */
    return worldRoute(fr, s->mapGroup << 8 | s->mapNum, s->x, s->y, 5, ^bool(int map, int area) { return map == (g << 8 | n); }, &r);
}

/* Through Victory Road's boulders, or out of its north end, the Plateau not reached yet: there before anything else, a few
   steps on. Once there, it can be flown back to from anywhere; till then, going off (on replay, run 6 flew to Viridian for
   balls from Route 23, the Plateau's counter in sight; run 2's team, the last boulder pushed, went back out south to fly to
   the Plateau it had no flight to) meant Victory Road's boulders all over again. */
static bool plateauFirst(FR *fr, const FRState *s) {
    const char *label = frMapLabel(fr, s->mapGroup, s->mapNum);
    return !frFlag(fr, 0x899) && (!strcmp(label, "Route23") || !strncmp(label, "VictoryRoad_", 12)) && pastVictoryRoad(fr, s);
}

/* The Sevii steps, and the Seagallop: off in the fleet till they're trusted to bring a run home again (FR_SEVII=1 for tests) */
static bool sevii(void) {
    static int on = -1;
    if (on < 0) on = getenv("FR_NO_SEVII") == NULL; /* (on now Bill brings a run home; FR_NO_SEVII=1 turns them off) */
    return on;
}

/* The Tri-Pass, or the Rainbow Pass that replaces it (One Island's Celio takes the one for the other) */
static bool seviiPass(FR *fr) { return frHasItem(fr, frItemId(fr, "TRI-PASS")) || frHasItem(fr, frItemId(fr, "RAINBOW PASS")); }

/* The Ruby Path's boulders put where they go on this visit to their floor: out of sight a boulder's back where it started
   (the game keeps only those near the screen), which undid steps done long before (B3F's (10,4), from its far side) */
static _Thread_local struct { int map, count, steps[8]; } putAway;

/* A walk on the live map from (x, y) onto (tx, ty), round walls, water and anything standing there (boulders, people): those
   out of sight too, where they start, which is where they come back (the game only keeps who's near the screen) */
static bool walkTo(FR *fr, const FRMap *m, int x, int y, int tx, int ty) {
    static _Thread_local uint8_t seen[128 * 128];
    static _Thread_local int queue[128 * 128];
    int w = m->width, n = w * m->height, head = 0, tail = 0;
    if (x < 0 || y < 0 || x >= w || y >= m->height || n > 128 * 128) return false;
    memset(seen, 0, (size_t)n);
    seen[y * w + x] = 1, queue[tail++] = y * w + x;
    while (head < tail) {
        int c = queue[head++], cx = c % w, cy = c / w;
        if (cx == tx && cy == ty) return true;
        for (int d = 0; d < 4; d++) {
            int nx = cx + DX[d], ny = cy + DY[d], i = ny * w + nx;
            bool open = nx >= 0 && ny >= 0 && nx < w && ny < m->height && !seen[i] && frLevels(m->elevation[c], m->elevation[i]);
            open = open && ((nx == tx && ny == ty) || (!m->wall[i] && !m->water[i])); /* (onto the stairs themselves, whatever they are) */
            for (int k = 0; open && k < m->liveCount; k++) open = m->live[k].x != nx || m->live[k].y != ny;
            for (int k = 0; open && k < m->templateCount; k++) {
                bool elsewhere = m->templates[k].flag && frFlag(fr, m->templates[k].flag); /* (gone, or there and counted above) */
                for (int j = 0; !elsewhere && j < m->liveCount; j++) elsewhere = m->live[j].localId == m->templates[k].localId;
                open = elsewhere || m->templates[k].x != nx || m->templates[k].y != ny;
            }
            if (open) seen[i] = 1, queue[tail++] = i;
        }
    }
    return false;
}

/* The planner's areas go by where boulders start (world.c reads the map as the ROM lays it out), so one pushed off its tile
   opens a way the planner doesn't see. With no way from where it stands, a boulder on this map moved: each other area of the
   map the live map walks to (the bot's own steps, the boulders where they are), nearest first and 6 at most, till `attempt`
   finds a way from a tile of it; that tile's area is then the start. Run 6, both of Mt. Ember's boulders at its foot pushed
   aside, stood where the first had been, (22,45), the way up through where the second had been, and saw "no way there from
   here" to the summit for two minutes, twice (stuck-06-1-1/2); on the summit, its four pushed, it saw no way down to a Mart
   for Moltres's balls. */
static bool liveAreas(Bot *b, FR *fr, const FRMap *m, int here, int x, int y, bool (^attempt)(int x, int y)) {
    static _Thread_local uint32_t boulder;
    static _Thread_local uint8_t goal[128 * 128];
    static _Thread_local uint16_t area[128 * 128];
    if (!boulder) boulder = frSym(fr, "EventScript_StrengthBoulder");
    int w = m->width, n = w * m->height;
    bool moved = false;
    for (int i = 0; i < m->templateCount && !moved; i++)
        for (int j = 0; boulder && m->templates[i].script == boulder && j < m->liveCount; j++)
            moved |= m->live[j].localId == m->templates[i].localId && (m->live[j].x != m->templates[i].x || m->live[j].y != m->templates[i].y);
    if (!moved || n > 128 * 128 || x < 0 || y < 0 || x >= w || y >= m->height) return false;
    int own = worldArea(fr, here, x, y, false);
    for (int i = 0; i < n; i++) area[i] = (uint16_t)worldArea(fr, here, i % w, i / w, false), goal[i] = area[i] && area[i] != own;
    for (int tries = 0; tries < 6; tries++) {
        int length = route(b, m, x, y, goal, false);
        if (length <= 0 || length > BOT_MAX_PATH) return false;
        int tx = b->path[length - 1][0], ty = b->path[length - 1][1], a = area[ty * w + tx];
        if (attempt(tx, ty)) return true;
        for (int i = 0; i < n; i++)
            if (area[i] == a) goal[i] = 0;
    }
    return false;
}

static _Thread_local bool rematching; /* a legendary knocked out, or Oak's scene spent: the League again, which brings it back
                                         (see decide, dexRematch) */
/* Every door of a map as a stall's "any door" has it (off this map, and try again from there), but the League's: from the Plateau's Center one of them is
   Lorelei's room, and a stalled run (two stalls on the Center's map, where the Marts, the sale and the League's stock all send it) walked in with whatever
   the bag held, past rematchStocked's guard, to fight the five of them with no way out. A League door only once it's rematching. */
static void anyDoors(FR *fr, const FRMap *m, const Bot *b, uint8_t *goal) {
    for (int i = 0; i < m->warpCount; i++) {
        if (frFlag(fr, 0x82C) && !rematching && !strncmp(frMapLabel(fr, m->warps[i].group, m->warps[i].num), "PokemonLeague_", 14)) continue;
        doorGoal(m, b, i, goal);
    }
}

/* Had: in its own Pokédex, or after the Hall of Fame in another run's (then it comes by trade, see dexPlan: no run does a
   legendary's puzzle for one the fleet already has). */
static bool had(FR *fr, int national) { return livingOn(fr) ? dexHave(fr, national) : frOwned(fr, national) || (frFlag(fr, 0x82C) && dexFleetHas(national)); } /* (the living
                                       dex: one in hand, whatever the fleet has) */

static bool stepDoneNow(FR *fr, const FRState *s, int step) {
    if (step < storyFrom) return true;
    if (STORY[step].map && !strncmp(STORY[step].map, "SeafoamIslands_", 15) && had(fr, 144)) return true; /* (Articuno's) */
    if ((!strncmp(STORY[step].name, "Sevii", 5) || (STORY[step].map && (!strncmp(STORY[step].map, "OneIsland", 9) || !strncmp(STORY[step].map, "MtEmber", 7))) ||
         (STORY[step].item && (!strcmp(STORY[step].item, "HM06") || !strcmp(STORY[step].item, "HM07")))) && !sevii())
        return true;
    if (STORY[step].after && !frFlag(fr, STORY[step].after)) return true;
    if (STORY[step].map && !strncmp(STORY[step].map, "MtEmber_Summit", 14) && had(fr, 146)) return true; /* (Moltres's, as for Articuno) */
    if (STORY[step].map && !strcmp(STORY[step].map, "CeruleanCave_B1F") && had(fr, 150)) return true; /* (Mewtwo, however it came:
                                       not fought for nothing) */
    if (rematching && STORY[step].map && !strncmp(STORY[step].map, "PokemonLeague_", 14)) /* the Elite Four's flags, cleared after
                                       the Hall of Fame; the Champion till the Hall of Fame again */
        return STORY[step].flag != 0x82C && frFlag(fr, STORY[step].flag);
    /* The Champion: the League and the way to it are done (the Elite Four's flags come back for rematches after the Hall of
       Fame, and a Champion went back to train for Lorelei) */
    if (frFlag(fr, 0x82C) && STORY[step].map && (!strncmp(STORY[step].map, "PokemonLeague_", 14) || !strncmp(STORY[step].map, "VictoryRoad_", 12) ||
                                                 !strncmp(STORY[step].map, "IndigoPlateau", 13))) return true;
    if (STORY[step].kind == STEP_BOULDER && !strncmp(STORY[step].map, "VictoryRoad_", 12) && pastVictoryRoad(fr, s)) return true;
    if (STORY[step].kind == STEP_BOULDER && !STORY[step].var && STORY[step].value == 1) { /* one put out of the way: there now, or the
                                       hole it was for done */
        static _Thread_local FRMap at;
        if (STORY[step].flag && frFlag(fr, STORY[step].flag)) return true;
        if (!strcmp(STORY[step].map, "MtEmber_Exterior")) { /* Mt. Ember's foot: past them (up the mountain), or nothing left there */
            const char *here = frMapLabel(fr, s->mapGroup, s->mapNum);
            int g, n;
            bool leafGreen = frRead(fr, 0x080000AC, 4) == ('B' | 'P' << 8 | 'G' << 16 | 'E' << 24); /* (Magmar's there in LeafGreen) */
            if ((had(fr, 146) || frFlag(fr, 0x2BD)) && (had(fr, 126) || !leafGreen)) return true; /* (Moltres caught, or gone for
                                       good, fought: run 1 went back and forth between them and Celio, with Moltres knocked out; not
                                       its object's flag, 0x52, which running from it sets till the summit's next loaded) */
            if (!strncmp(here, "MtEmber_Summit", 14)) return true; /* (the Summit, and the Summit Path's floors) */
            if (!strcmp(here, "MtEmber_Exterior") && s->y < 30) return true; /* up the mountain, by the Summit's and the Summit Path's
                                       doors: past them (run 1, out of the Summit at (29,8), went back for the boulders at the foot,
                                       put back as it left, and stood still) */
            if (!strcmp(here, "MtEmber_Exterior") && frMap(fr, &at)) { /* or in the area the second's pushed into, past both, however
                                       far down (out of sight they're off the live map, read as not there: run 4, at (9,35) on the
                                       way up, wanted the first again and stood still); but not on the second's line short of where
                                       it goes, shut in between pushes (that tile is in it too: at (16,46), the boulder on (15,46),
                                       it called the second done a push early) */
                int k = step, sx = -1, sy = -1, bx = -1, by = -1;
                while (k + 1 < STORY_COUNT && STORY[k + 1].kind == STEP_BOULDER && STORY[k + 1].map && !strcmp(STORY[k + 1].map, STORY[step].map)) k++;
                int tx = STORY[k].toX, ty = STORY[k].toY, map = s->mapGroup << 8 | s->mapNum, past = worldArea(fr, map, tx, ty, false);
                for (int i = 0; i < at.templateCount; i++)
                    if (at.templates[i].localId == STORY[k].boulder) sx = at.templates[i].x, sy = at.templates[i].y;
                for (int i = 0; i < at.liveCount; i++)
                    if (at.live[i].localId == STORY[k].boulder) bx = at.live[i].x, by = at.live[i].y;
                bool line = (s->y == ty && sy == ty && s->x >= (sx < tx ? sx : tx) && s->x <= (sx < tx ? tx : sx)) ||
                            (s->x == tx && sx == tx && s->y >= (sy < ty ? sy : ty) && s->y <= (sy < ty ? ty : sy));
                if (past && worldArea(fr, map, s->x, s->y, false) == past && !(line && bx >= 0 && (bx != tx || by != ty))) return true;
            }
            (void)g, (void)n;
        }
        /* The Ruby Path down: done on a floor further down (not the side stairs' floors, B1F_Stairs and B2F_Stairs), or on its
           own with a walk to the stairs down (back up from B3F, its boulders back too, with no way back past them, B2F's were
           wanted; not by the planner's areas, which go by where boulders start: B3F's way west is the stairs' area with its
           boulder half along it). The way back up with the Ruby (no flag): only on B3F to B5F, done with a walk to B3F's side
           stairs up. */
        const char *here = frMapLabel(fr, s->mapGroup, s->mapNum);
        bool ruby = !strncmp(STORY[step].map, "MtEmber_RubyPath_B", 18), back = ruby && !STORY[step].flag;
        bool (^mainFloor)(const char *, char) = ^bool(const char *label, char from) { /* a main floor, from that one down */
            return !strncmp(label, "MtEmber_RubyPath_B", 18) && !strcmp(label + 19, "F") && label[18] >= from;
        };
        if (back && (!frFlag(fr, 0x2DD) || frVar(fr, 0x4076) >= 5 || !mainFloor(here, '3'))) return true;
        if (ruby && !back && mainFloor(here, STORY[step].map[18] + 1)) return true;
        if (ruby && putAway.map != (s->mapGroup << 8 | s->mapNum)) putAway.map = s->mapGroup << 8 | s->mapNum, putAway.count = 0;
        if (strcmp(here, STORY[step].map) || !frMap(fr, &at)) return false;
        for (int i = 0; ruby && i < at.warpCount; i++) {
            const char *to = frMapLabel(fr, at.warps[i].group, at.warps[i].num);
            if ((back ? strstr(to, "_Stairs") != NULL : mainFloor(to, STORY[step].map[18] + 1)) && walkTo(fr, &at, s->x, s->y, at.warps[i].x, at.warps[i].y)) return true;
        }
        for (int i = 0; ruby && i < putAway.count; i++)
            if (putAway.steps[i] == step) return true;
        for (int i = 0; i < at.liveCount; i++)
            if (at.live[i].localId == STORY[step].boulder && at.live[i].x == STORY[step].toX && at.live[i].y == STORY[step].toY) {
                if (ruby && putAway.count < 8) putAway.steps[putAway.count++] = step;
                return true;
            }
        return false;
    }
    if (STORY[step].badge) return s->badges >> (STORY[step].badge - 1) & 1;
    if (STORY[step].var) return frVar(fr, STORY[step].var) >= STORY[step].value; /* (at least: a story's var goes on counting up) */
    if (STORY[step].flag) return frFlag(fr, STORY[step].flag);
    if (STORY[step].move) return knows(fr, s, STORY[step].move);
    if (STORY[step].item && !strcmp(STORY[step].item, "TRI-PASS")) return seviiPass(fr); /* (or the Rainbow Pass Celio swaps it for) */
    return frHasItem(fr, frItemId(fr, STORY[step].item));
}

/* Mt. Ember's foot (its two boulders, pushed aside to the pocket behind them) as the story reads it, which is where the bot stands and what it sees:
   a boulder out of the camera's reach (a dozen tiles) isn't on the live map, and off the map there's none to see, so a step done with the boulder in
   place read as not done the moment the bot walked off, and the story, ahead of every hunt, called it back to push them again, and again: run 6 and
   run 4 (LeafGreen, Moltres had, Magmar's 5% grass still wanted) went from the boulders at (16,46) to fish for a Magikarp at Kindle Road, and turned
   round at the map's edge for the boulders, which the game puts back where they started once they're out of sight: ten stalls an hour, each
   session. So a step seen done is done for two game hours wherever the bot is, unless the boulder's in sight and not where it goes (it's
   being pushed, or it's back: the way up is shut again, and the step is on). */
enum { FOOT_PUSHED = 2 * 3600 * 60 };
static bool stepDone(FR *fr, const FRState *s, int step) {
    bool done = stepDoneNow(fr, s, step);
    if (STORY[step].kind != STEP_BOULDER || !STORY[step].map || strcmp(STORY[step].map, "MtEmber_Exterior")) return done;
    static _Thread_local struct { FR *fr; long at[STORY_COUNT]; } seen;
    long f = frFrames(fr);
    if (seen.fr != fr) memset(&seen, 0, sizeof seen), seen.fr = fr;
    if (seen.at[step] && (f < seen.at[step] || f - seen.at[step] >= FOOT_PUSHED)) seen.at[step] = 0; /* (a game loaded from before it, or two hours gone) */
    bool onMap = !strcmp(frMapLabel(fr, s->mapGroup, s->mapNum), "MtEmber_Exterior");
    if (done) {
        if (onMap) seen.at[step] = f;
        return true;
    }
    static _Thread_local FRMap at;
    if (onMap && frMap(fr, &at))
        for (int i = 0; i < at.liveCount; i++)
            if (at.live[i].localId == STORY[step].boulder) { /* in sight, and not done: pushed back or not pushed yet */
                seen.at[step] = 0;
                return false;
            }
    return seen.at[step] != 0;
}

/* A step on the islands only the Rainbow Pass sails to (Four to Seven, and Waterfall from Four's HM07), with no Rainbow Pass
   yet (0x4076 under 5): not done, but passed over for the steps after it (the ones that get it) */
static bool beforeRainbow(FR *fr, int step) {
    const char *map = STORY[step].map, *item = STORY[step].item;
    bool island = (map && (!strncmp(map, "FourIsland", 10) || !strncmp(map, "FiveIsland", 10) || !strncmp(map, "SixIsland", 9) ||
                           !strncmp(map, "SevenIsland", 11))) || (item && !strcmp(item, "HM07"));
    return island && frVar(fr, 0x4076) < 5;
}

/* A story step's own trigger tile (a STEP_GO's, by its scripts' names or how they start), on the map `label`: which step's, or
   -1. Its scene is stepped into on purpose: A through it, so YES to what it asks (the bikers' battles). */
static int storyTrigger(FR *fr, const char *label, uint32_t script) {
    const char *name = frSymName(fr, script);
    size_t n = strlen(label);
    if (!name || strncmp(name, label, n)) return -1;
    for (int k = 0; k < STORY_COUNT; k++)
        for (int t = 0; STORY[k].kind == STEP_GO && STORY[k].map && !strcmp(STORY[k].map, label) && t < 4 && STORY[k].targets[t]; t++)
            if (!strncmp(name + n, STORY[k].targets[t], strlen(STORY[k].targets[t]))) return k;
    return -1;
}

/* The Seagallop, between Vermilion and the Sevii Islands: not in the world (a sailor's list, not a door), so a place no walk
   reaches may be a sail away. Its ports, by the game's numbers for them (SEAGALLOP_*), the tile it sets you down on, and who
   asks where to (Vermilion's pier tiles ask too). */
static const struct { const char *map, *sailor, *name; int x, y; } PORTS[8] = {
    {"VermilionCity", "_EventScript_FerrySailor", "Vermilion", 23, 31}, {"OneIsland_Harbor", "_EventScript_Sailor", "One Island", 8, 5},
    {"TwoIsland_Harbor", "_EventScript_Sailor", "Two Island", 8, 5}, {"ThreeIsland_Harbor", "_EventScript_Sailor", "Three Island", 8, 5},
    {"FourIsland_Harbor", "_EventScript_Sailor", "Four Island", 8, 5}, {"FiveIsland_Harbor", "_EventScript_Sailor", "Five Island", 8, 5},
    {"SixIsland_Harbor", "_EventScript_Sailor", "Six Island", 8, 5}, {"SevenIsland_Harbor", "_EventScript_Sailor", "Seven Island", 8, 5}};
enum { FERRY_OTHER = -2, FERRY_PAGE = 6 }; /* the Rainbow Pass's list: OTHER turns the page; its first page has 6 rows, the second 5 */

/* The ports a port's sailor lists, in the game's order (EventScript_ChooseDestFromIsland's multichoices): Vermilion once Bill's
   brought you home (0x4071 at 4), the other islands, then EXIT (-1); Vermilion's (once the S.S. Anne's sailed, 0x407E at 3),
   the three islands. 0 for none. With the Rainbow Pass (0x4076 at 5) it's two pages (DrawSeagallopDestinationMenu, rows from
   FERRY_PAGE on are the second's): Vermilion to Four Island less this one, OTHER, EXIT; then Five to Seven Island (from Five
   up, Four to Seven) less this one, OTHER, EXIT. */
static int ferryRows(FR *fr, int from, int rows[12]) {
    int n = 0, pass = frVar(fr, 0x4076);
    if (!seviiPass(fr) || (!from && (pass < 1 || frVar(fr, 0x407E) != 3))) return 0;
    if (pass >= 5) {
        for (int page = 0; page < 2; page++) {
            for (int p = page ? (from < 5 ? 5 : 4) : 0, k = 0; k < (page ? 3 : 4); p++)
                if (p != from) rows[n++] = p, k++;
            rows[n++] = FERRY_OTHER, rows[n++] = -1;
        }
        return n;
    }
    if (from > 3) return 0; /* (Four Island and on: only with the Rainbow Pass) */
    if (from && frVar(fr, 0x4071) >= 4) rows[n++] = 0;
    for (int p = 1; p < 4; p++)
        if (p != from) rows[n++] = p;
    rows[n++] = -1;
    return n;
}

/* A way by sea to `destination` (or, kindOf, the nearest map whose label ends so: a Mart), which no walk from here reaches: the
   nearest port with a sailing to one it can be walked to from. Returns the port (r: the way there) and sets the row to choose
   (b->choiceRow, of b->sailRows) and where to (b->sailTo); -1 if there's none, or the ferry's resting (b->ferryRest: a loop, see
   the choice list in decide). Which ports walk there is worked out once a game minute, for each of the last 4 places asked
   after (a side job's check, then the story's, in one plan). */
static int flyer(FR *fr, const FRState *s);
static bool onSevii(FR *fr, int map);
static int seagallop(Bot *b, FR *fr, int here, int x, int y, int destination, const char *kindOf, WorldRoute *r) {
    static _Thread_local struct { FR *fr; int destination; const char *kindOf; long at; int maps[8], goes; } cache[4]; /* goes: bit p,
                                       port p's landing walks there */
    if (!sevii() || frFrames(fr) < b->ferryRest || (destination < 0 && !kindOf)) return -1;
    if (kindOf) destination = -1;
    int slot = 0;
    for (int i = 0; i < 4; i++) {
        if (cache[i].fr == fr && cache[i].destination == destination && cache[i].kindOf == kindOf) { slot = i; break; }
        if (cache[i].at < cache[slot].at) slot = i;
    }
    typeof(cache[0]) *c = &cache[slot];
    if (c->fr != fr || c->destination != destination || c->kindOf != kindOf || frFrames(fr) - c->at > 3600 || frFrames(fr) < c->at) {
        c->fr = fr, c->destination = destination, c->kindOf = kindOf, c->at = frFrames(fr), c->goes = 0;
        FRState st;
        frState(fr, &st);
        bool flies = !kindOf && flyer(fr, &st) >= 0 && !onSevii(fr, destination); /* (landed in Kanto, it flies the rest: run 1 on Kindle
                                       Road saw no way to the Indigo Plateau, Victory Road's boulders walling the walk as the ROM has them) */
        for (int p = 0, g, n; p < 8; p++) {
            WorldRoute t;
            c->maps[p] = frFindMap(fr, PORTS[p].map, &g, &n) ? g << 8 | n : -1;
            if (c->maps[p] >= 0 && ((flies && !onSevii(fr, c->maps[p])) || worldRoute(fr, c->maps[p], PORTS[p].x, PORTS[p].y, 48, ^bool(int map, int area) {
                    return kindOf ? labelEndsWith(fr, map, kindOf) : map == destination;
                }, &t)))
                c->goes |= 1 << p;
        }
    }
    int rows[8][12], count[8], sails = 0; /* sails: bit p, port p has a sailing there */
    for (int p = 0; p < 8; p++) {
        count[p] = c->maps[p] >= 0 ? ferryRows(fr, p, rows[p]) : 0;
        for (int k = 0; k < count[p]; k++) sails |= (rows[p][k] >= 0 && c->goes >> rows[p][k] & 1) << p;
    }
    const int from = sails;
    if (!sails) return -1;
    if (!worldRoute(fr, here, x, y, 48, ^bool(int map, int area) {
            for (int p = 0; p < 8; p++)
                if (map == c->maps[p] && from >> p & 1) return true;
            return false;
        }, r)) { /* a sailing there, but no walk to its port from here (the Indigo Plateau, Victory Road's boulders as the ROM has
                    them): -2, and the port in r->map, to fly to (run 1 stood outside the Plateau wanting Mt. Ember) */
        for (int p = 0; p < 8; p++)
            if (from >> p & 1) return r->map = c->maps[p], -2;
        return -1;
    }
    int port = 0;
    while (port < 7 && c->maps[port] != r->map) port++;
    bool paged = frVar(fr, 0x4076) >= 5;
    for (int k = 0; k < count[port]; k++)
        if (rows[port][k] >= 0 && c->goes >> rows[port][k] & 1) { /* (the second page's: OTHER first, see the choice list) */
            bool second = paged && k >= FERRY_PAGE;
            return b->choiceRow = second ? k - FERRY_PAGE : k, b->sailRows = paged ? (second ? count[port] - FERRY_PAGE : FERRY_PAGE) : count[port],
                   b->sailTo = rows[port][k], port;
        }
    return -1;
}

/* No balls to throw and none to be had now (short of money, or no Mart a walk or a sail away: the Seagallop resting after a
   loop), after the Hall of Fame: worked out as each plan starts (see decide), for legendAside */
static _Thread_local bool ballsOut;

/* In Seafoam with its boulders still to do (after the Hall of Fame, Articuno not caught): nothing else till they're down, since
   leaving puts B3F's back (run 6 went for Zapdos between two, and did B3F's three times over). Victory Road the same, and
   Route 23's north end, till the Plateau's been reached (and then it's flown back to): leaving sets its boulders back (on
   replay, run 6 walked out of 3F for Viridian's PC, to raise a Zubat). */
static bool boulderPuzzleAt(FR *fr, const FRState *s);
/* In one of those, and for two game minutes after it was last so on that map: where the bot stands decides some of what "done" means (past the
   boulders), so a step west of the line read as done and the raise (the living dex's, with dozens of spares) went off for the PC, while the
   story, east of it, came back for the boulders, over and over (run 3, five stalls on Mt. Ember's foot) */
static bool boulderPuzzle(FR *fr, const FRState *s) {
    static _Thread_local struct { FR *fr; int map; long until; } hold;
    bool now = boulderPuzzleAt(fr, s);
    long f = frFrames(fr);
    int map = s->mapGroup << 8 | s->mapNum;
    const char *here = frMapLabel(fr, s->mapGroup, s->mapNum);
    bool positional = !strcmp(here, "MtEmber_Exterior") || !strncmp(here, "MtEmber_SummitPath", 18); /* (where "done" goes by where the bot stands;
                                       not the summit's room: its boulders done, Moltres is next, at once, or the story's next step went off
                                       with the two minutes' hold, to Cerulean Cave over the sea, which put them back: run 6, round and round) */
    if (now) hold.fr = fr, hold.map = map, hold.until = f + 2 * 3600;
    else if (positional && hold.fr == fr && hold.map == map && f < hold.until && f + 2 * 3600 >= hold.until) now = true;
    return now;
}

static bool boulderPuzzleAt(FR *fr, const FRState *s) {
    const char *here = frMapLabel(fr, s->mapGroup, s->mapNum);
    if (frFlag(fr, 0x82C) && !frFlag(fr, 0x2D3) && !had(fr, 144) && !ballsOut && !strncmp(here, "SeafoamIslands_", 15)) return true; /* (with no balls to
                                       throw at it the boulders are set aside, see legendAside: not a puzzle to stay in, or the jobs it keeps back never come) */
    if (!frFlag(fr, 0x82C) && !frFlag(fr, 0x899) && (!strncmp(here, "VictoryRoad_", 12) || plateauFirst(fr, s))) return true;
    bool path = !strncmp(here, "MtEmber_SummitPath", 18); /* (the way between the foot and the summit is part of it: a step on either's boulders not done, the raise for the
                                       living dex went off from there for the PC, and the story came back for them, again and again: run 3) */
    for (int k = 0; ((!strcmp(here, "MtEmber_Summit") && !frFlag(fr, 0x52)) || !strcmp(here, "MtEmber_Exterior") || path) && k < STORY_COUNT; k++) /* Mt.
                                       Ember's summit the same: its boulders before Moltres (the errand walked at Moltres with them
                                       in the way: run 1, "No way through"); and its foot's (stepDone says when they're done), as
                                       between pushes the planner, going by where boulders start, sees the way past them open: run
                                       4's errand for Moltres and its hunt for Magmar walked into the boulder */
        if (STORY[k].kind == STEP_BOULDER && STORY[k].map && (path ? !strncmp(STORY[k].map, "MtEmber_", 8) : !strcmp(STORY[k].map, here)) && !stepDone(fr, s, k)) return true;
    return false;
}

/* A side errand (the rods): the story goes on without it, so one there's no way to from here is left for a while (the
   step's person, in skip) rather than waited on. Run 3 reached the Indigo Plateau before the Old Rod was a step, and with
   no Fly, sat there wanting Vermilion. */
static bool errand(int step) {
    return STORY[step].kind == STEP_TALK && STORY[step].item && (strstr(STORY[step].item, " ROD") || !strcmp(STORY[step].item, "HM02"));
}
static uint32_t errandScript(FR *fr, int step) {
    char script[64];
    snprintf(script, sizeof script, "%s%s", STORY[step].map, STORY[step].targets[0]);
    return frSym(fr, script);
}

/* Past a step, as the story goes: done, or an errand set aside, or a move to teach that's waiting a while */
static bool skipped(const Bot *b, FR *fr, uint32_t script);
static int kantoOwned(FR *fr);
/* After Celio's Rainbow Pass, the story's only use to the Pokédex is Mewtwo (Cerulean Cave opens with the Sapphire): with
   the fleet holding one, those steps wait till this game has all 150 (runs 3 and 4 looped in Ruin Valley, Dotted Hole
   and the Rocket Warehouse for it) */
static bool afterRainbow(FR *fr, int step) {
    static int rainbow = -2, mewtwo = -2;
    if (rainbow == -2) {
        rainbow = mewtwo = -1;
        for (int k = 0; k < STORY_COUNT; k++) {
            if (!strcmp(STORY[k].name, "Sevii · Celio, the Rainbow Pass")) rainbow = k;
            if (!strcmp(STORY[k].name, "Sevii · Cerulean Cave, Mewtwo")) mewtwo = k;
        }
    }
    return rainbow >= 0 && mewtwo > rainbow && step > rainbow && step <= mewtwo;
}

/* A boulder puzzle's steps: the boulders, and Seafoam's last, "the current stopped" (B4F's script sets 0x2D3 on arriving once B3F's are down). */
static bool puzzleStep(int step) { return STORY[step].kind == STEP_BOULDER || (STORY[step].kind == STEP_GO && STORY[step].flag == 0x2D3); }

static bool legendAside(const Bot *b, FR *fr, int step);
static bool storyPast(const Bot *b, FR *fr, const FRState *s, int step) {
    if (frFlag(fr, 0x82C) && afterRainbow(fr, step) && dexFleetHas(150) && kantoOwned(fr) < 150) return true;
    if (stepDone(fr, s, step) || (errand(step) && skipped(b, fr, errandScript(fr, step))) || (STORY[step].kind == STEP_TEACH && frFrames(fr) < b->teachRetry) ||
        beforeRainbow(fr, step) || (frFlag(fr, 0x82C) && skipped(b, fr, 0x80000000u + step)) || /* (a post-game step its stalls set aside) */
        legendAside(b, fr, step)) /* (a legendary's boulders, what they're for set aside: see legendAside) */
        return true;
    /* A boulder after one set aside that isn't done: a puzzle's boulders go in order (and Mt. Ember's foot is the way to its summit),
       so it waits with that one. Mt. Ember's summit, "a boulder up" set aside by two stalls at the foot, was on to "one left", whose
       boulder that one's blocks: Strength, stuck, out and in to put them back, and again, for hours (stuck-06-1-3 to 6) */
    return frFlag(fr, 0x82C) && step > 0 && puzzleStep(step) && STORY[step - 1].kind == STEP_BOULDER && !stepDone(fr, s, step - 1) &&
           storyPast(b, fr, s, step - 1); /* (Seafoam's "current stopped" after B3F's last boulder: waited at B4F for good, its flag never set with the
                                       boulders set aside, run 2 with no balls and ₽508) */
}

/* A stall on something (see decide): counted, and from the second, set aside for 2 game hours, then 4, 6... Post-game runs
   looped on one step for days (Mt. Ember's boulders, the Safari Zone's desk): each stall started its plans over, which
   forgot what the last one had set aside, so it went straight back. */
static void stalledOn(Bot *b, FR *fr, uint32_t key) {
    if (!key) return;
    int at = -1, oldest = 0;
    for (int i = 0; i < 6; i++) {
        if (b->stalled[i].key == key) at = i;
        if (b->stalled[i].until < b->stalled[oldest].until) oldest = i;
    }
    if (at < 0) at = oldest, b->stalled[at].key = key, b->stalled[at].count = 0, b->stalled[at].until = 0;
    if (++b->stalled[at].count >= 2) b->stalled[at].until = frFrames(fr) + (b->stalled[at].count - 1) * 120L * 3600;
}

/* What a stall was on, into the stall memory (stalledOn): the items and trainers it went for since it last got anywhere
   (not the story's own next target before the Hall of Fame), a hunt, and after the Hall of Fame the story step if its goal
   was that step's or nothing else was counted. Both kinds of stall count, the 10-minute one and the 2-minute self-repair:
   run 4 went round Six Island's Center and Mart for the Sapphire, "no way there", with only self-repairs to show for it. */
static void rememberStall(Bot *b, FR *fr) {
    bool counted = false;
    for (int k = 0; k < 2; k++) {
        uint32_t o = b->recentObject[k];
        bool own = false;
        const char *on = o ? frSymName(fr, o) : NULL;
        for (int t = 0; on && b->storyDone < STORY_COUNT && t < 4 && STORY[b->storyDone].targets[t]; t++) own |= strstr(on, STORY[b->storyDone].targets[t]) != NULL;
        if (o && (!own || frFlag(fr, 0x82C))) stalledOn(b, fr, o), counted = true;
    }
    if (b->recentHunt) { /* a hunt in the loop: hunting rests as long (after the Hall of Fame it waits for trades meanwhile) */
        stalledOn(b, fr, 0x40000000u), counted = true;
        for (int i = 0; i < 6; i++)
            if (b->stalled[i].key == 0x40000000u && b->stalled[i].until > b->huntAfter) b->huntAfter = b->stalled[i].until;
    }
    if (frFlag(fr, 0x82C) && b->storyDone < STORY_COUNT && (!counted || !strncmp(b->goal, "Story:", 6)))
        stalledOn(b, fr, 0x80000000u + b->storyDone);
    b->recentObject[0] = b->recentObject[1] = 0, b->recentHunt = false;
}

static int kantoOwned(FR *fr) {
    int n = 0;
    for (int i = 1; i <= DEX_KANTO; i++) n += frOwned(fr, i);
    return n;
}

/* Oak's National Dex scene (see STORY) only does something with One Island visited, 60 owned and the scene ready (0x4050
   at 2): till then that step's not yet, and it's the post-game hunt (or the League again, below). */
static bool notYet(FR *fr, int step) {
    return STORY[step].var == 0x4055 && (frVar(fr, 0x4050) != 2 || !frFlag(fr, 0x89B) || kantoOwned(fr) < 60);
}

/* The League again for the National Dex: the story's at Oak's scene, with all he wants, but the scene's spent (a visit to
   Pallet Town before One Island or 60 owned): only the Hall of Fame readies it again. Ready for all of them first, as for
   a legendary knocked out (see leagueReady). */
static bool dexRematch(const Bot *b, FR *fr, const FRState *s) {
    if (!sevii() || !frFlag(fr, 0x82C) || frFlag(fr, 0x840) || frVar(fr, 0x4050) == 2 || !frFlag(fr, 0x89B) || frFrames(fr) < b->rematchAfter ||
        kantoOwned(fr) < 60)
        return false;
    int step = 0;
    while (step < STORY_COUNT && storyPast(b, fr, s, step)) step++; /* (with rematching off: the League's done) */
    return step < STORY_COUNT && STORY[step].var == 0x4055;
}

/* The League again for its prize money: after the Hall of Fame its trainers are beaten, Sevii's once each, and valuables run
   out; the League pays every time (₽29,100 for the Elite Four and the Champion, more for their rematch teams after Celio's
   machine). Under MONEY_LOW with none to sell (or selling resting after a try that sold none), the League open (shut from the
   National Dex till Celio's machine), and a way back to Kanto (on Sevii, the Seagallop lists Vermilion only once Bill's
   sailed home: 0x4071 at 4). Ready for all of them first, as for the National Dex (see leagueReady: a loss would end the
   run), training till then; but with story still to do (Sevii, whose trainers pay too), that first, unless it's ready now
   (both looked at every 5 game minutes; once it's set off, on till the money's come, or the rematch is put off: see
   planFighter). Run 2, ₽30 and nothing to sell, walked up to the Safari Zone's desk and back for days; runs 4 and 5 were
   down to ₽7,570 and ₽4,162. */
static bool leagueReady(const Bot *b, FR *fr, const FRState *s, int *failing, int *low, int *need);
static bool moneyRematch(Bot *b, FR *fr, const FRState *s) {
    /* OFF (FR_MONEY_REMATCH=1 turns it on, for a test): a loss ends a Hall-of-Fame game (36 real hours of play, run 3's at 120 of the 150), and a
       clear is ₽35,100 less the stock it burns (₽8,000 to ₽33,000), so any loss rate above 0.05% costs more than it pays; replays at Lv 77 lost
       a quarter of them to a fifth. The bag's dead stock sold (see VALUABLES), the cheaper balls (see bestBall) and the Seeker (not built) are
       the money now. */
    static _Thread_local int on = -1;
    if (on < 0) on = getenv("FR_MONEY_REMATCH") != NULL;
    if (!on) return false;
    int here = s->mapGroup << 8 | s->mapNum, money = frMoney(fr);
    if (money < 0 || money > 999999) return b->forMoney; /* (a frame as the save block moves reads nonsense: -1710339082 on run 2's
                                       replay; as it was, rather than the story's steps flipping and what they reset) */
    if (!frFlag(fr, 0x82C) || (frFlag(fr, 0x840) && !frFlag(fr, 0x844)) || b->mission != BOT_PLAY || b->rush || frFrames(fr) < b->rematchAfter ||
        money >= MONEY_LOW || (valuables(fr, NULL) && frFrames(fr) >= b->sellAfter) || (onSevii(fr, here) && frVar(fr, 0x4071) < 4))
        return false;
    if (b->forMoney) return true;
    if (frFrames(fr) - b->moneyReadyAt > 5 * 3600 || frFrames(fr) < b->moneyReadyAt) {
        int step = 0, failing, low, need;
        while (step < STORY_COUNT && storyPast(b, fr, s, step)) step++; /* (with rematching off: the League's done) */
        b->moneyReady = step == STORY_COUNT || notYet(fr, step) || leagueReady(b, fr, s, &failing, &low, &need);
        b->moneyReadyAt = frFrames(fr);
    }
    return b->moneyReady;
}

/* Teaching a TM or HM: to whoever in the party can learn it and gives up the least for it (a free slot, or a move
   that doesn't hit), the strongest of them if that's a tie. Opens START; teachMenus does the rest. -1: no one in the
   party can, so b->pick is someone in the PC who can, to fetch. */
static int teach(Bot *b, FR *fr, const FRState *s, const char *item, const char *move) {
    int tm = frItemId(fr, item) - frItemId(fr, "TM01");
    b->teachMove = 0;
    for (int id = 1; id <= 354 && !b->teachMove; id++) {
        FRMove m;
        if (frMoveInfo(fr, id, &m) && !strcmp(m.name, move)) b->teachMove = id;
    }
    double least = 1e9;
    b->learner = -1;
    for (int i = 0; i < s->partyCount; i++) {
        const FRMon *mon = &s->party[i];
        if (!mon->speciesId || !frCanLearnTM(fr, mon->speciesId, tm)) continue;
        bool room = false; /* a free slot: no move to forget */
        for (int k = 0; k < 4; k++) room |= !mon->moves[k];
        int forget = room ? -1 : teamForget(fr, mon->speciesId, mon->moves, b->teachMove);
        if (!room && forget < 0) /* nothing it'd rather drop: its weakest (never an HM move: the game won't have it) */
            for (int k = 0; k < 4; k++)
                if (!teamHM(mon->moves[k]) && (forget < 0 || teamWorth(fr, mon->speciesId, mon->moves[k]) < teamWorth(fr, mon->speciesId, mon->moves[forget]))) forget = k;
        if (!room && forget < 0) continue; /* all HMs: it can't take another */
        double loss = forget >= 0 ? teamWorth(fr, mon->speciesId, mon->moves[forget]) : 0;
        if (loss < least || (loss == least && mon->level > s->party[b->learner].level)) b->learner = i, b->forget = forget, least = loss;
    }
    if (b->learner < 0) {
        static _Thread_local FRStored st[420];
        int n = frStored(fr, st, 420);
        for (int i = 0; i < n; i++) /* (any box: the PC turns them) */
            if (frCanLearnTM(fr, st[i].speciesId, tm)) {
                b->pick = (TeamPick){true, -1, st[i].box, st[i].slot, st[i].speciesId, st[i].level, st[i].level, 0, ""};
                memcpy(b->pick.name, st[i].species, sizeof b->pick.name);
                b->teamOp = TEAM_FETCH;
                return -1;
            }
        /* no one at all: on with everything else (catching brings one, sooner or later), and try again in half an hour;
           it used to end the run here (run 1, a Bulbasaur team with no one for Surf) */
        snprintf(b->goal, sizeof b->goal, "No one can learn %s yet: catching on", move);
        b->teachRetry = frFrames(fr) + 30 * 3600;
        return press(b, 0, 0, 1, "-");
    }
    b->teaching = true;
    snprintf(b->goal, sizeof b->goal, "Teach %s to %s", move, s->party[b->learner].species);
    because(b, "%s opens the way on", move);
    return press(b, FR_START, 4, 12, "START");
}

/* Healing from the bag rather than walking back to a Pokémon Center: when none is within 2 doors, or there's no leaving
   (Victory Road, the League). A fainted one gets a Revive; then whoever's worst off of those standing (under `at`
   percent) gets the smallest item that makes up what they're missing. In the League, between its rooms, all of it: every
   one fainted revived, every status cured (they carry into the next room: run 5 took Mr. Mime to the Champion asleep and
   Lapras and Exeggutor paralyzed, Awakenings and Parlyz Heals in the bag), whoever's under `at` healed even with one down
   and no Revive, or more hurt than items (run 2's Alakazam faced the Champion at 16% that way), and spent moves topped up
   with an Elixir. */
static bool poisoned(const FRMon *m) { return m->status & 0x88; } /* poison, or bad poison */

/* The bag's cure for a status (as FRMon has it): the item for that one, else a Full Heal, else a Full Restore; 0 if none. */
static int cureFor(FR *fr, uint32_t status) {
    static const struct { const char *item; uint32_t cures; } CURES[7] = {{"AWAKENING", 7}, {"ANTIDOTE", 0x88}, {"BURN HEAL", 0x10}, {"ICE HEAL", 0x20},
                                                                          {"PARLYZ HEAL", 0x40}, {"FULL HEAL", 0xFF}, {"FULL RESTORE", 0xFF}};
    for (int k = 0; k < 7; k++)
        if (status & CURES[k].cures && frHasItem(fr, frItemId(fr, CURES[k].item))) return frItemId(fr, CURES[k].item);
    return 0;
}

/* Its strongest move (by teamWorth) down to half its PP or less: an Elixir's worth (10 more to each). */
static bool ppLow(FR *fr, const FRMon *m) {
    int best = -1;
    double most = 0;
    for (int k = 0; k < 4; k++) {
        double w = m->moves[k] ? teamWorth(fr, m->speciesId, m->moves[k]) : 0;
        if (w > most) most = w, best = k;
    }
    FRMove mv;
    return best >= 0 && frMoveInfo(fr, m->moves[best], &mv) && m->pp[best] * 2 <= mv.pp;
}

/* Between the League's rooms, whoever's under this percent gets healed: near full while the bag's deep (healing there costs
   no turn; in a battle each item gives them a free hit). */
static int leagueHealAt(FR *fr) {
    int heals = healsHeld(fr);
    return heals >= 12 ? 90 : heals >= 6 ? 75 : 60;
}

static bool fieldHeal(Bot *b, FR *fr, const FRState *s, int here, int x, int y, int at) {
    const char *label = frMapLabel(fr, here >> 8, here & 255);
    WorldRoute near;
    bool stuckHere = strstr(label, "VictoryRoad") || strstr(label, "PokemonLeague") || strstr(label, "IndigoPlateau");
    bool league = !strncmp(label, "PokemonLeague_", 14); /* (all of it: see above) */
    int revive = frHasItem(fr, frItemId(fr, "REVIVE")) ? frItemId(fr, "REVIVE") : frHasItem(fr, frItemId(fr, "MAX REVIVE")) ? frItemId(fr, "MAX REVIVE") : 0;
    int cure = frHasItem(fr, frItemId(fr, "ANTIDOTE")) ? frItemId(fr, "ANTIDOTE") : frHasItem(fr, frItemId(fr, "FULL HEAL")) ? frItemId(fr, "FULL HEAL") : 0;
    bool sick = false; /* poisoned: the bag even with a Center near (it can faint on the way) */
    int standing = 0;
    for (int i = 0; i < s->partyCount; i++) sick |= s->party[i].hp > 0 && poisoned(&s->party[i]), standing += s->party[i].speciesId && s->party[i].hp > 0;
    bool centerNear = !stuckHere && worldRoute(fr, here, x, y, 2, ^bool(int map, int area) { return labelEndsWith(fr, map, "_PokemonCenter_1F"); }, &near);
    bool last = standing <= 1; /* the last one standing: if it goes down on the way (a trainer who spots it, poison), it's a
                                  blackout, and that restarts the game */
    if ((!healsHeld(fr) && !revive && !cure && !league) || (!sick && centerNear))
        return false;
    for (int i = 0; cure && i < s->partyCount; i++) /* poisoned: it loses HP as it walks, and can faint of it (run 2's Squirtles,
                                                      60 games running, walking to Viridian's Center after a Weedle) */
        if (s->party[i].hp > 0 && poisoned(&s->party[i])) {
            b->healing = b->healCure = true, b->healItem = cure, b->healTarget = i, b->healFrom = s->party[i].hp;
            return true;
        }
    for (int i = 0; revive && i < s->partyCount; i++) /* a fainted one first, with a Revive */
        if (s->party[i].speciesId && s->party[i].hp == 0) {
            b->healing = true, b->healItem = revive, b->healTarget = i, b->healFrom = 0;
            return true;
        }
    for (int i = 0; league && i < s->partyCount; i++) { /* any status, with whatever cures it */
        int item = s->party[i].hp > 0 && s->party[i].status ? cureFor(fr, s->party[i].status) : 0;
        if (item) {
            b->healing = b->healCure = true, b->healItem = item, b->healTarget = i, b->healFrom = s->party[i].hp;
            return true;
        }
    }
    int target = -1, needy = 0, held = 0, down = 0, item = 0;
    for (int i = 0; i < s->partyCount; i++) {
        down += s->party[i].speciesId && s->party[i].hp == 0;
        int need = poisoned(&s->party[i]) && at < 75 && (!centerNear || last) ? 75 : at; /* (poisoned with no cure, a walk from a
                                       Center or the last one up: it loses HP with every few steps) */
        if (s->party[i].hp > 0 && s->party[i].hp * 100 < s->party[i].maxHp * need) {
            needy++;
            if (target < 0 || s->party[i].hp * s->party[target].maxHp < s->party[target].hp * s->party[i].maxHp) target = i;
        }
    }
    for (int k = 0; k < HEAL_KINDS; k++) held += frItemCount(fr, frItemId(fr, HEALS[k]));
    /* The bag only if it'll do: one fainted with no Revive, or more hurt than there are items, and it's off to a Center
       anyway after (a Potion on Caterpie, then the Center for Metapod), so straight there, items kept. In the League there's
       no Center to go to: whatever there is. */
    if (target >= 0 && (league || (!down && held >= needy) || poisoned(&s->party[target]) || last)) {
        int missing = s->party[target].maxHp - s->party[target].hp;
        for (int k = 0; k < HEAL_KINDS && !item; k++)
            if (frHasItem(fr, frItemId(fr, HEALS[k])) && HEALS_HP[k] >= missing) item = frItemId(fr, HEALS[k]);
        for (int k = HEAL_KINDS - 1; k >= 0 && !item; k--) /* none makes it all up: the strongest there is */
            if (frHasItem(fr, frItemId(fr, HEALS[k]))) item = frItemId(fr, HEALS[k]);
    }
    if (item) {
        b->healing = true, b->healItem = item, b->healTarget = target, b->healFrom = s->party[target].hp;
        return true;
    }
    int elixir = frHasItem(fr, frItemId(fr, "MAX ELIXIR")) ? frItemId(fr, "MAX ELIXIR") : frHasItem(fr, frItemId(fr, "ELIXIR")) ? frItemId(fr, "ELIXIR") : 0;
    for (int i = 0; league && elixir && i < s->partyCount; i++) /* (run 2's Alakazam was down to Psybeam against Lance, two Elixirs kept) */
        if (s->party[i].hp > 0 && ppLow(fr, &s->party[i])) {
            b->healing = b->healPP = true, b->healItem = elixir, b->healTarget = i, b->healFrom = frItemCount(fr, elixir);
            return true;
        }
    return false; /* (only a Revive, and no one's fainted) */
}

/* START, BAG, the Items pocket, the item, USE, the Pokémon; once its HP's up, B back out of it all. */
static int healMenus(Bot *b, FR *fr, const FRState *s, const FRMenu *mu) {
    bool none = b->healTarget < 0; /* an item used on no one (a Repel): done once there's one fewer */
    bool done = none || b->healPP ? frItemCount(fr, b->healItem) < b->healFrom /* (an Elixir: one fewer) */
              : b->stoneFrom ? b->healTarget >= s->partyCount || s->party[b->healTarget].speciesId != b->stoneFrom || !frHasItem(fr, b->healItem)
              : b->healCure ? b->healTarget >= s->partyCount || !s->party[b->healTarget].status || !frHasItem(fr, b->healItem)
              : b->healTarget >= s->partyCount || s->party[b->healTarget].hp > b->healFrom || !frHasItem(fr, b->healItem);
    if (done) b->stoneFrom = 0, b->stoneAt = -100000; /* (a stone: work out the next; healCure stays till the menus are closed) */
    char name[16];
    frItemName(fr, b->healItem, name);
    b->activity = BOT_HEAL;
    snprintf(b->goal, sizeof b->goal, done ? "Close the menus" : "Use a %s%s%s", name, none ? "" : " on ", none ? "" : s->party[b->healTarget].species);
    if (done) return press(b, FR_B, 4, 12, "B");
    switch (mu->menu) {
    case FR_MENU_START:
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_START_BAG) return pickRow(b, mu->cursor, i, "BAG");
        break;
    case FR_MENU_BAG: {
        int pocket, index, slot = frBagSlot(fr, 0, b->healItem);
        if (!frBagCursor(fr, &pocket, &index) || slot < 0) break;
        if (pocket != 0) return press(b, FR_LEFT, 4, 12, "left");
        return pickRow(b, index, slot, name);
    }
    case FR_MENU_ITEM_ACTIONS: return pickRow(b, mu->cursor, 0, "USE");
    case FR_MENU_PARTY: return pickRow(b, mu->cursor, b->healTarget, s->party[b->healTarget].species);
    case FR_MENU_NONE: return press(b, FR_A, 4, 12, "A"); /* its message */
    }
    return press(b, FR_B, 4, 12, "B");
}

/* START, BAG, the Key Items pocket, the rod, USE: the bag closes and the line goes out (facing the water: see FISH). */
static int rodMenus(Bot *b, FR *fr, const FRMenu *mu) {
    static const char *rods[3] = {"OLD ROD", "GOOD ROD", "SUPER ROD"};
    const char *rod = rods[b->huntHow >= DEX_OLD_ROD && b->huntHow <= DEX_SUPER_ROD ? b->huntHow - DEX_OLD_ROD : 0];
    b->activity = BOT_HUNT;
    snprintf(b->goal, sizeof b->goal, "Get the %s out of the bag", rod);
    switch (mu->menu) {
    case FR_MENU_START:
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_START_BAG) return pickRow(b, mu->cursor, i, "BAG");
        break;
    case FR_MENU_BAG: {
        int pocket, index, slot = frBagSlot(fr, 1, frItemId(fr, rod));
        if (!frBagCursor(fr, &pocket, &index) || slot < 0) break;
        if (pocket != 1) return press(b, pocket < 1 ? FR_RIGHT : FR_LEFT, 4, 12, pocket < 1 ? "right" : "left");
        return pickRow(b, index, slot, rod);
    }
    case FR_MENU_ITEM_ACTIONS:
        if (noFish.b != b) memset(&noFish, 0, sizeof noFish), noFish.b = b;
        noFish.usedAt = frFrames(fr); /* (USE: if the line doesn't go out, the game refused it here: see noFish) */
        return pickRow(b, mu->cursor, 0, "USE");
    case FR_MENU_NONE: return press(b, 0, 0, 4, "wait"); /* between screens */
    }
    b->fishing = false; /* not where it should be: out, and try again from the field */
    return press(b, FR_B, 4, 12, "B");
}

/* START, BAG, the Key Items pocket, the TM Case, USE, the TM or HM, USE, the learner, and a move to forget if it has
   four; then B back out of it all. */
/* The move the evolution scene's learner forgets for the one it's learning (teamForget: never an HM, which the game won't let go: "HM
   moves can't be forgotten now", and the cursor stayed on Strength for good, run 5's Charmeleon turned Charizard learning Wing Attack,
   its choice from the battle before), -1 if none's worth it. Decided afresh at the move-select screen, as the scene asks: the battle's
   choice (b->forget) is from another Pokémon and another move. Outside the scene it leaves what's chosen. */
static void evolutionForget(Bot *b, FR *fr, const FRState *s) {
    int move = 0, who = frEvolutionLearner(fr, &move);
    if (who >= 0 && who < s->partyCount && move) b->forget = teamForget(fr, s->party[who].speciesId, s->party[who].moves, move);
}

static int teachMenus(Bot *b, FR *fr, const FRState *s, const FRMenu *mu, const char *item, const char *move) {
    bool done = knows(fr, s, move);
    b->activity = BOT_TEAM;
    snprintf(b->goal, sizeof b->goal, done ? "Close the menus" : "Teach %s to %s", move, b->learner >= 0 ? s->party[b->learner].species : "?");
    if (done) return press(b, FR_B, 4, 12, "B");
    switch (mu->menu) {
    case FR_MENU_START:
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_START_BAG) return pickRow(b, mu->cursor, i, "BAG");
        break;
    case FR_MENU_BAG: {
        int pocket, index, slot = frBagSlot(fr, 1, frItemId(fr, "TM CASE"));
        if (!frBagCursor(fr, &pocket, &index) || slot < 0) break;
        if (pocket != 1) return press(b, pocket < 1 ? FR_RIGHT : FR_LEFT, 4, 12, pocket < 1 ? "right" : "left");
        return pickRow(b, index, slot, "TM CASE");
    }
    case FR_MENU_ITEM_ACTIONS:
    case FR_MENU_TM_ACTIONS: return pickRow(b, mu->cursor, 0, "USE");
    case FR_MENU_TM_CASE: { /* its row: the HMs come first, then the TMs, each by number */
        int first = frItemId(fr, "TM01"), mine = frItemId(fr, item), hm = first + 50, row = 0;
        for (int id = first; id < first + 58; id++)
            if (frBagSlot(fr, 3, id) >= 0 && ((id >= hm) == (mine >= hm) ? id < mine : id >= hm)) row++;
        return pickRow(b, mu->cursor, row, item);
    }
    case FR_MENU_PARTY:
        if (mu->battle || b->learner < 0) break;
        return pickRow(b, mu->cursor, b->learner, s->party[b->learner].species);
    case FR_MENU_REPLACE_MOVE: return b->forget >= 0 ? press(b, FR_A, 4, 12, "YES") : press(b, FR_B, 4, 12, "NO");
    case FR_MENU_FORGET_MOVE: {
        evolutionForget(b, fr, s);
        int target = b->forget >= 0 ? b->forget : 4;
        if (mu->cursor != target) return press(b, mu->cursor < target ? FR_DOWN : FR_UP, 4, 8, mu->cursor < target ? "down" : "up");
        return press(b, FR_A, 4, 16, "A");
    }
    }
    return press(b, FR_B, 4, 12, "B");
}

/* The area (see world.h) where a story target stands on its map, from the ROM's layout: a person or a sign-like thing.
   0 if it can't tell, and then anywhere on the map will do. */
typedef struct { int count, area[4]; } Areas;

/* The areas a story target is reached from: its own tile's, or, on a blocked one (a sign, Snorlax lying across the
   road), each beside it: only one side of Snorlax is the near one. */
static Areas scriptArea(FR *fr, int map, uint32_t want);
static Areas targetArea(FR *fr, int map, const char *label, const char *target) {
    char script[96];
    snprintf(script, sizeof script, "%s%s", label, target);
    return scriptArea(fr, map, frSym(fr, script));
}
static Areas scriptArea(FR *fr, int map, uint32_t want) { /* (by its script's address) */
    static _Thread_local FRMap m;
    Areas out = {0};
    int tiles[8][2], count = 0;
    if (map < 0 || !want || !frMapAt(fr, map >> 8, map & 255, &m)) return out;
    for (int i = 0; i < m.templateCount && !count; i++)
        if (m.templates[i].script == want) tiles[count][0] = m.templates[i].x, tiles[count++][1] = m.templates[i].y;
    for (int i = 0; i < m.signCount && count < 8; i++) /* a sign may cover several tiles (a card-key door) */
        if (m.signs[i].script == want) tiles[count][0] = m.signs[i].x, tiles[count++][1] = m.signs[i].y;
    for (int t = 0; t < count; t++) {
        int x = tiles[t][0], y = tiles[t][1], own = worldArea(fr, map, x, y, false);
        for (int d = -1; d < 4; d++) {
            int a = d < 0 ? own : own ? 0 : worldArea(fr, map, x + DX[d], y + DY[d], false), k = 0;
            while (k < out.count && out.area[k] != a) k++;
            if (a && k == out.count && out.count < 4) out.area[out.count++] = a;
        }
    }
    return out;
}

/* Strength: the first move of a shortest way to get a boulder (local id, at bx, by) onto (tx, ty) or into the hole there,
   from the player at (px, py), on the live map: breadth-first over where the player and the boulder are. Walking into
   it pushes it a tile (the player stays put) if the tile past it is open floor on its level with nothing on it, or a
   hole; everything else placed on the map is a wall, and so are doors. Returns the direction, -1 if there's no way. */
static int boulderMove(const FRMap *m, const Bot *b, int id, int px, int py, int bx, int by, int tx, int ty, bool *push) {
    /* (over the whole map where it's 2048 tiles or less, as every floor of Victory Road and Seafoam is; on a bigger one a
       window round the player, the boulder and where it goes, as wide as fits: a whole big map's every pair of places is too
       many, and Mt. Ember's 57x54 outside was refused outright. A window only 10 tiles wide moved with the player: on
       Victory Road 3F, from (15,3) it cut off the stairs at (4,12), the only way round to the boulder by the hole, and from
       (14,3) it didn't, so it was stuck on the one tile and on its way on the next, and run 6 stepped between them for four
       days) */
    int w = m->width, found = -1, x0 = 0, x1 = 0, y0 = 0, y1 = 0, ww = 0, wh = 0, n = 0;
    for (int margin = m->width + m->height; margin >= 0; margin--) {
        x0 = fmax(0, fmin(px, fmin(bx, tx)) - margin), x1 = fmin(w - 1, fmax(px, fmax(bx, tx)) + margin);
        y0 = fmax(0, fmin(py, fmin(by, ty)) - margin), y1 = fmin(m->height - 1, fmax(py, fmax(by, ty)) + margin);
        ww = x1 - x0 + 1, wh = y1 - y0 + 1, n = ww * wh;
        if (n <= 2048) break;
    }
    if (n > 2048 || px < x0 || py < y0) return -1;
    /* An arrow mat (0x62-0x65: east, west, north, south) only sends you off when you press its way while on it: the
       player can cross one. Other doors, never. */
    int (^arrow)(int) = ^int(int i) { int v = m->behavior[i]; return v == 0x62 ? 3 : v == 0x63 ? 2 : v == 0x64 ? 1 : v == 0x65 ? 0 : -1; };
    bool (^other)(int, int, bool) = ^bool(int x, int y, bool walking) { /* someone or something else there, or a door */
        for (int i = 0; i < m->liveCount; i++)
            if (m->live[i].x == x && m->live[i].y == y && m->live[i].localId != id) return true;
        for (int i = 0; i < m->warpCount; i++) { /* (a warp on plain floor is only where a hole drops you: Seafoam B2F's (29,8),
                                                   on the second boulder's way to its hole) */
            int v = m->behavior[y * w + x];
            if (m->warps[i].x == x && m->warps[i].y == y && ((v >= 0x60 && v <= 0x6F) || v == 0x71) && !(walking && arrow(y * w + x) >= 0)) return true;
        }
        return avoided(b, x, y);
    };
    bool (^floor)(int, int, bool) = ^bool(int x, int y, bool walking) {
        return x >= x0 && y >= y0 && x <= x1 && y <= y1 && !m->wall[y * w + x] && !m->water[y * w + x] && !other(x, y, walking);
    };
    int (^cell)(int, int) = ^int(int x, int y) { return (y - y0) * ww + x - x0; }; /* window cell; its map tile is gx/gy below */
    uint8_t *first = calloc((size_t)n * n, 1); /* 1 + the first move's direction, + 4 if it pushed */
    int *queue = malloc(sizeof(int) * (size_t)n * n), head = 0, tail = 0, start = cell(px, py) * n + cell(bx, by);
    first[start] = 0xFF, queue[tail++] = start;
    while (head < tail && found < 0) {
        int c = queue[head++], p = c / n, q = c % n, ppx = x0 + p % ww, ppy = y0 + p / ww, qx0 = x0 + q % ww, qy0 = y0 + q / ww;
        int gp = ppy * w + ppx, gq = qy0 * w + qx0;
        for (int d = 0; d < 4; d++) {
            int x = ppx + DX[d], y = ppy + DY[d], nq = q, np;
            if (x < x0 || y < y0 || x > x1 || y > y1) continue;
            np = cell(x, y);
            if (np == q) { /* a push */
                int qx = x + DX[d], qy = y + DY[d], t = qy * w + qx;
                bool hole = qx >= x0 && qy >= y0 && qx <= x1 && qy <= y1 && m->behavior[t] == 0x66;
                if (!hole && (!floor(qx, qy, false) || !frLevels(m->elevation[gq], m->elevation[t]))) continue;
                nq = cell(qx, qy), np = p;
            } else if (!floor(x, y, true) || arrow(gp) == d || !frCanStep(m->behavior[gp], m->behavior[y * w + x], d) ||
                       !frLevels(m->elevation[gp], m->elevation[y * w + x]))
                continue;
            int next = np * n + nq;
            if (first[next]) continue;
            first[next] = first[c] == 0xFF ? 1 + d + 4 * (nq != q) : first[c];
            if (nq == cell(tx, ty)) { found = next; break; }
            queue[tail++] = next;
        }
    }
    int move = found >= 0 ? first[found] - 1 : -1;
    if (getenv("FR_DEBUG_ROUTE")) fprintf(stderr, "boulder %d at (%d,%d) to (%d,%d) from (%d,%d): %d states, move %d\n", id, bx, by, tx, ty, px, py, tail, move); /* DEBUG */
    free(first), free(queue);
    if (move >= 0) *push = move >= 4;
    return move >= 0 ? move % 4 : -1;
}

/* The Pokémon Mansion's statues all flip one switch (flag 0x26C) that opens some ways and shuts others on every floor,
   so its way through was solved ahead: in, 2F's statue to off, up to 3F, its statue to on, down a hole to 1F, the stairs
   to B1F, (24,29) to off and (27,5) to on for the Secret Key; out, (27,5) to off and (24,29) to on, and up and out.
   With no way to where it's going: the furthest of those floors it can reach, or, on it, its statue, if the switch
   isn't as the way needs it there. Each press changes the world's plan. */
static bool inMansion(FR *fr, int map) { return map >= 0 && !strncmp(frMapLabel(fr, map >> 8, map & 255), "PokemonMansion_", 15); }

static bool mansionStatue(FR *fr, int map, int px, int py, bool leaving, int *x, int *y) { /* (px, py: where the player stands;
                                       leaving: for somewhere outside, a Center or a Mart, the key or not) */
    const char *label = frMapLabel(fr, map >> 8, map & 255);
    if (!inMansion(fr, map)) return false;
    bool on = frFlag(fr, 0x26C), key = frHasItem(fr, frItemId(fr, "SECRET KEY"));
    if (!strcmp(label + 15, "2F") && on && !key) return *x = 2, *y = 16, true;
    if (!strcmp(label + 15, "3F") && !on && !key) return *x = 12, *y = 5, true;
    if (strcmp(label + 15, "B1F")) return false;
    key |= leaving; /* (B1F's way out is the same with the key or without: run 6 stood beside the key, its lead fainted, for a
                       Center, and the way in said there was nothing to press, "No way through" for hours) */
    /* On, B1F's stairs (34,29) and the Secret Key's room (its ball at (5,7)) are on either side of it: with the one it wants
       on its side already, there's nothing to press, and whatever's in the way isn't the switch. (Runs 3 and 4 had pressed
       (24,29) on for the way out, then stood under it for (27,5), out of reach across the floor, the planner not seeing the
       switch had moved.) */
    int own = worldArea(fr, map, px, py, true);
    if (on && own && own == worldArea(fr, map, key ? 34 : 5, key ? 29 : 7, true)) return false;
    bool far = key ? on : !on; /* (27,5): off to on on the way in, back off on the way out */
    return *x = far ? 27 : 24, *y = far ? 5 : 29, true;
}

/* The level of a map's wild Pokémon (in the grass), on average. */
static int wildLevel(FR *fr, int map) {
    FRWild there[16];
    int n = frWild(fr, map >> 8, map & 255, FR_LAND, there, 16), sum = 0, of = 0;
    for (int i = 0; i < n; i++) sum += there[i].percent * (there[i].minLevel + there[i].maxLevel) / 2, of += there[i].percent;
    return of ? sum / of : 0;
}

/* Somewhere with wild Pokémon to train on: land encounters, and not the Safari Zone (no EXP there, and $500 a trip), nor
   Pokémon Tower without the Silph Scope (ghosts that can't be fought: every battle's a run). */
static bool trainingGround(FR *fr, int map) {
    FRWild any[16];
    const char *label = frMapLabel(fr, map >> 8, map & 255);
    return frWild(fr, map >> 8, map & 255, FR_LAND, any, 16) > 0 && !strstr(label, "SafariZone") && !(ghostsHidden && strstr(label, "PokemonTower"));
}

/* Who to raise for the Pokédex: of the party and the box the PC opens on, the one that evolves (by leveling) into a
   species not yet owned for the least EXP. Haunter from a Gastly beats finding a Haunter. Only if it's worth it where
   the bot is: the EXP it needs should come from RAISE_BATTLES wild battles in the grass at hand (wild: map), at its
   Pokémon's levels; one that can't fight them (no attack, or far below them) switches out and gets half. After the Hall of
   Fame the fleet's comes first, whatever it costs: one of what this run makes for it by raising (dexProvide: a Nidorina, which no
   run held, from its Nidoran♀, where nothing raised a Pokédex's evolution another run owned, to wait for a loan no run could
   make); and never one the fleet keeps as it is (its last of a kind a run lacks, dexKeepOne: an Ivysaur raised for the runs
   lacking one isn't raised on into a Venusaur). */
enum { RAISE_BATTLES = 12 };
static bool raiseCandidate(FR *fr, const FRState *s, int wild, int keep, int cap, TeamPick *out) { /* keep: a species already being raised:
                                                                                     that one, whatever it costs */
    static _Thread_local FRStored stored[420];
    FRWild there[16];
    int count = frStored(fr, stored, 420), kinds = wild >= 0 ? frWild(fr, wild >> 8, wild & 255, FR_LAND, there, 16) : 0;
    double perBattle = 0, wildLevel = 0; /* a wild battle's EXP there, on average (base EXP x level / 7), and its level */
    for (int i = 0; i < kinds; i++) {
        FRSpecies sp;
        frSpeciesInfo(fr, there[i].species, &sp);
        double at = (there[i].minLevel + there[i].maxLevel) / 2.0;
        perBattle += there[i].percent / 100.0 * sp.expYield * at / 7, wildLevel += there[i].percent / 100.0 * at;
    }
    uint32_t best = UINT32_MAX;
    memset(out, 0, sizeof *out);
    bool post = frFlag(fr, 0x82C);
    if (perBattle <= 0 && !keep && !post) return false; /* (after the Hall of Fame, grass or not: it goes to some) */
    int from = 0, how = 0, fleet = post ? dexProvide(fr, &from, &how) : 0; /* (the fleet's: raised from `from`) */
    for (int pass = fleet && how == DEX_PROVIDE_RAISE ? 0 : 1; pass < 2 && !out->found; pass++)
    for (int i = 0; i < s->partyCount + count; i++) {
        bool party = i < s->partyCount;
        const FRStored *st = party ? NULL : &stored[i - s->partyCount];
        int species = party ? s->party[i].speciesId : st->speciesId, level = party ? s->party[i].level : st->level, into; /* (any box:
                                                                                                 the PC turns them) */
        int at = frEvolution(fr, species, &into);
        if (pass == 0 && (!at || frNational(fr, species) != from || (party && eggIn(fr, i))))
            continue; /* (the fleet's: one of those it can spare, on its way up to what no run holds) */
        if (pass == 1 && (!at || at > cap || (keep && species != keep) || (party && eggIn(fr, i)) ||
                          (post && livingOn(fr) ? !livingMakes(fr, frNational(fr, species)) /* (the living dex: a spare of one the plan evolves into
                                       what's still to get, see living.h) */
                                                : (frOwned(fr, frNational(fr, into)) || dexFleetHas(frNational(fr, into)) ||
                                                   (frNational(fr, into) > 151 && kantoOwned(fr) < 150) || (post && dexKeepOne(fr, frNational(fr, species)))))))
            continue; /* (not past the cap; nor into what another run has: that comes by trade; nor an egg, that can't fight; nor into a
                         Johto one till the Kanto 150 are done: run 4 raised Sentret, Ledyba, Spinarak and Natu after the Hall of Fame, the story
                         untouched; nor the fleet's last of a kind a run lacks) */
        FRSpecies sp;
        frSpeciesInfo(fr, species, &sp);
        uint32_t exp = at > level ? frExperience(fr, sp.growth, at) - frExperience(fr, sp.growth, level) : 0;
        const int *moves = party ? s->party[i].moves : st->moves;
        bool fights = false;
        for (int k = 0; k < 4; k++) fights |= moves[k] && teamWorth(fr, species, moves[k]) > 0;
        double share = fights && level + 5 >= wildLevel ? 1 : 0.5;
        /* too long a job here and now; after the Hall of Fame it's the main one left, so however long it takes (run 5's Pidgey,
           Lv 3 to 18 for Pidgeotto, was too long by four times the battles, and its Champion sat in a Pokémon Center) */
        if (exp >= best || (!keep && !post && exp > RAISE_BATTLES * perBattle * share)) continue;
        best = exp;
        *out = (TeamPick){true, party ? i : -1, party ? 0 : st->box, party ? 0 : st->slot, species, level, at, exp, ""};
        memcpy(out->name, party ? s->party[i].species : st->species, sizeof out->name);
    }
    return out->found;
}

/* The next gym still to beat (a STORY index), or -1. */
static int nextGym(FR *fr, const FRState *s) {
    for (int i = 0; i < STORY_COUNT; i++)
        if (STORY[i].kind == STEP_GYM && !stepDone(fr, s, i)) return i;
    return -1;
}

/* A gym step's leader (or Elite Four member): their trainer id, beaten or not. */
static int storyTrainer(FR *fr, int step) {
    char script[64];
    snprintf(script, sizeof script, "%s%s", STORY[step].map, STORY[step].targets[0]);
    int t = frTrainerId(fr, frSym(fr, script));
    return t > 0 ? t : frScriptTrainer(fr, frSym(fr, script));
}

/* The trainer someone's script battles, wherever in it: frTrainerId reads only how it starts, and Mt. Ember's grunts
   fight from a branch (once Celio's asked for the Ruby), so beaten they were talked to again and again. -1: none. */
static int talkTrainer(FR *fr, uint32_t script) {
    __block int t = frTrainerId(fr, script);
    if (t <= 0) frScriptEach(fr, script, ^(uint32_t a, int op) {
            int id = frRead(fr, a + 2, 2);
            if (op == 0x5C && t <= 0 && frRead(fr, a + 1, 1) <= 9 && id > 0 && id < 743) t = id;
        });
    return t;
}

/* A lesson about a trainer: the one of theirs that beat an earlier run (its species), and what would have answered it. */
static int lostTo(const Bot *b, int trainer, int *answer) {
    for (int i = 0; i < b->lostCount; i++)
        if (b->lostTo[i][0] == trainer) return answer ? *answer = b->lostTo[i][2] : 0, b->lostTo[i][1];
    return 0;
}

/* The rivals on the road, by the story step they come before, and the scene that has them (its trigger's script: who it
   is follows the starter). */
static const struct { const char *before, *trigger; } ROAD[] = {
    {"Vermilion Gym · Lt. Surge", "CeruleanCity_EventScript_RivalTriggerMid"},
    {"Vermilion Gym · Lt. Surge", "SSAnne_2F_Corridor_EventScript_RivalTriggerMid"},
    {"Fuchsia Gym · Koga", "PokemonTower_2F_EventScript_RivalTriggerDown"},
    {"Saffron Gym · Sabrina", "SilphCo_7F_EventScript_RivalTriggerTop"},
    {"Elite Four · Lorelei", "Route22_EventScript_LateRivalTriggerMid"},
};

/* The trainers ahead: the next gym's leader, then the rivals on the road there not yet beaten (up to 4 in all). */
static int trainersAhead(FR *fr, int gym, int trainers[4]) {
    int ahead = 0;
    trainers[ahead++] = storyTrainer(fr, gym);
    for (int r = 0; r < (int)(sizeof ROAD / sizeof ROAD[0]) && ahead < 4; r++) {
        int step = 0, t = frScriptTrainer(fr, frSym(fr, ROAD[r].trigger));
        while (step < STORY_COUNT && strcmp(STORY[step].name, ROAD[r].before)) step++;
        if (t > 0 && !frTrainerBeaten(fr, t) && step <= gym) trainers[ahead++] = t;
    }
    return ahead;
}

/* The six for the road to the next gym (team.h's teamChoose) from the party and every PC box: whoever beats the leader
   best (or before the League, the Elite Four and the Champion: the strongest that wins), everyone sized up at the fight's
   level (fightLevel: not a ceiling, there's no level cap), someone for each field move the way needs (Cut, Surf, Strength),
   and after the Hall of Fame a spare: one that evolves by level into a species the Pokédex lacks (the least EXP away; none
   before, nothing's raised just for the Pokédex till then). Worked out again when the badges, the party or the PC change.
   True if one of them's in the PC: b->fetch, the highest such; storeSpecies and storeLevel, who in the party makes room:
   only one at most SWAP_GAP levels above it, since nothing grinds it up after (a Lv 18 Charmeleon stored for a Lv 3 Pikachu
   left a team of Lv 3-12 for Mt. Moon, and a blackout). A swap that hasn't gone through in 3 game minutes is let be till
   something changes. */
enum { SWAP_GAP = 5 };
static int fightLevel(FR *fr, const FRState *s);
static int leagueTrainers(const Bot *b, FR *fr, int trainers[5]);

/* Whether the party could do without one of its own (out) for another (incoming, a species): each field move it knows that
   the story keeps someone knowing (an HM in the bag: its teaching step fetches a learner from the PC otherwise, and round
   the PC it goes) another one knows, or can learn (it's taught, as the story's step does). */
static bool spareFromField(FR *fr, const FRState *s, int out, int incoming) {
    static const char *HM[6] = {"HM01", "HM02", "HM03", "HM04", "HM06", "HM07"};
    static const int MOVE[6] = {15, 19, 57, 70, 249, 127};
    for (int h = 0; h < 6; h++) {
        int item = frItemId(fr, HM[h]), tm = item - frItemId(fr, "TM01");
        bool knows = false, other = false;
        for (int k = 0; k < 4; k++) knows |= s->party[out].moves[k] == MOVE[h];
        if (!knows || !frHasItem(fr, item)) continue;
        other = incoming > 0 && frCanLearnTM(fr, incoming, tm);
        for (int i = 0; i < s->partyCount && !other; i++)
            if (i != out && s->party[i].speciesId) {
                for (int k = 0; k < 4; k++) other |= s->party[i].moves[k] == MOVE[h];
                other |= frCanLearnTM(fr, s->party[i].speciesId, tm);
            }
        if (!other) return false;
    }
    return true;
}

static bool swapFor(Bot *b, FR *fr, const FRState *s, int gym) {
    static _Thread_local FRStored stored[420];
    static _Thread_local FRMon have[426];
    int count = frStored(fr, stored, 420), n = 0, out[6], keep = -1, hms[5] = {15, 57, 70}; /* Cut, Surf, Strength, and Fly once it has
                                                                                         HM02, Rock Smash once HM06 */
    int hmCount = 3;
    if (frHasItem(fr, frItemId(fr, "HM02"))) hms[hmCount++] = 19;
    if (frHasItem(fr, frItemId(fr, "HM06"))) hms[hmCount++] = 249;
    uint32_t key = (uint32_t)(s->badges * 7919 + count * 31 + gym), least = UINT32_MAX;
    for (int i = 0; i < s->partyCount; i++) key = key * 31 + (uint32_t)(s->party[i].speciesId * 128 + s->party[i].level);
    if (key == b->sixKey) return b->sixSwap = b->sixSwap && frFrames(fr) - b->sixAt < 3 * 3600;
    for (int i = 0; i < s->partyCount; i++) have[n++] = s->party[i];
    for (int i = 0; i < count; i++) {
        FRMon *m = &have[n++];
        memset(m, 0, sizeof *m);
        m->speciesId = stored[i].speciesId, m->level = stored[i].level;
        memcpy(m->moves, stored[i].moves, sizeof m->moves), memcpy(m->species, stored[i].species, sizeof m->species);
    }
    for (int i = 0; i < n && frFlag(fr, 0x82C); i++) { /* the spare (after the Hall of Fame) */
        int into, at = frEvolution(fr, have[i].speciesId, &into);
        FRSpecies sp;
        if (!at || frOwned(fr, frNational(fr, into)) || !frSpeciesInfo(fr, have[i].speciesId, &sp)) continue;
        uint32_t exp = at > have[i].level ? frExperience(fr, sp.growth, at) - frExperience(fr, sp.growth, have[i].level) : 0;
        if (exp < least) least = exp, keep = i;
    }
    int answer = 0;
    lostTo(b, storyTrainer(fr, gym), &answer);
    for (int i = 0; i < n && answer > 0; i++) /* ...unless a lesson says what answers this leader: that, or what grows into it */
        for (int sp = have[i].speciesId, d = 0, into; sp && d < 3 && answer > 0; d++, sp = frEvolution(fr, sp, &into) ? into : 0)
            if (sp == answer) keep = i, answer = -1;
    int keeps[4], keepCount = 0;
    if (keep >= 0) keeps[keepCount++] = keep;
    bool league = STORY[gym].map && !strncmp(STORY[gym].map, "PokemonLeague_", 14);
    int trainers[5], ahead = league ? leagueTrainers(b, fr, trainers) : trainersAhead(fr, gym, trainers);
    int chosen = teamChoose(fr, have, n, s->partyCount, trainers, ahead, fightLevel(fr, s), hms, hmCount, keeps, keepCount, NULL, out), fetch = -1, store = -1;
    bool in[6] = {0};
    for (int c = 0; c < chosen; c++) {
        if (out[c] < s->partyCount) in[out[c]] = true;
        else if (fetch < 0 || have[out[c]].level > have[fetch].level) fetch = out[c];
    }
    for (int i = 0; i < s->partyCount; i++) { /* (not one just taken out for something else, to teach or evolve or train: the six put
                                              it back, that took it out again, and on round the PC) */
        if (!in[i] && !(s->party[i].speciesId == b->tookSpecies && frFrames(fr) - b->tookAt < 20 * 3600) &&
            (fetch < 0 || spareFromField(fr, s, i, have[fetch].speciesId)) && (store < 0 || s->party[i].level < s->party[store].level))
            store = i;
    }
    b->sixKey = key, b->sixAt = frFrames(fr);
    b->sixSwap = fetch >= 0 && (s->partyCount < 6 || (store >= 0 && s->party[store].level <= have[fetch].level + SWAP_GAP));
    if (b->sixSwap) {
        const FRStored *st = &stored[fetch - s->partyCount];
        b->fetch = (TeamPick){true, -1, st->box, st->slot, st->speciesId, st->level, st->level, 0, ""};
        memcpy(b->fetch.name, st->species, sizeof b->fetch.name);
        b->storeSpecies = store >= 0 ? s->party[store].speciesId : 0, b->storeLevel = store >= 0 ? s->party[store].level : 0;
    }
    return b->sixSwap;
}

/* Sized up with the team plan (team.h): ready if the party, healed, would beat their team with an answer for each of
   theirs and HP to spare (half its HP against one that beat an earlier run), luck against it too: a blackout starts the
   game over, so every trainer's fight is a near-certain win before it starts. If not, who's to train for them, and to
   what level (teamTrainee: one of them, or the bench grown together, whichever's the least EXP; no level cap). If nothing
   gets it there, not ready (the one that comes closest trains, as far as it goes). Run 6 (LeafGreen, Charmander) went into
   Brock with Charmeleon at the old cap of 16, Metapod 4 and Spearow 8, a team that won on averages but not with luck
   against it, and lost (19 timings of 24 win). */
static bool readyAgainst(const Bot *b, FR *fr, const FRState *s, int trainer, TeamPick *trainee) {
    int tough = lostTo(b, trainer, NULL);
    if (teamTrainee(fr, s, trainer, 100, tough, trainee)) return trainee->need <= s->party[trainee->partySlot].level;
    return false;
}

/* Ready for a trainer whose scene starts on a step (a rival), as for any trainer. Worked out again when the party
   changes, and now and then. */
static bool ambushReady(Bot *b, FR *fr, const FRState *s, int trainer) {
    int party = s->party[0].speciesId * 8 + s->partyCount;
    if (b->ambushFor != trainer || b->ambushParty != party || frFrames(fr) - b->ambushAt > 1800) {
        b->ambushReady = readyAgainst(b, fr, s, trainer, &b->ambushPick);
        b->ambushFor = trainer, b->ambushParty = party, b->ambushAt = frFrames(fr);
    }
    return b->ambushReady || b->rush;
}

/* The level the next gym's fight is at: its leader's top level + 2 (their team as the ROM has it; the same in both games), 0
   once the 8 badges are in. Not a ceiling (there's no level cap: training is only as far as readiness asks): what the six
   for the road (teamChoose) and the team's wants (teamAnswer) size everyone up at, raised to it as the bot would raise
   them, so one from the PC or the wild counts for what it'd be by the fight. */
static int fightLevel(FR *fr, const FRState *s) {
    int gym = nextGym(fr, s), species[6], levels[6], top = 0;
    if (gym < 0 || !STORY[gym].badge) return 0;
    for (int i = 0, n = frTrainerParty(fr, storyTrainer(fr, gym), species, levels); i < n; i++) top = levels[i] > top ? levels[i] : top;
    return top ? top + 2 : 0;
}

/* Who leads into the road's trainers while no one's training for the gym (see open): the lowest, so the EXP on the way
   evens the team out (it stays first for the wild ones after). One that can't knock things out itself still leads:
   whoever comes in for it shares the EXP. */
static int roadLead(const FRState *s) {
    int low = -1;
    for (int i = 0; i < s->partyCount; i++)
        if (s->party[i].speciesId && s->party[i].hp > 0 && (low < 0 || s->party[i].level < s->party[low].level)) low = i;
    return low;
}

/* The story's catching (the user's rule: before the Hall of Fame, only what makes the team stronger for the fights ahead,
   never what another run has): of the wild ones open now (wild, odds: likeliest first, with the moves they'd know), not in
   the Pokédex, not another run's, not of a family we hold, the one that adds most to the party against the trainers ahead
   (team.h's teamCatchGain: the next gym's leader, the rivals on the road to it and the gym after, and one waiting by the
   road; everyone raised to their top level), by at
   least STORY_GAIN. A rare one counts for less (a long hunt): of those within 3/4 of the best, the likeliest met. One at a
   time: once it's caught the party's weighed again with it. One hunted for STORY_HUNT frames all told and not caught is
   let go till the next gym, and after STORY_TOTAL of hunting for it nothing more is (see storyHunting). Up to
   STORY_CANDIDATES weighed, likeliest first (more than the first routes ever have open). Worked out again when the party's species, the wild ones open, the fleet's or the gym change
   (not every level: they're weighed at the trainers' top level). Returns its national number, 0 for none. */
enum { STORY_GAIN = 5, STORY_HUNT = 20 * 3600, STORY_TOTAL = 45 * 3600, STORY_CANDIDATES = 24 };
static _Thread_local struct {
    FR *fr;
    uint32_t key;
    int want, gym, total, dropCount, hunted[DEX_KANTO + 1]; /* frames spent hunting each (and all told) since the gym changed */
    bool dropped[DEX_KANTO + 1], hunting;                    /* let go till the next gym; hunting at the last look */
    long at;
    int count, species[STORY_CANDIDATES], odds[STORY_CANDIDATES]; /* the candidates (national), their best odds open now, */
    double gain[STORY_CANDIDATES];                                 /* and what each adds (teamCatchGain) */
} story;

/* As the team's wants are looked at (every 2 seconds on the overworld): the frames since the last look, battles and all,
   count against the want if the bot was hunting then or is now. Kept per species, so a want that flips with where the bot
   is (Rattata here, Spearow there) doesn't start its clock again; STORY_TOTAL all told and nothing more's hunted till the
   next gym. A game started again (the frames gone back): all forgotten. */
static void storyHunting(Bot *b, FR *fr) {
    long now = frFrames(fr);
    bool hunting = b->activity == BOT_HUNT || b->activity == BOT_CATCHING;
    if (story.fr == fr && now < story.at) story.fr = NULL; /* (storyCatch starts afresh) */
    if (story.fr == fr && story.want > 0 && story.want <= DEX_KANTO && now > story.at && (hunting || story.hunting)) {
        int spent = (int)(now - story.at < 2 * STORY_HUNT ? now - story.at : 2 * STORY_HUNT);
        story.hunted[story.want] += spent, story.total += spent;
    }
    story.at = now, story.hunting = hunting;
    if (story.want > 0 && story.want <= DEX_KANTO && story.hunted[story.want] > STORY_HUNT) /* (too long: let go) */
        story.dropped[story.want] = true, story.dropCount++, story.want = 0, story.key = 0;
    if (story.want > 0 && story.total > STORY_TOTAL) story.dropCount++, story.want = 0, story.key = 0; /* (all told: see storyCatch) */
}

static int storyCatch(FR *fr, const FRState *s, const FRMon *have, int haveCount, const FRMon *wild, const int *odds, int w, int gym,
                      const int *trainers, int ahead) {
    if (story.fr != fr || story.gym != gym) {
        long at = story.fr == fr ? story.at : frFrames(fr);
        memset(&story, 0, sizeof story);
        story.fr = fr, story.gym = gym, story.at = at;
    }
    if (story.total > STORY_TOTAL) return story.want = 0; /* (hunted long enough for this gym: on with the story) */
    uint32_t key = (uint32_t)gym * 2654435761u + (uint32_t)s->partyCount;
    for (int i = 0; i < s->partyCount; i++) key = key * 31 + s->party[i].speciesId;
    for (int i = 0; i < w; i++) key = key * 31 + (uint32_t)wild[i].speciesId * 2 + dexFleetHas(wild[i].speciesId);
    for (int k = 0; k < ahead; k++) key = key * 31 + (uint32_t)trainers[k];
    key = key * 31 + (uint32_t)story.dropCount + 1;
    if (key != story.key) { /* the candidates and what each adds, weighed again */
        int level = 0, held[426], heldCount = 0;
        story.key = key, story.count = 0;
        for (int k = 0; k < ahead; k++) {
            int species[6], levels[6];
            for (int j = 0, m = frTrainerParty(fr, trainers[k], species, levels); j < m; j++) level = levels[j] > level ? levels[j] : level;
        }
        for (int i = 0; i < haveCount && heldCount < 426; i++) held[heldCount++] = dexFamily(fr, frNational(fr, have[i].speciesId));
        FRMon cands[STORY_CANDIDATES];
        for (int i = 0; i < w && story.count < STORY_CANDIDATES; i++) { /* (wild's species are national numbers: Kanto's are the game's own) */
            int sp = wild[i].speciesId, fam = dexFamily(fr, sp);
            bool skip = dexFleetHas(sp) || frOwned(fr, sp);
            for (int k = 0; k < heldCount && !skip; k++) skip = held[k] == fam;
            skip |= sp > 0 && sp <= DEX_KANTO && story.dropped[sp];
            if (!skip) cands[story.count] = wild[i], story.species[story.count] = sp, story.odds[story.count++] = odds[i];
        }
        memset(story.gain, 0, sizeof story.gain);
        if (story.count && ahead && level) teamCatchGain(fr, s, cands, story.count, trainers, ahead, level, story.gain);
    }
    /* The pick, from where the bot is: of those within 3/4 of the best, one met here first (a Rattata on Route 4, not Route 1's
       50% from the far side of Mt. Moon: run 2 wanted Pidgey there, with its rival waiting), else the likeliest anywhere */
    FRWild here[16];
    int n = frWild(fr, s->mapGroup, s->mapNum, FR_LAND, here, 16), pick = 0, most = -1;
    double value[STORY_CANDIDATES], best = 0;
    for (int i = 0; i < story.count; i++) {
        value[i] = story.gain[i] * (story.odds[i] >= 10 ? 1 : 0.5 + story.odds[i] / 20.0);
        if (story.gain[i] >= STORY_GAIN && value[i] > best) best = value[i];
    }
    for (int i = 0; i < story.count; i++) {
        int near = 0;
        for (int k = 0; k < n; k++) near += frNational(fr, here[k].species) == story.species[i] ? here[k].percent : 0;
        int rank = near * 1000 + story.odds[i];
        if (story.gain[i] >= STORY_GAIN && value[i] >= best * 0.75 && rank > most) most = rank, pick = story.species[i];
    }
    for (int i = 0; i < story.count; i++) /* the want so far kept while it's still among those (walking Route 2 to Route 22 it
                                             flipped Caterpie, Mankey, Caterpie... and caught both: a new game's Charmander) */
        if (story.species[i] == story.want && story.gain[i] >= STORY_GAIN && value[i] >= best * 0.75) pick = story.want;
    return story.want = pick;
}

/* What the team wants that the Pokédex lacks (dex.h's `team`, so caught now, rare or not): an HM's learner when no one we
   have can learn it, and the story's catch (storyCatch). Worked out again when the badges, the party, the PC or the
   Pokédex change. */
static void teamWants(Bot *b, FR *fr, const FRState *s) {
    static _Thread_local struct { FR *fr; uint32_t key; long at; } seen;
    static _Thread_local FRStored stored[420];
    static _Thread_local FRMon have[426];
    if (seen.fr == fr && frFrames(fr) >= seen.at && frFrames(fr) - seen.at < 120) return; /* (looked at every 2 seconds) */
    seen.at = frFrames(fr);
    storyHunting(b, fr);
    int gym = nextGym(fr, s), count = frStored(fr, stored, 420), n = 0;
    uint32_t key = (uint32_t)(s->badges * 7919 + count * 31 + gym) * 131;
    for (int i = 0; i < s->partyCount; i++) key = key * 31 + (uint32_t)(s->party[i].speciesId * 128 + s->party[i].level);
    for (int i = 1; i <= DEX_KANTO; i++) key = key * 3 + frOwned(fr, i);
    static const char *HMS[4] = {"HM01", "HM02", "HM03", "HM04"}; /* Cut, Fly, Surf, Strength */
    for (int h = 0; h < 4; h++) key = key * 2 + frHasItem(fr, frItemId(fr, HMS[h]));
    key = key * 31 + (uint32_t)story.dropCount; /* (a story catch let go: weighed again) */
    key = key * 31 + (uint32_t)(b->ambush > 0 && !frTrainerBeaten(fr, b->ambush) ? b->ambush : 0); /* (a rival waiting: see below) */
    key = key * 31 + (uint32_t)(s->mapGroup << 8 | s->mapNum); /* (the story's catch is picked from where the bot is) */
    for (int sp = 1; sp <= DEX_KANTO; sp++) key = key * 3 + dexFleetHas(sp); /* (another run caught one: not hunted now) */
    if (seen.fr == fr && seen.key == key) return;
    seen.fr = fr, seen.key = key;
    bool team[DEX_SPECIES] = {0};
    if (gym < 0) return dexTeam(team);
    for (int i = 0; i < s->partyCount; i++) have[n++] = s->party[i];
    for (int i = 0; i < count; i++) {
        FRMon *m = &have[n++];
        memset(m, 0, sizeof *m);
        m->speciesId = stored[i].speciesId, m->level = stored[i].level;
        memcpy(m->moves, stored[i].moves, sizeof m->moves);
    }
    FRMon wild[DEX_KANTO];
    int odds[DEX_KANTO], w = 0;
    for (int sp = 1, level; sp <= DEX_KANTO; sp++) { /* the wild ones open, likeliest first */
        int p = frOwned(fr, sp) ? 0 : dexOpenWild(fr, sp, &level), i = w;
        if (!p) continue; /* (any level: there's no cap) */
        for (; i > 0 && odds[i - 1] < p; i--) wild[i] = wild[i - 1], odds[i] = odds[i - 1];
        wild[i] = (FRMon){.speciesId = sp, .level = level}, odds[i] = p, w++;
        teamWildMoves(fr, sp, level, wild[i].moves);
    }
    for (int h = 0; h < 4; h++) { /* an HM in the bag that no one we have can learn: every wild one open that can (the nearest
                                     gets caught), even if another run has it (run 2: a tree outside Lt. Surge's gym, no one for
                                     Cut, and every Cut learner was the fleet's) */
        int item = frItemId(fr, HMS[h]), tm = item - frItemId(fr, "TM01");
        bool can = !frHasItem(fr, item);
        for (int i = 0; i < n && !can; i++) can = frCanLearnTM(fr, have[i].speciesId, tm);
        for (int i = 0; i < w && !can; i++) team[wild[i].speciesId] |= frCanLearnTM(fr, wild[i].speciesId, tm);
    }
    int trainers[4], ahead = trainersAhead(fr, gym, trainers);
    bool listed = b->ambush <= 0 || frTrainerBeaten(fr, b->ambush);
    for (int k = 0; k < ahead && !listed; k++) listed = trainers[k] == b->ambush;
    if (!listed) /* a rival waiting by the road with no walking away (run 1's Ivysaur, alone at Lv 23, met Cerulean's before
                    Misty: trainersAhead has him for Lt. Surge) first */
        memmove(trainers + 1, trainers, (ahead < 4 ? ahead : 3) * sizeof *trainers), trainers[0] = b->ambush, ahead = ahead < 4 ? ahead + 1 : 4;
    int after = gym + 1, later[4];
    while (after < STORY_COUNT && STORY[after].kind != STEP_GYM) after++;
    for (int k = 1, m = after < STORY_COUNT ? trainersAhead(fr, after, later) : 0; k < m && ahead < 4; k++) { /* ...and those on the road
                                       to the gym after it (they're met on the way as often as not), weighed ahead of time */
        bool dup = false;
        for (int j = 0; j < ahead; j++) dup |= trainers[j] == later[k];
        if (!dup) trainers[ahead++] = later[k];
    }
    int want = storyCatch(fr, s, have, n, wild, odds, w, gym, trainers, ahead);
    if (want > 0 && want < DEX_SPECIES) team[want] = true;
    dexTeam(team);
}

/* The gym's fighter (b->pick) still training for it: it leads meanwhile. Tests (rush) fight as the team stands. */
static bool training(const Bot *b, const FRState *s) {
    return !b->rush && b->pick.found && b->pick.partySlot >= 0 && b->pick.partySlot < s->partyCount && s->party[b->pick.partySlot].level < b->pick.need;
}

/* Someone in the party put first (b->opener, TEAM_LEAD): to open a fight, or to train for one. */
static void lead_(Bot *b, const FRState *s, int i, const char *against) {
    b->opener = (TeamPick){true, i, 0, 0, s->party[i].speciesId, s->party[i].level, s->party[i].level, 0, ""};
    memcpy(b->opener.name, s->party[i].species, sizeof b->opener.name);
    b->opening = true, b->teamOp = TEAM_LEAD, b->activity = BOT_TEAM;
    snprintf(b->goal, sizeof b->goal, "Put %s first in the party", s->party[i].species);
    because(b, "%s is up against %s next", s->party[i].species, against);
}

/* A ready trainer's scene on the way ahead (b->sceneFor) other than this one: theirs comes first, so this one's opener waits.
   Else each puts its own first in turn, for ever. */
static bool sceneFirst(const Bot *b, FR *fr, int trainer) {
    return b->sceneFor > 0 && b->sceneFor != trainer && !frTrainerBeaten(fr, b->sceneFor) && frFrames(fr) - b->sceneAt < 1800;
}

/* Before a trainer's fight: whoever the plan (team.h) sends out first against their first leads; against one that needn't
   be won at all costs, the one in training (b->pick) instead, or else the road's lead (roadLead), if the plan with it
   out first still wins with no one down: its EXP. Worked out again when the party changes, and now and then. True if
   that's someone else: it's put first (b->opener, TEAM_LEAD). */
static bool open(Bot *b, FR *fr, const FRState *s, int trainer, const char *name) {
    uint32_t party = s->partyCount; /* who's in it, in any order (putting the opener first isn't a change: run 5's plan against Lance
                                       opened with Lapras with Exeggutor first, and with Exeggutor with Lapras first, for hours) */
    for (int i = 0; i < s->partyCount; i++) party += ((uint32_t)(s->party[i].speciesId * 128 + s->party[i].level) * 2 + (s->party[i].hp > 0)) * 2654435761u;
    if (trainer <= 0) return false;
    if (b->openFor != trainer || b->openParty != party || frFrames(fr) - b->openAt > 1800) {
        TeamPlan plan;
        bool must = mustWin(fr, trainer);
        teamPlan(fr, s, trainer, 101, -1, &plan);
        b->openFor = trainer, b->openParty = party, b->openAt = frFrames(fr); /* openSlot: the opener's species (it's found by that) */
        b->openSlot = plan.lead >= 0 && plan.lead < s->partyCount ? s->party[plan.lead].speciesId : 0;
        int t = training(b, s) ? b->pick.partySlot : roadLead(s);
        if (!must && t >= 0 && t < s->partyCount && s->party[t].hp > 0) {
            teamPlan(fr, s, trainer, 101, t, &plan);
            if (plan.win && !plan.fainted) b->openSlot = s->party[t].speciesId;
        }
    }
    int i = -1;
    for (int k = 0; k < s->partyCount && i < 0; k++)
        if (b->openSlot && s->party[k].speciesId == b->openSlot && s->party[k].hp > 0) i = k;
    if (i <= 0) return false;
    lead_(b, s, i, name);
    because(b, "The plan against %s opens with %s", name, s->party[i].species);
    return true;
}

/* Why b->pick trains: for the next fight, or to keep the team together. */
static void whyTrain(Bot *b, const char *name, int need, const char *leader, const char *tail) {
    if (b->pick.band) because(b, "%s is furthest behind: the team comes up together, to Lv %d", name, need);
    else because(b, "%s at Lv %d would get the team ready for %s%s", name, need, leader, tail);
}

/* Who trains for a gym's leader (b->pick), worked out again when the party changes, and now and then: whoever'd get the
   team ready for them for the least EXP (teamTrainee: with HP to spare and luck against it), one that can knock things
   out itself first, or the bench grown together if that's less; no level cap. If nothing gets it there, the one that
   comes closest, as far as it goes, then it's worked out again: a fight it'd only win on averages waits (Charmeleon at
   16 beats Brock with 13% to spare, and lost to him at 5 timings of 24). No one once it's ready as it stands. It leads
   while it trains; once it's there, the plan's opener leads into the fight (see open). The rest of the team's EXP comes
   from the road (roadLead), not a grind: raising the whole six before every gym kept a new game from Brock's badge for
   400k frames. */
/* A rematch with the League (after the Hall of Fame: it brings back a legendary knocked out) goes ahead only when the plan
   beats each of the Elite Four with no one down, and everyone's within 4 levels of the Champion's (who has no plan of its
   own here): a loss would end the run (run 6's replays, without, lost to Bruno and to the Champion). failing: the first it
   doesn't beat; low: else, the lowest under that level (need). */
static int trainerTop(FR *fr, int trainer) { /* their strongest's level */
    int species[6], levels[6], top = 0;
    for (int i = 0, n = trainer > 0 ? frTrainerParty(fr, trainer, species, levels) : 0; i < n; i++) top = levels[i] > top ? levels[i] : top;
    return top;
}

/* Who a League step battles now: after Celio's machine (0x844) the Elite Four's and the Champion's scripts battle their rematch
   teams instead (Lv 70s), so the strongest of the script's battles then (the Champion's three, by starter, all counted); else
   the first's, as the story has it */
static int leagueTrainer(FR *fr, int step) {
    int first = storyTrainer(fr, step);
    if (!frFlag(fr, 0x844)) return first;
    char script[64];
    snprintf(script, sizeof script, "%s%s", STORY[step].map, STORY[step].targets[0]);
    __block int best = first, bestTop = trainerTop(fr, first);
    frScriptEach(fr, frSym(fr, script), ^(uint32_t a, int op) {
        int id = frRead(fr, a + 2, 2), top;
        if (op == 0x5C && frRead(fr, a + 1, 1) <= 9 && id > 0 && id < 743 && (top = trainerTop(fr, id)) > bestTop) best = id, bestTop = top;
    });
    return best;
}

/* The Champion this run battles: the rival's team has their starter, the one that beats the player's (Charizard against
   Bulbasaur, Venusaur against Squirtle, Blastoise against Charmander); after Celio's machine (0x844), the rematch team. The
   story has the Champion as a scene (STEP_GO), not a gym, so readiness never planned for them: runs 4 and 6 lost there. */
static int championTrainer(const Bot *b, FR *fr) {
    static const int ACE[3] = {6, 3, 9};
    int base = frFlag(fr, 0x844) ? 739 : 438; /* TRAINER_CHAMPION_REMATCH_*, TRAINER_CHAMPION_FIRST_* */
    for (int id = base; id < base + 3; id++) {
        int species[6], levels[6];
        for (int i = 0, n = frTrainerParty(fr, id, species, levels); i < n; i++)
            if (species[i] == ACE[b->starter % 3]) return id;
    }
    return base;
}

/* Ready for a League rematch after the Hall of Fame, where a loss ends the game: the plan beats each of them and the Champion,
   and all six are at least their strongest + 2 (it was the Champion's level - 4, with no plan for the Champion: runs 4 and 6
   lost to the Champion and started over) */
static bool leagueReady(const Bot *b, FR *fr, const FRState *s, int *failing, int *low, int *need) {
    *failing = 0, *low = -1, *need = 0;
    for (int k = 0; k < STORY_COUNT; k++) {
        if (STORY[k].kind != STEP_GYM || !STORY[k].map || strncmp(STORY[k].map, "PokemonLeague_", 14)) continue;
        int t = leagueTrainer(fr, k), top = trainerTop(fr, t);
        if (top + 2 > *need) *need = top + 2;
        if (t > 0 && !*failing && !teamWins(fr, s, t, lostTo(b, t, NULL))) *failing = t;
    }
    int champion = championTrainer(b, fr), top = trainerTop(fr, champion);
    if (top + 2 > *need) *need = top + 2;
    if (!*failing && !teamWins(fr, s, champion, lostTo(b, champion, NULL))) *failing = champion;
    for (int i = 0; i < s->partyCount; i++) /* (and the lowest even when one's failing: who to train if the plan has no one) */
        if (s->party[i].speciesId && s->party[i].level < *need && (*low < 0 || s->party[i].level < s->party[*low].level)) *low = i;
    return !*failing && *low < 0;
}

/* The League the first time: everyone at least the level (team.h's teamFloor) at which the plan beats each of the Elite Four
   and the Champion, healed, with no one down, HP to spare (TEAM_SPARE), and still with no one down when luck goes against
   it, each fight with LEAGUE_BAG Full Restores of the stock it goes in with (see leagueNeed; fewer if the bag and the money
   won't run to them). A blackout starts the game over, so there's no ceiling and no time limit: in only when it wins all
   five with margin. It was the plan with no margin, three Full Restores a fight, up to the Champion's strongest + 5 and 20
   game hours at most: run 3 (FireRed, Charmander) went in with Lapras 55, Parasect 56, Exeggutor 55, Gyarados 54, Golem 56
   and Charizard 56, spent every Revive and healing item on the Elite Four, came to the Champion with Parasect fainted, and
   lost to Pidgeot (2 timings of 14 win from the battle's start). The team comes up together, the lowest first. Worked out
   again as levels change (planFighter). */
enum { LEAGUE_BAG = 2 };
static int leagueFloor(const Bot *b, FR *fr, const FRState *s) {
    int trainers[5], tough[5], count = 0;
    for (int k = 0; k < STORY_COUNT && count < 4; k++)
        if (STORY[k].kind == STEP_GYM && STORY[k].map && !strncmp(STORY[k].map, "PokemonLeague_", 14))
            trainers[count] = leagueTrainer(fr, k), tough[count] = lostTo(b, trainers[count], NULL), count++;
    trainers[count] = championTrainer(b, fr), tough[count] = lostTo(b, trainers[count], NULL), count++;
    int money = frMoney(fr) - leagueKeep(fr), heals = leagueHas(fr, NULL) + (money > 0 ? money / 3000 : 0), bag[LEAGUE_BAG];
    for (int k = 0; k < LEAGUE_BAG; k++) bag[k] = 1999;
    return teamFloor(fr, s, trainers, tough, count, 100, TEAM_SPARE, bag, heals / count < LEAGUE_BAG ? heals / count : LEAGUE_BAG);
}

int botLeagueFloor(Bot *b, FR *fr) { /* for tests */
    FRState s;
    frState(fr, &s);
    return leagueFloor(b, fr, &s);
}

static int leagueTrainers(const Bot *b, FR *fr, int trainers[5]) { /* the Elite Four's and the Champion's, as fought now */
    int count = 0;
    for (int k = 0; k < STORY_COUNT && count < 4; k++)
        if (STORY[k].kind == STEP_GYM && STORY[k].map && !strncmp(STORY[k].map, "PokemonLeague_", 14)) trainers[count++] = leagueTrainer(fr, k);
    trainers[count++] = championTrainer(b, fr);
    return count;
}

static void planFighter(Bot *b, FR *fr, const FRState *s, int step) {
    bool there = b->pick.found && b->pick.partySlot >= 0 && b->pick.partySlot < s->partyCount && s->party[b->pick.partySlot].level >= b->pick.need;
    uint32_t party = s->partyCount; /* who's in it, in any order: putting the pick first isn't a change (run 5 put Fearow first for
                                       Lorelei, which made Lapras the pick, which put Fearow back, for an hour) */
    for (int i = 0; i < s->partyCount; i++) party += (uint32_t)s->party[i].speciesId * 2654435761u;
    if (step == b->pickGym && b->pickParty == (int)party && frFrames(fr) - b->pickAt <= 20 * 3600 && !there) { /* (and for 20
                                       game minutes: worked out again, two as good can trade places) */
        int at = -1; /* where it is now (it was put first: run 5 kept putting Lapras first, already first, by where it had been): of two
                        the same, the one nearest its level (run 4's Fearows, 37 and 33: the 37 was found for the 33, already first) */
        for (int i = 0; b->pick.found && b->pick.partySlot >= 0 && i < s->partyCount; i++)
            if (s->party[i].speciesId == b->pick.species && s->party[i].level >= b->pick.level && (at < 0 || s->party[i].level < s->party[at].level)) at = i;
        if (at >= 0) b->pick.partySlot = at;
        return;
    }
    int leader = storyTrainer(fr, step), tough = lostTo(b, leader, NULL);
    if (rematching && strncmp(frMapLabel(fr, s->mapGroup, s->mapNum), "PokemonLeague_", 14)) { /* a rematch: ready for all of them first
                                       (a loss would end the run): see leagueReady */
        int failing, low, need;
        memset(&b->pick, 0, sizeof b->pick), b->pick.partySlot = -1;
        if (!leagueReady(b, fr, s, &failing, &low, &need)) {
            if (failing > 0) teamTrainee(fr, s, failing, 100, lostTo(b, failing, NULL), &b->pick), b->pick.found = b->pick.partySlot >= 0;
            if (!b->pick.found && low >= 0) {
                const FRMon *m = &s->party[low];
                b->pick = (TeamPick){true, low, 0, 0, m->speciesId, m->level, need, 0, "", true};
                memcpy(b->pick.name, m->species, sizeof b->pick.name);
            }
            if (!b->pick.found) b->rematchAfter = frFrames(fr) + 30 * 3600, rematching = false; /* no one to train for it: not yet */
        }
        b->pickAt = frFrames(fr), b->pickGym = step, b->pickParty = (int)party;
        return;
    }
    if (!strncmp(frMapLabel(fr, s->mapGroup, s->mapNum), "PokemonLeague_", 14)) { /* in the League there's no training: it fights
                            with what it has (run 4 waited in Lance's room to raise Alakazam), and a loss is a lesson */
        memset(&b->pick, 0, sizeof b->pick), b->pick.partySlot = -1;
        return;
    }
    if (STORY[step].map && !strncmp(STORY[step].map, "PokemonLeague_", 14)) { /* the League, the first time: see leagueFloor */
        int floor = leagueFloor(b, fr, s), low = -1;
        for (int i = 0; i < s->partyCount; i++)
            if (s->party[i].speciesId && s->party[i].level < floor && (low < 0 || s->party[i].level < s->party[low].level)) low = i;
        const FRMon *m = &s->party[low >= 0 ? low : 0]; /* (no one under it: ready, the lead at its level) */
        b->pick = (TeamPick){true, low >= 0 ? low : 0, 0, 0, m->speciesId, m->level, low >= 0 ? floor : m->level, 0, "", low >= 0};
        memcpy(b->pick.name, m->species, sizeof b->pick.name);
        b->pickAt = frFrames(fr), b->pickGym = step, b->pickParty = (int)party;
        return;
    }
    teamTrainee(fr, s, leader, 100, tough, &b->pick);
    /* nothing gets it ready: the one that comes closest trains as far as it goes, then it's worked out again (a blackout starts
       the game over: a fight it'd only win on averages waits) */
    if (!b->pick.found && b->pick.partySlot >= 0 && b->pick.need > b->pick.level) b->pick.found = true;
    /* (No balanced-team band any more, no one kept within 8 levels of the strongest whatever the fight ahead: with no cap the
       strongest only climbs, and the band had the bench grinding. From the same three new games' Brock saves, with it Mt.
       Moon came at 200k-340k frames, without it at 60k. Readiness grows the bench where that's the cheaper way to a sure
       win, and the League's floor brings everyone up together.) */
    b->pickAt = frFrames(fr), b->pickGym = step, b->pickParty = (int)party;
}

/* A sign-like event with that script on the map: where it is, and the side (FR_SOUTH...) it's used from, 0 for any. */
static int signSide(const FRMap *m, int i) {
    static const int sides[5] = {0, FR_SOUTH, FR_NORTH, FR_WEST, FR_EAST}; /* kind 1: the player faces north, from below */
    return m->signs[i].kind < 5 ? sides[m->signs[i].kind] : 0;
}

static bool findSign(const FRMap *m, uint32_t script, int *x, int *y, int *side) {
    for (int i = 0; script && i < m->signCount; i++)
        if (m->signs[i].script == script && m->signs[i].kind < 5) return *x = m->signs[i].x, *y = m->signs[i].y, *side = signSide(m, i), true;
    return false;
}

static bool skipped(const Bot *b, FR *fr, uint32_t script) {
    for (int i = 0; i < 8; i++)
        if (b->skip[i] == script && frFrames(fr) < b->skipUntil[i]) return true;
    for (int i = 0; script && i < 6; i++)
        if (b->stalled[i].key == script && frFrames(fr) < b->stalled[i].until) return true;
    return false;
}

/* The nearest item ball or trainer of a kind still to do, and the way there. */
/* An item ball whose bag pocket is full (42 kinds in Items), with none of it there to add to: "no more room", and the ball
   stays (run 3 picked up Cerulean Cave's Nugget over and over) */
static bool noRoom(FR *fr, const FrontierItem *it) {
    if (it->kind != FRONTIER_ITEM) return false;
    int item = frItemId(fr, it->name), pocket = item > 0 ? frItemPocket(fr, item) - 1 : -1;
    return pocket >= 0 && pocket < 5 && frBagSlot(fr, pocket, item) < 0 && frBagSlot(fr, pocket, 0) < 0;
}

static const FrontierItem *nearestTodo(Bot *b, FR *fr, int here, int x, int y, int kind, WorldRoute *r) {
    Frontier *t = &b->todo;
    for (int i = 0; i < t->count && b->sticky; i++) { /* the one it set out for, while there's still a way: two equally far
                                                        would otherwise trade places as it walks */
        const FrontierItem *it = &t->items[i];
        if (it->script != b->sticky || it->kind != kind || it->done || skipped(b, fr, it->script) || noRoom(fr, it)) continue;
        int area = worldArea(fr, it->map, it->x, it->y, true);
        if (worldRoute(fr, here, x, y, 8, ^bool(int map, int a) { return map == it->map && a == area; }, r)) return it;
    }
    if (!worldRoute(fr, here, x, y, 8, ^bool(int map, int area) { /* past the scan's 5: what it kept from earlier scans */
            for (int i = 0; i < t->count; i++) {
                const FrontierItem *it = &t->items[i];
                if (it->kind == kind && !it->done && it->map == map && !skipped(b, fr, it->script) && !noRoom(fr, it) && worldArea(fr, map, it->x, it->y, true) == area) return true;
            }
            return false;
        }, r))
        return NULL;
    const FrontierItem *best = NULL;
    for (int i = 0; i < t->count; i++) {
        const FrontierItem *it = &t->items[i];
        if (it->kind != kind || it->done || it->map != r->map || skipped(b, fr, it->script) || noRoom(fr, it) || worldArea(fr, r->map, it->x, it->y, true) != r->area) continue;
        if (!best || (r->map == here && abs(it->x - x) + abs(it->y - y) < abs(best->x - x) + abs(best->y - y))) best = it;
    }
    if (best) b->sticky = best->script;
    return best;
}

/* Fly: the towns it can be flown to (the flag each sets on arriving, 0x890-0x89A: Pallet to Saffron and the Plateau), where
   Fly lands you (in front of their Pokémon Center), and their cell on the fly map. Read from the ROM once. */
static _Thread_local struct { int map, flag, x, y, cellX, cellY; } towns[16];
static _Thread_local int townCount = -1;
static void readTowns(FR *fr) {
    townCount = 0;
    for (int g = 0; g < 43; g++)
        for (int n = 0; n < 128 && townCount < 16; n++) {
            const char *label = frMapLabel(fr, g, n);
            if (!label || !label[0]) break;
            int flag = frWorldMapFlag(fr, g, n), cx, cy;
            if (flag < 0x890 || flag > 0x89A || !frRegionCell(fr, frMapSection(fr, g, n), &cx, &cy)) continue;
            FRMap m;
            if (!frMapAt(fr, g, n, &m)) continue;
            for (int i = 0; i < m.warpCount; i++) /* its Pokémon Center's door: Fly sets you down just below it */
                if (strstr(frMapLabel(fr, m.warps[i].group, m.warps[i].num), "_PokemonCenter_1F"))
                    towns[townCount++] = (typeof(towns[0])){g << 8 | n, flag, m.warps[i].x, m.warps[i].y + 1, cx, cy};
        }
}

/* Who in the party knows Fly: its slot, -1 if no one (or no Thunder Badge, which lets it be used outside battle). */
static int flyer(FR *fr, const FRState *s) {
    if (!(s->badges >> 2 & 1)) return -1;
    for (int i = 0; i < s->partyCount; i++)
        for (int k = 0; k < 4; k++)
            if (s->party[i].moves[k] == 19 && s->party[i].hp > 0) return i; /* MOVE_FLY */
    return -1;
}

/* A town to fly to on the way somewhere (`destination`, or the nearest map ending in `kindOf`), -1 if walking's as good:
   when the walk crosses 4 doors (or map edges) more than the way from one it can fly to. Worked out every 10 game
   seconds, outdoors, with someone who knows Fly. */
/* On the Sevii Islands (their map sections, ONE ISLAND on): Fly's map there is the islands', so none of Kanto's towns (the
   only ones in towns) can be flown to (run 1, on Mt. Ember, stood on the islands' map trying for Vermilion) */
static bool onSevii(FR *fr, int map) {
    int sec = frMapSection(fr, map >> 8, map & 255);
    return sec >= 143 && sec < 196; /* MAPSEC_ONE_ISLAND .. (Kanto's are 88-142) */
}

/* Where the one leading trains (the gym's fighter, the one furthest behind, the League's): of the grass and cave floors in
   reach, walking (24 doors) or flown to (a town it can fly to, then 8 doors), the one that gets it the EXP it lacks (need)
   soonest: the way there (SPOT_DOOR frames a door or map edge, SPOT_FLY a flight), then the EXP at what that map's wild ones
   give it a frame (team.h's teamTrainRate: by their levels and EXP, its matchups, how often they turn up, the HP it costs,
   a share of what the bench under the cap knocks out for it). Not the Safari Zone or a ghost floor
   (trainingGround), the Pokémon Mansion (its switches wall it in), Victory Road before the Plateau's been reached (leaving
   sets its boulders back), nor (before the Hall of Fame) the islands. The nearest at 2/3 of its level used to be it: run 1
   trained a Lv 33 Koffing for the League on Route 12's Lv 22-29s, for half of what Route 23 or Victory Road give it with the
   bench's help. Where it is, or the last it picked, counts 15% or 10% nearer. Returns the map (-1: none); town: the one to fly
   to first (-1: walk). Worked out again when the trainee, its level or the map changes, or every 30 game seconds. */
enum { SPOT_DOOR = 400, SPOT_FLY = 900 };
static int trainingSpot(Bot *b, FR *fr, const FRState *s, int here, int x, int y, uint32_t need, int *town) {
    static _Thread_local struct { FR *fr; long at; int species, level, here, map, town, last; } c;
    static _Thread_local struct { FR *fr; int count, maps[192]; int16_t index[43 << 8]; } grounds;
    static _Thread_local int walk[192], fly[192], via[192];
    if (c.fr == fr && c.species == s->party[0].speciesId && c.level == s->party[0].level && c.here == here && frFrames(fr) - c.at < 1800 &&
        frFrames(fr) >= c.at)
        return *town = c.town, c.map;
    if (c.fr != fr) c.last = -1;
    c.fr = fr, c.at = frFrames(fr), c.species = s->party[0].speciesId, c.level = s->party[0].level, c.here = here, c.map = c.town = -1;
    if (grounds.fr != fr) { /* the maps with wild ones on land, once */
        grounds.fr = fr, grounds.count = 0;
        memset(grounds.index, -1, sizeof grounds.index);
        for (int g = 0; g < 43; g++)
            for (int n = 0; n < 256 && grounds.count < 192; n++) {
                const char *label = frMapLabel(fr, g, n);
                FRWild any[16];
                if (!label || !label[0]) break;
                if (frWild(fr, g, n, FR_LAND, any, 16) > 0) grounds.index[g << 8 | n] = (int16_t)grounds.count, grounds.maps[grounds.count++] = g << 8 | n;
            }
    }
    for (int i = 0; i < grounds.count; i++) walk[i] = fly[i] = via[i] = -1;
    worldReach(fr, here, x, y, 24, ^(int map, int area, int depth) {
        int i = map >= 0 && map < (43 << 8) ? grounds.index[map] : -1;
        if (i >= 0 && walk[i] < 0 && worldGrass(fr, map, area)) walk[i] = depth;
    });
    int type = frMapType(fr, here >> 8, here & 255); /* (Fly's only from outdoors) */
    if (flyer(fr, s) >= 0 && !onSevii(fr, here) && (type == 1 || type == 2 || type == 3 || type == 6)) {
        if (townCount < 0) readTowns(fr);
        for (int t = 0; t < townCount; t++) {
            if (towns[t].map == here || !frFlag(fr, towns[t].flag) || (t == b->flyBad && frFrames(fr) < b->flyBadUntil)) continue;
            worldReach(fr, towns[t].map, towns[t].x, towns[t].y, 8, ^(int map, int area, int depth) {
                int i = map >= 0 && map < (43 << 8) ? grounds.index[map] : -1;
                if (i >= 0 && worldGrass(fr, map, area) && (fly[i] < 0 || depth < fly[i])) fly[i] = depth, via[i] = t;
            });
        }
    }
    bool hof = frFlag(fr, 0x82C);
    double best = 1e18;
    for (int i = 0; i < grounds.count; i++) {
        int map = grounds.maps[i];
        const char *label = frMapLabel(fr, map >> 8, map & 255);
        if ((walk[i] < 0 && fly[i] < 0) || !trainingGround(fr, map) || strstr(label, "PokemonMansion") || (!hof && onSevii(fr, map)) ||
            (!strncmp(label, "VictoryRoad_", 12) && !frFlag(fr, 0x899)))
            continue;
        FRWild wild[16];
        int n = frWild(fr, map >> 8, map & 255, FR_LAND, wild, 16);
        double rate = teamTrainRate(fr, s, 0, wild, n, frWildRate(fr, map >> 8, map & 255, FR_LAND), 101);
        if (rate <= 0) continue;
        double byWalk = walk[i] >= 0 ? walk[i] * SPOT_DOOR : 1e18, byAir = fly[i] >= 0 ? SPOT_FLY + fly[i] * SPOT_DOOR : 1e18;
        double cost = (fmin(byWalk, byAir) + need / rate) * (map == here ? 0.85 : map == c.last ? 0.9 : 1); /* (where it is, or was
                                       headed, unless another's clearly better: two about as good would trade places as it levels) */
        if (cost < best) best = cost, c.map = map, c.town = byWalk <= byAir ? -1 : via[i];
    }
    if (c.map >= 0) c.last = c.map;
    return *town = c.town, c.map;
}

static int flyTarget(Bot *b, FR *fr, const FRState *s, int here, int destination, const char *kindOf, const Areas *areas) {
    if (onSevii(fr, here)) return -1;
    if (frFrames(fr) - b->flyCheck < 600 && b->flyFor == destination) return -1;
    b->flyCheck = frFrames(fr), b->flyFor = destination;
    int type = frMapType(fr, here >> 8, here & 255);
    if (flyer(fr, s) < 0 || (type != 1 && type != 2 && type != 3 && type != 6)) return -1;
    if (townCount < 0) readTowns(fr);
    Areas want = *areas; /* the part of the map it's going to, if it's known (Seafoam 1F: Cinnabar's side isn't the boulder's) */
    bool (^there)(int, int) = ^bool(int map, int area) {
        bool near = !want.count;
        for (int k = 0; k < want.count; k++) near |= area == want.area[k];
        if (destination < 0 && kindOf && !strcmp(kindOf, "_Mart") && !strcmp(frMapLabel(fr, map >> 8, map & 255), "IndigoPlateau_PokemonCenter_1F"))
            return true; /* the Plateau's counter, as the walk there counts it (it flew from beside it to Viridian for balls) */
        return destination >= 0 ? map == destination && near : kindOf && labelEndsWith(fr, map, kindOf);
    };
    WorldRoute r;
    bool walk = worldRoute(fr, here, s->x, s->y, 24, there, &r);
    if (walk && r.doors < 5) return -1;
    int best = -1, fewest = walk ? r.doors - 4 : 1000; /* (no walking there: any town it's flown to from; run 6 couldn't walk to the
                                       Indigo Plateau from the Power Plant, and never flew) */
    for (int i = 0; i < townCount; i++) {
        WorldRoute t;
        if (towns[i].map == here || !frFlag(fr, towns[i].flag) || (i == b->flyBad && frFrames(fr) < b->flyBadUntil)) continue;
        if (worldRoute(fr, towns[i].map, towns[i].x, towns[i].y, 24, there, &t) && t.doors < fewest) fewest = t.doors, best = i;
    }
    return best;
}

bool botFlyTo(Bot *b, FR *fr, const char *label) { /* for tests: fly to that town now */
    if (townCount < 0) readTowns(fr);
    for (int i = 0; i < townCount; i++)
        if (!strcmp(frMapLabel(fr, towns[i].map >> 8, towns[i].map & 255), label)) return b->flyTo = i, b->flyAt = frFrames(fr), true;
    return false;
}

/* Flying: START, POKéMON, whoever knows Fly, FLY, the cursor onto the town on the map, A. */
static int flyMenus(Bot *b, FR *fr, const FRState *s, const FRMenu *mu) {
    int t = b->flyTo, x, y, slot = flyer(fr, s);
    char name[24];
    frMapSectionName(fr, frMapSection(fr, towns[t].map >> 8, towns[t].map & 255), name);
    snprintf(b->goal, sizeof b->goal, "Fly to %s", name);
    b->activity = BOT_TRAVEL;
    if (frFlyCursor(fr, &x, &y)) {
        if (x != towns[t].cellX) return press(b, x < towns[t].cellX ? FR_RIGHT : FR_LEFT, 4, 6, x < towns[t].cellX ? "right" : "left");
        if (y != towns[t].cellY) return press(b, y < towns[t].cellY ? FR_DOWN : FR_UP, 4, 6, y < towns[t].cellY ? "down" : "up");
        return press(b, FR_A, 4, 30, "A");
    }
    if (mu->menu == FR_MENU_START)
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_START_POKEMON) return pickRow(b, mu->cursor, i, "POKéMON");
    if (mu->menu == FR_MENU_PARTY && slot >= 0)
        return mu->cursor != slot ? press(b, mu->cursor < slot ? FR_DOWN : FR_UP, 4, 8, mu->cursor < slot ? "down" : "up") : press(b, FR_A, 4, 12, "A");
    if (mu->menu == FR_MENU_PARTY_ACTIONS)
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_ACTION_FLY) return pickRow(b, mu->cursor, i, "FLY");
    if (mu->menu) return press(b, FR_B, 4, 12, "B"); /* (somewhere else: back out) */
    if (s->overworld && !s->locked) return press(b, FR_START, 4, 12, "START");
    return press(b, 0, 0, 4, "-"); /* the screen changing */
}

/* The game's own options (START, OPTION), once, when it's free on the field: TEXT SPEED fast and BATTLE SCENE off. The bot reads text
   and menus and never watches an attack's animation, so they only cost frames: a wild battle takes about a quarter fewer, an hour of
   training half as much EXP again. BATTLE STYLE stays SHIFT: its "Will RED change POKéMON?" is a free switch the team plan uses (see
   battle). Opened by the first moment it's free and the options have read as not set 20 looks in a row; its menus below; a try
   that gets nowhere in half a minute is closed and not tried again for 10 game minutes (then 2 hours). FR_NO_OPTIONS=1 (tests): not
   at all, as a save has them. */
static bool optionsSet(FR *fr) {
    int speed;
    bool off, set;
    return !frOptions(fr, &speed, &off, &set) || (speed == 2 && off); /* (unreadable: as if set, nothing's pressed on a guess) */
}

static bool optionsJob(Bot *b, FR *fr, const FRState *s) {
    static int never = -1;
    if (never < 0) never = getenv("FR_NO_OPTIONS") != NULL;
    if (never || b->mission != BOT_PLAY || optionsSet(fr)) return b->optionsSeen = 0, false;
    if (++b->optionsSeen < 20 || frFrames(fr) < b->optionsRest) return false; /* (not on a misread: 20 free looks in a row) */
    if (b->trade || b->healing || b->teaching || b->fishing || b->fieldMove || b->flyTo >= 0 || b->swapping || b->opening || b->teamOp != TEAM_NONE ||
        b->breedStep || b->choiceRow >= 0 || b->shopping || b->getNational || !s->overworld || s->locked || s->battle) return false; /* (nothing else is
                                       using the menus) */
    if (!s->partyCount) return false; /* (not before the first Pokémon: the opening's scenes read START's flag, and with no party nothing here would close
                                         the menu the game puts back up after the Options screen) */
    b->optioning = true, b->optionsAt = frFrames(fr);
    return true;
}

static int optionsMenus(Bot *b, FR *fr, const FRMenu *mu, bool late) {
    b->activity = BOT_TEAM;
    snprintf(b->goal, sizeof b->goal, "Options: text FAST, battle scene OFF");
    because(b, "The game's own settings: it never watches an attack's animation, so it's fewer frames a battle");
    switch (mu->menu) {
    case FR_MENU_OPTIONS: /* TEXT SPEED first (RIGHT: mid to fast), BATTLE SCENE next (RIGHT: on to off), then B, which saves them */
        if (late) return press(b, FR_B, 4, 16, "B");
        if (!mu->count) return press(b, 0, 0, 4, "-"); /* (its struct not made yet) */
        if (mu->cursor == 0) return mu->items[0] != 2 ? press(b, FR_RIGHT, 4, 10, "FAST") : press(b, FR_DOWN, 4, 10, "down");
        if (mu->cursor == 1) return mu->items[1] != 1 ? press(b, FR_RIGHT, 4, 10, "OFF") : press(b, FR_B, 4, 16, "B: saved");
        return press(b, FR_UP, 4, 10, "up"); /* (anywhere else: back up to them) */
    case FR_MENU_START: /* OPTION; or, with them saved (the screen leaves START's menu up), out of it */
        if (!late && !optionsSet(fr))
            for (int i = 0; i < mu->count; i++)
                if (mu->items[i] == FR_START_OPTION) return pickRow(b, mu->cursor, i, "OPTION");
        return press(b, FR_B, 4, 12, "B");
    default:
        return mu->menu ? press(b, FR_B, 4, 12, "B") : press(b, 0, 0, 4, "-"); /* (the screen changing) */
    }
}

/* A field move from the party menu (a STEP_FIELD's: b->fieldMove): START, POKéMON, whoever knows it, the move (its action is
   MENU_FIELD_MOVES, 18, on in the game's order). Picked, it's done: what it does is the game's, read through as usual. */
static int fieldMenus(Bot *b, FR *fr, const FRState *s, const FRMenu *mu) {
    static const char *ORDER[12] = {"FLASH", "CUT", "FLY", "STRENGTH", "SURF", "ROCK SMASH", "WATERFALL", "TELEPORT", "DIG", "MILK DRINK", "SOFTBOILED", "SWEET SCENT"};
    FRMove m;
    int slot = -1, action = -1;
    if (!frMoveInfo(fr, b->fieldMove, &m)) return b->fieldMove = 0, press(b, 0, 0, 1, "-");
    for (int i = 0; i < 12; i++)
        if (!strcmp(ORDER[i], m.name)) action = 18 + i;
    for (int i = 0; i < s->partyCount && slot < 0; i++)
        for (int k = 0; k < 4; k++)
            if (s->party[i].moves[k] == b->fieldMove && s->party[i].hp > 0) slot = i;
    snprintf(b->goal, sizeof b->goal, "Use %s from the party menu", m.name);
    b->activity = BOT_STORY;
    if (mu->menu == FR_MENU_START)
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == FR_START_POKEMON) return pickRow(b, mu->cursor, i, "POKéMON");
    if (mu->menu == FR_MENU_PARTY && slot >= 0)
        return mu->cursor != slot ? press(b, mu->cursor < slot ? FR_DOWN : FR_UP, 4, 8, mu->cursor < slot ? "down" : "up") : press(b, FR_A, 4, 12, "A");
    if (mu->menu == FR_MENU_PARTY_ACTIONS)
        for (int i = 0; i < mu->count; i++)
            if (mu->items[i] == action) {
                if (mu->cursor == i) b->fieldMove = 0;
                return pickRow(b, mu->cursor, i, m.name);
            }
    if (mu->menu || slot < 0) return b->fieldMove = slot < 0 ? 0 : b->fieldMove, press(b, FR_B, 4, 12, "B"); /* (somewhere else, or no
                                       one to use it: back out) */
    if (s->overworld && !s->locked) return press(b, FR_START, 4, 12, "START");
    return press(b, 0, 0, 4, "-"); /* the screen changing */
}

/* A Mart (or a Pokémon Center: kind) within an errand's reach (the route's depth for one: 8 maps). */
static bool nearby(FR *fr, int here, int x, int y, const char *kind) {
    WorldRoute r;
    return worldRoute(fr, here, x, y, 8, ^bool(int map, int area) { return labelEndsWith(fr, map, kind); }, &r);
}

/* ...a Mart for a trip that can fly (24 maps), the Plateau's counter counting as one (as the route to it does). */
static bool martNear(FR *fr, int here, int x, int y) {
    WorldRoute r;
    return worldRoute(fr, here, x, y, 24, ^bool(int map, int area) {
        return labelEndsWith(fr, map, "_Mart") || !strcmp(frMapLabel(fr, map >> 8, map & 255), "IndigoPlateau_PokemonCenter_1F");
    }, &r);
}

/* A hidden item not yet found (a bg event of kind 7: item and flag, 0x3E8 on), by item: where. The game's own, read once. A
   Moon Stone's not sold (Wigglytuff waited on one): Mt. Moon's B2F and the Mansion hide them. */
static _Thread_local struct { int map, x, y, item, flag; } hiddens[200];
static _Thread_local int hiddenCount = -1;
static bool hiddenItem(FR *fr, int item, int *map, int *x, int *y) {
    if (hiddenCount < 0) {
        static _Thread_local FRMap m;
        hiddenCount = 0;
        for (int g = 0; g < 43; g++)
            for (int n = 0; n < 256 && hiddenCount < 200; n++) {
                const char *label = frMapLabel(fr, g, n);
                if (!label || !label[0] || !strncmp(label, "gMapGroup", 9)) break; /* (the group's end, as dex.c's walk) */
                if (!frMapAt(fr, g, n, &m)) continue;
                for (int i = 0; i < m.signCount && hiddenCount < 200; i++)
                    if (m.signs[i].kind == 7)
                        hiddens[hiddenCount++] = (typeof(hiddens[0])){g << 8 | n, m.signs[i].x, m.signs[i].y, (int)(m.signs[i].script & 0xFFFF), 0x3E8 + (int)(m.signs[i].script >> 16 & 0xFF)};
            }
    }
    for (int i = 0; i < hiddenCount; i++)
        if (hiddens[i].item == item && !frFlag(fr, hiddens[i].flag)) return *map = hiddens[i].map, *x = hiddens[i].x, *y = hiddens[i].y, true;
    return false;
}

static int porygonPrice(FR *fr) { /* in coins, from the Pokédex table (the Prize Room's list): 0 if it isn't there */
    const DexTable *t = dexTable(fr);
    for (int k = 0; k < t->count; k++)
        if (t->sources[k].how == DEX_PRIZE && t->sources[k].species == 137) return t->sources[k].param;
    return 0;
}

/* A sitting at the slot machine, for Porygon's last coins: since when (and last seen there), the most coins in it so far, and
   no sitting till restUntil after one that ran out of time. Kept by run, like the ferry's (not in the Bot, which goes over the
   wire as it is). From 9950, eight tries took 5 to 211 spins to 9999, 160 frames a spin: 4 game minutes or so, 10 at most. */
static _Thread_local struct { FR *fr; long since, seen, restUntil; int best; } sitting;
enum { SLOTS_SITTING = 15 * 3600, SLOTS_REST = 30 * 3600 };
static const char *SLOT_MACHINE = "_EventScript_SlotMachine7"; /* one by the clerk, with no one sitting at it (they're all
                                       alike: which of six machines a play is, GetRandomSlotMachineId picks each time) */

/* Porygon, which no run has: the Game Corner's prize (9999 coins in FireRed, 6500 in LeafGreen). The Coin Case from the man
   in Celadon's restaurant, coins from the clerk 500 at a time (¥10,000), then the Prize Room. Only with the money for all of
   it, and the fleet without one (it's lent from there). FireRed's last 49 are won at the slots (see slots). Sets where it's
   going and the row to choose. */
static bool porygonJob(Bot *b, FR *fr, const FRState *s, int here) {
    if (had(fr, 137) || !frFlag(fr, 0x82C)) return false; /* (after the Hall of Fame) */
    if (livingOn(fr) && (!dexFleetKnown() || dexFleetCopies(137) > 0)) return false; /* (another run holds one, which breeds, with a Ditto: a swap or a hatch brings it,
                                       and so no coins: ₽590,000 of the ₽720,000 the six runs spent on them bought nothing, runs 1 and 2 left with 7,000 and 8,000, FireRed's
                                       9999 being ₽200,000; and the cards aren't all in just after a restart: nothing's bought on a guess) */
    int price = porygonPrice(fr), g, n;
    int coins = frCoins(fr), packs = coins >= price ? 0 : (price - coins + 499) / 500;
    bool fifty = packs && (price - coins < 500 || 9999 - coins < 500); /* the last few, or the Coin Case nearly full (it holds 9999,
                                       and the clerk won't sell past that: run 3, at 9500, asked for 500 over and over) */
    bool slots = packs && 9999 - coins < 50; /* FireRed's 9999: past 9950 the clerk has nothing to sell, and the slots win the rest */
    if (slots && sitting.fr == fr && frFrames(fr) < sitting.restUntil) return false; /* (a sitting ran out of time: later) */
    if (!price || (packs && !slots && frMoney(fr) < (fifty ? 4000 : 13000))) return false; /* (coins kept: a pack at a time, as the money comes) */
    b->cornerPrice = price, b->choiceRow = -1;
    if (!frHasItem(fr, frItemId(fr, "COIN CASE"))) {
        if (!frFindMap(fr, "CeladonCity_Restaurant", &g, &n)) return false;
        b->cornerMap = g << 8 | n, b->cornerPerson = "_EventScript_CoinCaseMan", b->cornerWhat = "Get the Coin Case in Celadon";
    } else if (slots) { /* sat at one, A, YES: then slots (below) plays */
        if (!frFindMap(fr, "CeladonCity_GameCorner", &g, &n)) return false;
        b->cornerMap = g << 8 | n, b->cornerPerson = SLOT_MACHINE, b->cornerWhat = "Play the slots for the last coins";
    } else if (packs) {
        if (!frFindMap(fr, "CeladonCity_GameCorner", &g, &n)) return false;
        b->cornerMap = g << 8 | n, b->cornerPerson = "_EventScript_CoinsClerk";
        b->cornerWhat = fifty ? "Buy 50 coins at the Game Corner" : "Buy 500 coins at the Game Corner";
        b->choiceRow = fifty ? 0 : 1; /* (the clerk's list: 50 coins, 500 coins, no) */
    } else {
        if (!frFindMap(fr, "CeladonCity_GameCorner_PrizeRoom", &g, &n)) return false;
        b->cornerMap = g << 8 | n, b->cornerPerson = "_EventScript_PrizeClerkMons", b->cornerWhat = "Trade coins for PORYGON";
        b->choiceRow = 4; /* (Abra, Clefairy, then two by game, Porygon) */
    }
    WorldRoute r; /* (a way there, walked or flown: from the Plateau with no flyer, none) */
    int to = b->cornerMap;
    if (here != to && !worldRoute(fr, here, s->x, s->y, 48, ^bool(int map, int area) { return map == to; }, &r)) return b->choiceRow = -1, false;
    return true;
}

/* At the slot machine (see frSlots), sat at for Porygon's last coins (porygonJob): three coins a spin, A to stop each reel, till
   the coins come to the price (the Coin Case's 9999 tops them off); then B, and YES to quitting. A sitting gets SLOTS_SITTING,
   then it gets up and the slots rest SLOTS_REST. Sat there not wanting Porygon now (a restart, the fleet got one), straight up. */
static int slots(Bot *b, FR *fr, const FRSlots *sl) {
    long now = frFrames(fr);
    int price = porygonPrice(fr), coins = frCoins(fr);
    if (sitting.fr != fr || now - sitting.seen > 600 || now < sitting.seen) sitting.fr = fr, sitting.since = now, sitting.best = coins; /* (a new one) */
    sitting.seen = now;
    if (coins > sitting.best) sitting.best = coins, b->progressAt = now; /* (more than it's had this sitting: getting somewhere, for
                                       decide's 10 minutes without progress) */
    bool play = price && coins < price && !had(fr, 137) && now >= b->quietUntil && !(livingOn(fr) && dexFleetKnown() && dexFleetCopies(137) > 0); /* (the held-by-another half of porygonJob's gate: another run holds one, which breeds) */
    if (play && now - sitting.since > SLOTS_SITTING) play = false, sitting.restUntil = now + SLOTS_REST;
    b->activity = BOT_STORY;
    b->talking = false; /* (its "Want to play?" is behind it: back on the field, a stray A that asks again gets NO) */
    snprintf(b->goal, sizeof b->goal, play ? "Slots for Porygon: %d coins of %d" : "Done at the slots: %d coins of %d", coins, price);
    if (play) because(b, "The clerk sells no more past 9950 coins (the Coin Case holds 9999)");
    switch (sl->phase) {
    case FR_SLOTS_BET: /* three coins, which spins (one lights only the middle line of five: in tests, a coin a spin paid back 80-90%
                          of them, three paid out half again what went in; R, the game's bet-three, did nothing) */
        if (!play) return press(b, FR_B, 3, 8, "B: quit");
        return sl->bet < 3 && coins > 0 ? press(b, FR_DOWN, 3, 5, "down: a coin in") : press(b, FR_A, 3, 5, "A: spin");
    case FR_SLOTS_REEL: return press(b, FR_A, 3, 5, "A: stop the reel");
    case FR_SLOTS_QUIT: /* "Quit playing?": YES (the top row) to leave, NO to play on (a B it didn't mean) */
        if (play) return press(b, FR_B, 3, 8, "NO");
        return sl->row ? press(b, FR_UP, 3, 5, "up") : press(b, FR_A, 3, 8, "YES");
    case FR_SLOTS_HELP: return press(b, FR_LEFT, 3, 8, "left: close the help"); /* (only LEFT does) */
    case FR_SLOTS_OUT: return press(b, FR_A, 3, 8, "A");
    default: return press(b, 0, 0, 4, "wait"); /* the reels stopping, a win counting out, the screen fading */
    }
}

/* A stone for the team: a party member that evolves with one the bag has, or Celadon's Department Store sells (Fire,
   Water, Thunder, Leaf). Eevee becomes what the team lacks most (Water, Electric or Fire, the order by trainer ID, so
   runs differ). After the Hall of Fame, for the Pokédex: what this run lacks, and first what the fleet has to make (no run
   holds one to lend: Vaporeon and Flareon, with every run's Eevee a Jolteon), for which a stone's bought out of the money
   kept back; and never on the fleet's last one of a kind a run lacks (see dexKeepOne). slot and stone: who and which
   (stoneInto: what it'll become); worked out every 5 game seconds. */
static _Thread_local int stoneInto;
static bool stoneJob(Bot *b, FR *fr, const FRState *s, int *slot, int *stone) {
    if (frFrames(fr) - b->stoneAt < 300) return *slot = b->stoneSlot, *stone = b->stoneItem, b->stoneItem != 0;
    b->stoneAt = frFrames(fr), b->stoneItem = 0, b->stoneSlot = -1, stoneInto = 0;
    static const char *SOLD[4] = {"FIRE STONE", "WATER STONE", "THUNDERSTONE", "LEAF STONE"};
    const DexTable *t = dexTable(fr);
    bool typed[18] = {0};
    for (int i = 0; i < s->partyCount; i++) {
        FRSpecies sp;
        frSpeciesInfo(fr, s->party[i].speciesId, &sp);
        typed[sp.types[0] % 18] = typed[sp.types[1] % 18] = true;
    }
    int turn = frTrainerIdNumber(fr) % 3, rank = 0; /* (rank: the pick's, 2 for one the fleet has to make, 1 any other) */
    bool post = frFlag(fr, 0x82C);
    static _Thread_local FRStored st[420];
    int stored = frStored(fr, st, 420);
    for (int i = 0; i < s->partyCount + stored && rank < 2; i++) { /* the party, then the PC (a gift that went there); the first that
                                       has one, unless one further on has one the fleet has to make */
        bool party = i < s->partyCount, make = false;
        int from = frNational(fr, party ? s->party[i].speciesId : st[i - s->partyCount].speciesId), best = 0, bestScore = -1, into = 0;
        for (int k = 0; k < t->count; k++) {
            const DexSource *e = &t->sources[k];
            if (e->how != DEX_EVOLVE || e->method != 7 || e->from != from || (party && s->party[i].hp <= 0)) continue;
            bool living = post && livingOn(fr), must = post && dexMustMake(fr, e->species);
            if (living) { /* the living dex (see living.h): a spare of this one, and its evolution by the stone still to get */
                const Living *lv = livingNow(fr);
                if (lv->how[e->species] != LV_EVOLVE || lv->from[e->species] != from || lv->make[e->species] <= 0 || !livingSpare(fr, from)) continue;
                must = true;
            } else if (post && frOwned(fr, e->species) && !must) continue; /* (after the Hall of Fame, for the Pokédex: run 1 spent a Moon
                                       Stone on a Clefairy, Clefable caught already; unless no run has one to lend a run that lacks it) */
            if (!living && post && dexKeepOne(fr, from)) continue; /* (the fleet's last of it, for a run that lacks it: kept as it is) */
            char item[16];
            frItemName(fr, e->param, item);
            bool sold = false;
            for (int j = 0; j < 4; j++) sold |= !strcmp(item, SOLD[j]);
            int hm, hx, hy, bar = must ? frItemPrice(fr, e->param) + 500 : SHOP_RESERVE + 3000; /* (or hidden somewhere, after the Hall of
                                       Fame; one the fleet has to make out of the money kept back: run 3, at ₽2,608, its League's prize
                                       money out of reach from the Sevii Islands, and run 5, at ₽3,674 with its League shut, would have
                                       sat on their Eevees for good) */
            if (!frHasItem(fr, e->param) && (!sold || frMoney(fr) < bar) && !(post && !sold && hiddenItem(fr, e->param, &hm, &hx, &hy)))
                continue;
            FRSpecies sp;
            frSpeciesInfo(fr, e->species, &sp);
            int score = (must ? 100 : 0) + (!typed[sp.types[0] % 18] ? 10 : 0) + (e->param + turn) % 3; /* what the fleet has to make,
                                       then a type the team lacks */
            if (score > bestScore) bestScore = score, best = e->param, into = e->species, make = must;
        }
        if (!best || 1 + make <= rank) continue;
        rank = 1 + make, stoneInto = into;
        if (party) b->stoneItem = best, b->stoneSlot = i;
        else { /* in the PC: out of it once there's a stone for it */
            const FRStored *p = &st[i - s->partyCount];
            b->stoneItem = best, b->stoneSlot = -1;
            b->stonePick = (TeamPick){true, -1, p->box, p->slot, p->speciesId, p->level, p->level, 0, ""};
            memcpy(b->stonePick.name, p->species, sizeof b->stonePick.name);
        }
    }
    *slot = b->stoneSlot, *stone = b->stoneItem;
    return b->stoneItem != 0;
}

/* A side job's place in reach: a walk of so many doors, or a sail away by the Seagallop, as the story goes (see seagallop: a
   way, not just the map; the sailing's row isn't kept, the job's plan works it out again). */
static bool farReach(Bot *b, FR *fr, int here, int x, int y, int depth, int destination) {
    WorldRoute r;
    if (destination < 0) return false;
    if (here == destination || worldRoute(fr, here, x, y, depth, ^bool(int map, int area) { return map == destination; }, &r)) return true;
    int row = b->choiceRow, rows = b->sailRows, to = b->sailTo;
    bool sails = seagallop(b, fr, here, x, y, destination, NULL, &r) >= 0;
    b->choiceRow = row, b->sailRows = rows, b->sailTo = to;
    return sails;
}

/* A stone job's way to its stone, where it'll go for it: Celadon's store for one it sells, or (after the Hall of Fame) where one
   it doesn't is hidden. It looked for either, then went to the store: run 5 on One Island, a Fire Stone hidden on Mt. Ember in
   reach and Bill not home yet (the Seagallop lists no Vermilion till then), stood in One Island's Center and at its harbor, "Buy
   a FIRE STONE in Celadon (no way there from here)", two minutes each (stuck-05-1-3/4). Unreachable, the job waits, the story
   and the rest go on. */
static bool stoneWay(Bot *b, FR *fr, int here, int x, int y, int stone, int storeMap) {
    static const char *SOLD[4] = {"FIRE STONE", "WATER STONE", "THUNDERSTONE", "LEAF STONE"};
    char item[16];
    bool sold = false;
    frItemName(fr, stone, item);
    for (int j = 0; j < 4; j++) sold |= !strcmp(item, SOLD[j]);
    int hm, hx, hy;
    if (!sold) return frFlag(fr, 0x82C) && hiddenItem(fr, stone, &hm, &hx, &hy) && farReach(b, fr, here, x, y, 48, hm);
    return farReach(b, fr, here, x, y, frFlag(fr, 0x82C) ? 48 : 12, storeMap);
}

/* A Mart for balls: a walk away (24 doors, the Plateau's counter too), or a sail (One Island and Mt. Ember have none: Three
   Island's, or Vermilion's, by the Seagallop) */
static bool martWay(Bot *b, FR *fr, int here, int x, int y) {
    if (martNear(fr, here, x, y)) return true;
    WorldRoute r;
    int row = b->choiceRow, rows = b->sailRows, to = b->sailTo;
    bool sails = seagallop(b, fr, here, x, y, -1, "_Mart", &r) >= 0;
    b->choiceRow = row, b->sailRows = rows, b->sailTo = to;
    return sails;
}

/* The one a post-game boulder puzzle's step is for, still to get (national number), or 0: Seafoam's boulders, Articuno; Mt.
   Ember's, at its foot and on its summit, Moltres (not had, nor fought: 0x2BD), and past the foot LeafGreen's Magmar in the
   grass; none that a long catch set aside a while (see catchTry), nor a one-off the errand counts as gone (Bot.gone, which it
   won't go for) or has set aside for now (its script skipped: half an hour after "no way there" or an hour at it, hours after
   stalls on it; the summit's boulders were pushed for a Moltres the errand wouldn't go for, and put back as it left). Not the
   Ruby Path's (the Ruby). */
static int legendPast(const Bot *b, FR *fr, int step) {
    const char *map = STORY[step].map;
    bool (^wanted)(int) = ^bool(int n) {
        bool gone = false;
        for (int k = 0; k < b->goneCount; k++) gone |= b->gone[k] == n;
        const DexEntry *e = &dexNow(fr)->e[n]; /* (a one-off's errand goes by its script: see getErrand) */
        return !had(fr, n) && !catchAside(b, fr, n) && !gone && !(e->how == DEX_STATIC && e->script && skipped(b, fr, e->script));
    };
    if (!frFlag(fr, 0x82C) || !puzzleStep(step) || !map) return 0;
    if (!strncmp(map, "SeafoamIslands_", 15)) return wanted(144) ? 144 : 0;
    bool summit = !strcmp(map, "MtEmber_Summit");
    if (!summit && strcmp(map, "MtEmber_Exterior")) return 0;
    if (wanted(146) && !frFlag(fr, 0x2BD)) return 146;
    bool leafGreen = frRead(fr, 0x080000AC, 4) == ('B' | 'P' << 8 | 'G' << 16 | 'E' << 24);
    return !summit && leafGreen && wanted(126) ? 126 : 0;
}

/* A legendary's boulder puzzle (Seafoam's, Mt. Ember's: see legendPast) with nothing left it's for now: what's still to get
   there set aside by a long catch's tally (two game hours), or counted gone, so the boulders wait too (had or fought, they're
   done already); or nothing to throw at it and no balls to be had (pushed for nothing, they'd only be pushed again: the errand
   finds no balls to go for, out it goes, and back up). After a knock-out's soft reset, Moltres counted gone by the errand (it
   went on the list as it was knocked out, and stayed when the reset brought it back), run 6 pushed the summit's four again
   (the reset put them back), found nothing to do there, went off to wait at a Center, and the summit's steps had it straight
   back up to push them, for good. */
static bool legendAside(const Bot *b, FR *fr, int step) {
    const char *map = STORY[step].map;
    if (!frFlag(fr, 0x82C) || !puzzleStep(step) || !map ||
        (strncmp(map, "SeafoamIslands_", 15) && strcmp(map, "MtEmber_Summit") && strcmp(map, "MtEmber_Exterior")))
        return false;
    return !legendPast(b, fr, step) || ballsOut;
}

/* The Old Amber, not yet in the bag: Pewter's museum, where a scientist at the back gives it (-1 for any other fossil). */
static int amberMap(FR *fr, int item) {
    char name[16];
    int g, n;
    frItemName(fr, item, name);
    if (strcmp(name, "OLD AMBER") || frFlag(fr, 0x25E) || !frSym(fr, "PewterCity_Museum_1F_EventScript_OldAmberScientist") || /* (0x25E:
                                       he's given it; it's with Cinnabar's lab now, or revived) */
        !frFindMap(fr, "PewterCity_Museum_1F", &g, &n)) return -1;
    return g << 8 | n; /* (he's in the back room, by its own door from outside: see the errand's destArea) */
}

/* A one-off battle's Pokémon no longer on its map: dex.c's dexStaticGone (the plan passes over one that's gone for another
   of its kind that isn't: Route 16's Snorlax, Route 12's knocked out). */
static bool staticGone(FR *fr, int map, uint32_t script, int here) { return dexStaticGone(fr, map, script, here); }

/* Someone whose script hands over one of a set the game lets a run take only one of (the Dojo's two balls), and not the one
   this run takes (dexChoice: by its slot, so each game's runs take each in turn): the story's step and the gifts leave it be.
   The step took the first ball, Hitmonlee, unless a gift for the team (by trainer ID) or the plan's errand (the one the fleet
   lacked) had got to Hitmonchan first: the fleet had both by luck. */
static bool notMine(FR *fr, uint32_t script) {
    const DexTable *t = dexTable(fr);
    for (int i = 0; script && i < t->count; i++) {
        const DexSource *g = &t->sources[i];
        if (g->script != script || g->how != DEX_GIFT || !g->choice) continue;
        int mine = dexChoice(fr, g->choice);
        return mine && mine != g->species;
    }
    return false;
}

/* The errand getErrand picked, as a plan entry: the plan's own, or one made for a gift for the team. */
static DexEntry errandEntry(const Bot *b, FR *fr) {
    if (b->getGift < 0) return dexNow(fr)->e[b->getNational];
    const DexSource *g = &dexTable(fr)->sources[b->getGift];
    DexEntry e = {DEX_GET, DEX_GIFT, 0, DEX_NEEDS, g->map, 0, g->script, g->param, ""};
    snprintf(e.text, sizeof e.text, "a gift for the team");
    return e;
}

/* What a script asks for before it gives anything (its checkmoney, the least of them): the Magikarp salesman's ₽500, a
   "gift" that's sold; 0 if nothing. Without the money he says so and gives nothing, and the errand would go on. */
static int scriptPrice(FR *fr, uint32_t script) {
    __block int least = 0;
    frScriptEach(fr, script, ^(uint32_t a, int op) {
        int amount = op == 0x92 ? (int)frRead(fr, a + 1, 4) : 0; /* checkmoney amount, ignore */
        if (amount > 0 && (!least || amount < least)) least = amount;
    });
    return least;
}

/* Someone on a map (a script: a giver, a trader) in reach as the planner sees it: the part of the map they stand in or
   beside, not the map alone. Lapras's giver is on Silph Co 7F's far side, reached only by the warp pad up from behind 3F's
   card-key door: run 1, on 7F's near side, had them in reach for being on the same floor, and stood there "no way
   through" for five minutes at a time, the card-key door (the story's next step) waiting. */
static bool personInReach(FR *fr, int here, int x, int y, int depth, int map, uint32_t script, WorldRoute *r) {
    Areas at = script ? scriptArea(fr, map, script) : (Areas){0};
    if (!at.count && here == map) return memset(r, 0, sizeof *r), r->map = here, true; /* (not found on it: the map will do) */
    return worldRoute(fr, here, x, y, depth, ^bool(int m, int area) {
        bool near = !at.count;
        for (int k = 0; k < at.count; k++) near |= area == at.area[k];
        return m == map && near;
    }, r);
}

/* The errand (getErrand's pick) is a one-off battle after the Hall of Fame, and it's off for balls to throw at it with none in
   the bag: that trip sticks to it, on any map, till it has them, ahead of the raise and the rest (see atOneOff) and of nearer
   errands. Run 2 (FireRed, Squirtle), off from the Power Plant for Zapdos's balls, came into Cerulean City, where the Jynx trade
   was as near (and first, by number), and the raise had Kabuto back in the Power Plant to train before the Mart. */
static bool oneOffTrip(Bot *b, FR *fr, int here) {
    if (!frFlag(fr, 0x82C) || b->mission != BOT_PLAY || !b->wantBalls || ballsHeld(b, fr) || b->getNational <= 0 || b->getNational > DEX_KANTO ||
        dexHave(fr, b->getNational) || frMoney(fr) < 1000 || (b->getNational == 150 && frItemCount(fr, frItemId(fr, "MASTER BALL"))))
        return false; /* (the errand's own terms for the trip: the money for five, and not Mewtwo with the Master Ball kept for it) */
    DexEntry e = errandEntry(b, fr);
    return e.action == DEX_GET && e.how == DEX_STATIC && e.script && e.map >= 0 && !skipped(b, fr, e.script) && !staticGone(fr, e.map, e.script, here);
}

/* A Pokémon someone hands over or trades for (the plan's GET by a gift or an in-game trade), open now and reachable: its
   national number, or 0. A trade only with what they want in the party. Before the Hall of Fame, only one a few doors
   off (not a detour from the story); after it, any. Worked out every 5 game seconds. */
static int getErrand(Bot *b, FR *fr, const FRState *s, int here) {
    if (frFrames(fr) - b->getAt < 300 || oneOffTrip(b, fr, here)) return b->getNational;
    b->getAt = frFrames(fr), b->getNational = 0, b->getGift = -1;
    const DexPlan *p = dexNow(fr);
    int depth = frFlag(fr, 0x82C) ? 24 : 3;
    /* A gift for the team during the story (Lapras, Eevee, the Dojo's, a Magikarp that becomes Gyarados), the fleet's or not:
       each run takes each one or not by its trainer ID, so teams differ, and goes up to 8 doors for it. */
    const DexTable *t = dexTable(fr);
    uint32_t id = frTrainerIdNumber(fr);
    for (int i = 0; i < t->count && !frFlag(fr, 0x82C) && !b->getNational; i++) {
        const DexSource *g = &t->sources[i];
        if (g->how != DEX_GIFT || !g->script || g->map < 0 || frOwned(fr, g->species) || skipped(b, fr, g->script) || !dexOpen(fr, g->need)) continue;
        if (g->choice && dexChoice(fr, g->choice) != g->species) continue; /* one of the Dojo's two: only the one this run takes (see
                                       notMine), and neither once one's taken (the other's ball only says not to be greedy) */
        if (((id ^ (uint32_t)g->species * 2654435761u) >> 16 & 1) == 0) continue; /* this run passes on it */
        if (frMoney(fr) < scriptPrice(fr, g->script)) continue; /* (sold, not given: not without the money) */
        WorldRoute r;
        if (personInReach(fr, here, s->x, s->y, 8, g->map, g->script, &r)) b->getNational = g->species, b->getGift = i;
    }
    int nearest = 1000, gifted = b->getNational; /* the nearest errand, not the lowest number (run 3, in Cerulean Cave for Mewtwo,
                                       turned round for Zapdos, #145, and back, over and over) */
    for (int n = 1; n <= DEX_KANTO && !gifted; n++) {
        const DexEntry *e = &p->e[n];
        bool post = frFlag(fr, 0x82C); /* a one-off battle (the birds, Mewtwo): after the Hall of Fame, with a team for it */
        if (e->action != DEX_GET || !e->script || e->map < 0 || skipped(b, fr, e->script) ||
            (e->how != DEX_GIFT && e->how != DEX_TRADE && e->how != DEX_FOSSIL && !(e->how == DEX_STATIC && post)) ||
            (e->how == DEX_GIFT && frMoney(fr) < scriptPrice(fr, e->script)) || /* (the Magikarp salesman's: see scriptPrice) */
            (e->how == DEX_STATIC && !ballsHeld(b, fr) && frMoney(fr) < 1000 && !(n == 150 && frItemCount(fr, frItemId(fr, "MASTER BALL")))) ||
            (e->how == DEX_TRADE && post && dexKeepOne(fr, e->from)))
            continue; /* (a one-off with no balls to throw, nor the money for five: it'd only run, "back with more", and back; nor a
                         trade of the fleet's last of a kind a run lacks: kept to lend, see dexKeepOne) */
        /* a trade: what they want in the party; a fossil: in the bag, or with the scientist already (then back for it) */
        bool fought = false;
        for (int k = 0; k < b->goneCount; k++) fought |= b->gone[k] == n;
        if (e->how == DEX_STATIC && !strcmp(frMapLabel(fr, e->map >> 8, e->map & 255), "SeafoamIslands_B4F") && !frFlag(fr, 0x2D3))
            continue; /* Articuno: past B4F's current, stopped only by the boulders (0x2D3) */
        if (e->how == DEX_STATIC && (fought || staticGone(fr, e->map, e->script, here))) { /* (and it stays gone: not looked for again for a
                                       long while) */
            int slot = 1;
            for (int k = 1; k < 8; k++) slot = b->skipUntil[k] < b->skipUntil[slot] ? k : slot;
            if (here == e->map) {
                b->skip[slot] = e->script, b->skipUntil[slot] = frFrames(fr) + 600 * 3600;
                bool known = dexStaticLeft(fr, n, here); /* knocked out: it's back after the League's beaten again (see
                                       rematching); not while another of its kind is still on its map (Route 16's Snorlax) */
                for (int k = 0; k < b->goneCount; k++) known |= b->gone[k] == n;
                if (!known && b->goneCount < 4) b->gone[b->goneCount++] = n;
            }
            continue;
        } /* (knocked out: gone till the League's beaten again;
                                       run 6 stood where Zapdos had been) */
        bool has = e->how == DEX_GIFT || e->how == DEX_STATIC || (e->how == DEX_FOSSIL && (frHasItem(fr, e->param) || b->fossilGiven == n || amberMap(fr, e->param) >= 0));
        for (int i = 0; i < s->partyCount && !has && e->how == DEX_TRADE; i++) has = frNational(fr, s->party[i].speciesId) == e->from;
        if (!has && e->how == DEX_TRADE) { /* in the PC: fetched first (see decide) */
            static _Thread_local FRStored st[420];
            int count = frStored(fr, st, 420);
            for (int i = 0; i < count && !has; i++) has = frNational(fr, st[i].speciesId) == e->from;
        }
        WorldRoute r;
        int map = e->how == DEX_FOSSIL && !frHasItem(fr, e->param) && b->fossilGiven != n && amberMap(fr, e->param) >= 0 ? amberMap(fr, e->param) : e->map,
            reach = depth + (n == b->getWas ? 8 : 0); /* (further for the one it's on: run 4 went into Cinnabar's Center for
                                       Slowbro, one door further from the trade, gave it up, went out, and took it up again, for an hour) */
        bool someone = e->how == DEX_GIFT || e->how == DEX_TRADE; /* (someone to talk to, where they stand; a one-off's or a fossil's
                                       map, as before: boulders pushed aside still count where they started) */
        if (has && (someone ? personInReach(fr, here, s->x, s->y, reach, map, e->script, &r)
                            : here == map || worldRoute(fr, here, s->x, s->y, reach, ^bool(int m, int area) { return m == map; }, &r))) {
            int doors = here == map && !someone ? 0 : r.doors;
            if (n == b->getWas) doors -= 2; /* (the one it's on, a little ahead: not swapped for one as near) */
            if (doors < nearest) nearest = doors, b->getNational = n;
        }
    }
    DexEntry gotEntry = b->getNational ? errandEntry(b, fr) : (DexEntry){0};
    const DexEntry *got = b->getNational ? &gotEntry : NULL;
    if (got && got->how == DEX_FOSSIL && !frHasItem(fr, got->param) && b->fossilGiven != b->getNational && here == got->map) { /* handed over: it's revived
                                       once you've been away, so off for a minute, then back to the scientist for it */
        b->fossilGiven = b->getNational;
        int slot = 1;
        for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
        b->skip[slot] = got->script, b->skipUntil[slot] = frFrames(fr) + 3600;
        return b->getNational = b->getWas = 0;
    }
    if (b->getNational != b->getWas || (b->getNational && here != got->map))
        b->getWas = b->getNational, b->getSince = frFrames(fr); /* (the clock runs from getting there, not the walk) */
    if (b->getNational && frFrames(fr) - b->getSince > (got->how == DEX_STATIC ? 60 : 5) * 3600) { /* five game minutes and still not
                                       got (an hour for a one-off battle: balls run out, it goes for more): set aside for half an hour
                                       (the Dojo's two before its master's beaten, a trade that wants something else) */
        int slot = 1;
        for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
        b->skip[slot] = got->script, b->skipUntil[slot] = frFrames(fr) + 30 * 3600;
        b->getNational = b->getWas = 0;
    }
    return b->getNational;
}

/* On a one-off battle's map after the Hall of Fame, the plan's Pokémon still there (not set aside) and the way to it open (no
   puzzle left: see boulderPuzzle): it comes first, before the team's training, the League, and the team jobs' rest. Run 4,
   on Mt. Ember's summit with its boulders done, put Lickitung first to train and Lapras first for Moltres in turn, till its
   team jobs rested, then left to train for the League, which put the boulders back, over and over.
   So does the errand's trip off that map for balls to throw, with none in the bag, till it has them (oneOffTrip): off the map
   it was one errand among the rest, and the raise came first. Run 2 (FireRed, Squirtle), its Champion out of balls, put
   Blastoise first in the Power Plant for Electrode and set off for balls; on Route 10 the raise put Kabuto (or a Caterpie)
   first again, to train in the Power Plant, its best grass, and in it went, Blastoise first, and out, a door's width apart
   for ten minutes at a time: three stalls (PowerPlant (5,38) "Put BLASTOISE first in the party", Route10 (7,42) "Close the
   menus"). */
static bool atOneOff(Bot *b, FR *fr, const FRState *s) {
    if (!frFlag(fr, 0x82C) || b->mission != BOT_PLAY || boulderPuzzle(fr, s)) return false;
    int here = s->mapGroup << 8 | s->mapNum;
    const DexPlan *p = dexNow(fr);
    for (int n = 1; n <= DEX_KANTO; n++) { /* (as the errand sees it: one run from, out of balls, is still its errand, for more) */
        const DexEntry *e = &p->e[n];
        if (e->action == DEX_GET && e->how == DEX_STATIC && e->map == here && e->script && !dexHave(fr, n) && !skipped(b, fr, e->script) &&
            !staticGone(fr, here, e->script, here))
            return true;
    }
    return oneOffTrip(b, fr, here);
}

/* ---- Breeding at Four Island's Day Care ----
   What dexBreed picks (after the Hall of Fame: a species no run has to lend, the starters' first forms), hatched from a
   parent of its family and a Ditto: both into the party (from the PC, at the nearest Pokémon Center), left with the Day Care
   lady (YES, the party menu, STORE), walked about in the town till the old man outside has an egg (FLAG_PENDING_DAYCARE_EGG),
   the egg taken (YES), the parent taken back (the lady again: YES, its row in her list, YES to the fee; any egg waiting
   refused first, NO twice, or she won't), and walked about till it hatches (NO to a nickname). Ditto stays with her for the
   next. The game says where it's at (the Day Care, the party's eggs), so a restart picks it up where it was. */
typedef struct {
    int dcParent, dcDitto;  /* the Day Care's two places: whose is the parent's, whose Ditto's (-1: not there) */
    int deposit[2];         /* party slots to leave with her: the parent, Ditto (-1: already there, or not in the party) */
    int store;              /* who goes to the PC to make room (-1: no one can) */
    TeamPick fetch;         /* one to take out of the PC first */
} Breeding;

/* The job as the game stands (b->breedStep, and b->breedActive: a parent of its with her, or an egg in hand). mayStart: a new
   one can be taken up (not after a stall, nor on a one-off's map, nor for the League again). */
static int breedJob(Bot *b, FR *fr, const FRState *s, bool mayStart, Breeding *x) {
    static _Thread_local struct { const Bot *b; int step; bool active; Breeding x; } last; /* (see the misread below) */
    memset(x, 0, sizeof *x);
    x->dcParent = x->dcDitto = x->deposit[0] = x->deposit[1] = x->store = -1;
    b->breedActive = false;
    if (!frFlag(fr, 0x82C) || b->mission != BOT_PLAY || !sevii() || !dexOpen(fr, 1u << DEX_NEED_RAINBOW_PASS)) return b->breedStep = BREED_NONE;
    const DexTable *t = dexTable(fr);
    FRDaycare dc;
    frDaycare(fr, &dc);
    FRMonData read;
    for (int i = 0; i < s->partyCount + 2; i++) /* a Pokémon read mid-change (the game's frame not over at the screen's: an egg read
                                                   as no one, and it walked off to put "" in the PC): as it was a moment ago */
        if (i >= s->partyCount ? dc.species[i - s->partyCount] < 0 || dc.species[i - s->partyCount] >= 412
                               : !frPartyData(fr, i, &read) || s->party[i].speciesId <= 0 || s->party[i].speciesId >= 440) {
            if (last.b == b) *x = last.x, b->breedActive = last.active;
            return b->breedStep = last.b == b ? last.step : BREED_NONE;
        }
    int others = 0; /* (two that aren't Ditto: not this job's doing, but one goes back so Ditto can go in) */
    for (int i = 0; i < 2; i++) {
        int n = dc.species[i] ? frNational(fr, dc.species[i]) : 0;
        if (n && n == t->ditto) x->dcDitto = i;
        else if (n) x->dcParent = i, others++;
    }
    int eggs = 0, kind = x->dcParent >= 0 ? frNational(fr, dc.species[x->dcParent]) : 0;
    bool egg[6] = {0}, hatched[6] = {0}; /* (hatched: met at level 0, an egg once: a hatchling to lend) */
    for (int i = 0; i < s->partyCount; i++) eggs += egg[i] = eggIn(fr, i), hatched[i] = frPartyData(fr, i, &read) && !read.egg && !read.metLevel;
    if (frFrames(fr) - b->breedAt > 300 || frFrames(fr) < b->breedAt) { /* what to breed, every 5 game seconds */
        bool ditto = false;
        int parent = 0, e = dexBreed(fr, &parent, &ditto);
        b->breedFor = ditto ? e : 0, b->breedParent = parent; /* (no Ditto: the plan hunts one first) */
        b->breedAt = frFrames(fr);
    }
    int e = b->breedFor;
    bool kin = e && kind > 0 && kind < DEX_SPECIES && (t->egg[kind] == e || (t->egg[kind] == 29 && e == 32));
    b->breedActive = eggs > 0 || (x->dcParent >= 0 && kin); /* (under way for what it's breeding now: the fleet's claim on it, see
                                       shareFleet; an old parent still with her isn't one, and runs 1 and 3 both went for Oddish) */
    bool woman = !skipped(b, fr, frSym(fr, "FourIsland_PokemonDayCare_EventScript_DaycareWoman")), man = !skipped(b, fr, frSym(fr, "FourIsland_EventScript_DaycareMan"));
    bool fee = x->dcParent < 0 || frMoney(fr) >= dc.fee[x->dcParent]; /* her fee for the parent back (short: on without it, and the
                                       Mart's sale of valuables comes first, see decide) */
    int p = -1, d = -1; /* the parent and Ditto in the party (not eggs) */
    for (int i = 0; i < s->partyCount; i++) {
        int n = egg[i] ? 0 : frNational(fr, s->party[i].speciesId);
        if (n && n == t->ditto && d < 0) d = i;
        if (n && n != t->ditto && n < DEX_SPECIES && e && (t->egg[n] == e || (t->egg[n] == 29 && e == 32)) && t->breeds[n] && (p < 0 || n == b->breedParent)) p = i;
    }
    if (x->dcDitto >= 0) d = -1; /* (one's with her already: a second in the party, one of each run's two, isn't wanted for her, and is the best to
                                    put in the PC for room) */
    /* Who'd go to the PC to make room: not an egg, nor one to leave with her, nor one holding mail, nor the only one left that
       knows a field move (they only work from the party: the hatchling has its parent's Cut); the lowest level, then a
       hatchling (lent from the party there's no trip to the PC for it: run 5 put its Squirtle away, took it out again for the
       loan, and the PC's watchdog shut its PC jobs down half an hour), the lead last */
    for (int pass = 0; pass < 3 && x->store < 0; pass++)
        for (int i = 0; i < s->partyCount; i++) {
            if ((pass == 1) != hatched[i] || (pass != 1 && (i == 0) != (pass == 2)) || egg[i] || i == p || i == d || holdsMail(fr, i)) continue;
            bool only = false;
            for (int k = 0; k < 4; k++) {
                int mv = s->party[i].moves[k], knowers = 0;
                for (int j = 0; mv && teamHM(mv) && j < s->partyCount; j++)
                    for (int q = 0; j != i && j != p && j != d && !egg[j] && q < 4; q++) knowers += s->party[j].moves[q] == mv;
                only |= mv && teamHM(mv) && !knowers;
            }
            if (!only && (x->store < 0 || s->party[i].level < s->party[x->store].level)) x->store = i;
        }
    bool room = s->partyCount < 6;
    int step = BREED_NONE;
    /* The living dex wants more of this kind than the eggs in hand: the parent stays with her while up to three are (the steps that hatch them make the
       next, and each walk of egg cycles is the same for one as for three), then comes back for the walk till they hatch */
    bool more = e && kin && x->dcParent >= 0 && x->dcDitto >= 0 && man && eggs < 3 && livingOn(fr) && livingNow(fr)->make[e] > eggs;
    if (eggs && more)
        step = dc.egg ? (room ? BREED_EGG : BREED_STORE) : BREED_WALK;
    else if (eggs) /* the egg's in hand: the parent back (Ditto stays), then steps till it hatches; with the party full, the hatch
                 first (then one's put in the PC for it, see the store above) */
        step = x->dcParent >= 0 && woman && fee && room ? BREED_RETRIEVE : BREED_WALK;
    else if (dc.egg && kin && x->dcDitto >= 0 && man) /* the old man has it */
        step = room ? BREED_EGG : BREED_STORE;
    else if (x->dcParent >= 0 && (!kin || others > 1) && woman && fee) /* done with that one (or another's to breed now): back */
        step = room ? BREED_RETRIEVE : BREED_STORE;
    else if (e && kin && x->dcDitto >= 0 && man) /* both with her: steps till there's an egg */
        step = BREED_WALK;
    else if (e && woman && (mayStart || b->breedActive)) { /* the parent and Ditto to leave with her */
        x->deposit[0] = x->dcParent < 0 ? p : -1, x->deposit[1] = x->dcDitto < 0 ? d : -1;
        bool needParent = x->dcParent < 0 && p < 0, needDitto = x->dcDitto < 0 && d < 0;
        if (!needParent && !needDitto) step = BREED_DEPOSIT;
        else { /* out of the PC first (the parent first) */
            static _Thread_local FRStored st[420];
            int count = frStored(fr, st, 420), pick = -1;
            for (int i = 0; i < count; i++) {
                int n = frNational(fr, st[i].speciesId);
                bool want = needParent ? n != t->ditto && n < DEX_SPECIES && t->breeds[n] && (t->egg[n] == e || (t->egg[n] == 29 && e == 32)) : n == t->ditto;
                if (want && (pick < 0 || (needParent && n == b->breedParent && frNational(fr, st[pick].speciesId) != b->breedParent))) pick = i;
            }
            bool inHand = x->deposit[0] >= 0 || x->deposit[1] >= 0;
            if (pick >= 0 && (room || (!inHand && x->store >= 0))) {
                x->fetch = (TeamPick){true, -1, st[pick].box, st[pick].slot, st[pick].speciesId, st[pick].level, st[pick].level, 0, ""};
                memcpy(x->fetch.name, st[pick].species, sizeof x->fetch.name);
                step = BREED_FETCH;
            } else if (pick >= 0 && inHand) /* the party's full: the one in hand left with her first, which makes the room (rather
                                               than put one of the team away: run 1's were the lead and those with field moves) */
                step = BREED_DEPOSIT;
        }
    }
    if (step == BREED_STORE && x->store < 0) step = eggs ? BREED_WALK : BREED_NONE; /* (no one to put away: on without) */
    if ((step == BREED_RETRIEVE || step == BREED_DEPOSIT) && dc.egg) /* an egg waiting that isn't wanted (one's in hand, or it's
                                       done with that pair): while it waits she only says her husband was looking for you, so NO to
                                       him first, twice (run 3 asked her for Charizard back 60 times in two minutes) */
        step = man ? BREED_REJECT : eggs ? BREED_WALK : BREED_NONE;
    /* Under way and nothing to show for it in 90 game minutes (an egg, a hatch, one left with her or taken back): set aside two
       hours, whatever it was at (each stall's 10 minutes; walking's steps count as progress, see decide), and then tried again
       from where the game is */
    static _Thread_local struct { const Bot *b; uint32_t key; } seen;
    uint32_t key = dc.species[0] * 7919u + dc.species[1] * 31u + eggs * 3u + s->partyCount + (dc.egg ? 1000003u : 0) + e * 65537u;
    if (frFrames(fr) < b->breedRest && frFrames(fr) + 120 * 3600 >= b->breedRest) step = BREED_NONE;
    if (seen.b != b || seen.key != key || step == BREED_NONE) seen.b = b, seen.key = key, b->breedSince = frFrames(fr);
    if (step != BREED_NONE && frFrames(fr) - b->breedSince > 90 * 3600)
        b->breedRest = frFrames(fr) + 120 * 3600, b->breedSince = frFrames(fr), step = BREED_NONE;
    last.b = b, last.step = step, last.active = b->breedActive, last.x = *x;
    return b->breedStep = step;
}

/* A walk for an egg or a hatch counts as getting somewhere: the eggs' cycles gone down, and the Day Care's steps while both
   are there and no egg's waiting (one is, and it's the old man that's wanted: a stall if it never gets to him). */
static long breedProgress(FR *fr) {
    long n = 0;
    FRMonData d;
    for (int i = 0; i < 6 && frPartyData(fr, i, &d); i++)
        if (d.egg) n += 255 - d.friendship;
    FRDaycare dc;
    if (frDaycare(fr, &dc) && dc.species[0] && dc.species[1] && !dc.egg) n += (dc.steps[0] + dc.steps[1]) / 256;
    return n;
}

/* Talking with the Day Care's people: her YES / NO questions and the old man's, by what they ask (the question's text). */
static int breedAnswer(Bot *b, FR *fr, uint32_t text) {
    const char *q = frSymName(fr, text);
    int step = b->breedStep;
    bool yes = b->talking, ours = q && !strncmp(q, "DayCare_Text_", 13); /* (another's question: as for any talk) */
    if (!ours) {
    } else if (strstr(q, "WouldYouLikeUsToRaiseMon") || strstr(q, "WeCanRaiseOneMore")) yes = step == BREED_DEPOSIT;
    else if (strstr(q, "TakeYourMonBack") || strstr(q, "ItWillCostX")) yes = step == BREED_RETRIEVE;
    else if (strstr(q, "TakeOtherOneBackToo")) yes = false; /* (Ditto stays for the next) */
    else if (strstr(q, "DoYouWantEgg") || strstr(q, "IWillKeepDoYouWantIt")) yes = step == BREED_EGG;
    snprintf(b->goal, sizeof b->goal, "%s: %s", ours ? "Day Care" : "Asked", yes ? "YES" : "NO");
    return press(b, yes ? FR_A : FR_B, 4, 12, yes ? "YES" : "NO");
}

static int decide(Bot *b, FR *fr) {
    FRState s;
    frState(fr, &s);
    /* A soft reset for a legendary (the user's rule allows them for one-chance Pokémon): on its map, not yet caught, the game's
       kept as it is; knocked out (its own "fought" flag set, not owned), that's put back and it's tried again, a little later each
       time so the battle goes differently. FireRed and LeafGreen never bring a knocked-out bird or Mewtwo back (the League again
       only resets Navel Rock's and Birth Island's: 0x2F5-0x2F7), and runs 1 and 3 lost Zapdos and Moltres that way.
       The game kept is from just before the one-off about to be fought: kept on the map's first free step (for the first of
       them there, by number), then again on the tile beside each one still there as the bot steps up to it. With the Power
       Plant's two, kept for Electrode alone, Electrode's knock-out was put back but had already been counted gone (below) and
       was set aside, and Zapdos was fought on a game kept before Electrode's battle that the reset never looked at: a Zapdos
       knocked out there was lost for good. Put back, it's no longer counted gone, nor set aside. (who, x, y: the map's one-offs
       still there and where they stand; tries: by national number, 40 each.) */
    static _Thread_local struct { const Bot *b; int species, map, count, who[4], x[4], y[4], keptX, keptY; uint16_t tries[DEX_KANTO + 1];
                                  uint32_t script, whoScript[4], trainer; long waitUntil; char path[256]; } sr; /* (script: whose battle it's kept
                                  for, as the plan had it then: the plan moves on to another of its kind once it's gone, Route 16's
                                  Snorlax to Route 12's, and the one to put back is this one) */
    uint32_t trainerNow = s.partyCount ? (uint32_t)frTrainerIdNumber(fr) : 0; /* (a new game, after a blackout, has its own trainer, and the Bot's the same address: what was kept for the game
                                       that ended isn't put back into this one, which would give it back) */
    if (sr.b != b || (trainerNow && sr.trainer && sr.trainer != trainerNow)) {
        if (sr.b == b) remove(sr.path);
        memset(&sr, 0, sizeof sr), sr.b = b, snprintf(sr.path, sizeof sr.path, "%s/frlg-soft-%p.state", getenv("TMPDIR") ?: "/tmp", (void *)b);
    }
    if (trainerNow && !sr.trainer) sr.trainer = trainerNow;
    static _Thread_local int noReload = -1;
    if (noReload < 0) noReload = getenv("FR_NORELOAD") != NULL;
    reloadFor = sr.species && sr.tries[sr.species] < ONEOFF_TRIES && b->mission == BOT_PLAY && !noReload ? sr.species : 0; /* (for battle: a catch can be put back; FR_NORELOAD: a test's, none to put back) */
    /* Every one of them down against the one-off the game's kept for (a long catch with no healing: 3 of 20 with Ultra Balls and 8 of 20 with Poké Balls, the
       suite's Moltres, Charizard Lv 96 and five far behind it): put back like a knock-out (the rule's: soft resets for a legendary), not a blackout, which is
       the game over. And a catch with no balls left, which battle decided: the same, and its balls with it (only the catch that comes off costs any), a
       little later each try so the battle goes differently. */
    bool wiped = s.whiteout && s.partyCount && reloadFor && b->foeOnce && !b->trainerBattle && frNational(fr, b->foeSpecies) == reloadFor && !b->blackedOut;
    if (b->retreat || wiped) {
        b->retreat = false;
        if (reloadFor && (s.battle || wiped) && frLoadState(fr, sr.path)) {
            int tries = ++sr.tries[sr.species];
            sr.waitUntil = frFrames(fr) + 30 + 37 * tries % 3900; /* (the wait that makes each try's battle go differently: it grew by 37 a try past the 4,000 frames the check
                                       below allows from the 108th, and then there was none, the same battle again each time, 400 tries that were 107) */
            for (int k = 0; k < 8; k++)
                if (b->catchTally[k].species == sr.species) memset(&b->catchTally[k], 0, sizeof b->catchTally[k]); /* (the balls put back aren't tries) */
            if (tries >= ONEOFF_TRIES) restOneOff(b, fr, sr.script), sr.tries[sr.species] = 0; /* (this many and none caught: see ONEOFF_TRIES) */
            char name[16];
            frSpeciesName(fr, sr.species, name);
            snprintf(b->goal, sizeof b->goal, "Soft reset: back to before %s (try %d)", name, tries + 1);
            because(b, wiped ? "Every one of them went down: the game as it was before the battle, balls and all, not a blackout" : "No balls left: the game as it was before the battle, balls and all");
            b->throws = 0, b->healItem = 0, b->switchTo = -1, b->movedAt = b->progressAt = b->getSince = frFrames(fr); /* (each try its own hour, see getErrand) */
            b->statusFoe = b->statusTries = b->statusTurn = 0; /* (and its own sleep and paralysis tries: the count ran up over the tries and then none was made) */
            return press(b, 0, 0, 1, "-");
        }
        if (sr.species) sr.tries[sr.species] = ONEOFF_TRIES; /* (the game kept won't load: no more of this, or it asks every frame) */
    }
    if (frFlag(fr, 0x82C) && s.overworld && !s.battle && b->mission == BOT_PLAY) {
        int here = s.mapGroup << 8 | s.mapNum;
        const DexPlan *p = dexNow(fr);
        if (sr.species && dexHave(fr, sr.species)) sr.tries[sr.species] = 0, sr.species = 0, remove(sr.path); /* caught */
        if (sr.species && here != sr.map && !s.locked) sr.species = 0, remove(sr.path); /* (left its map: a new keep next time) */
        if (sr.species && here == sr.map && !s.locked) {
            if (staticGone(fr, sr.map, sr.script, here) && sr.tries[sr.species] < ONEOFF_TRIES && frLoadState(fr, sr.path)) { /* knocked out: back */
                int tries = ++sr.tries[sr.species];
                sr.waitUntil = frFrames(fr) + 30 + 37 * tries % 3900;
                for (int k = 0; k < b->goneCount; k++)
                    if (b->gone[k] == sr.species) b->gone[k--] = b->gone[--b->goneCount];
                for (int k = 0; k < 8; k++)
                    if (b->skip[k] == sr.script) b->skipUntil[k] = 0;
                if (tries >= ONEOFF_TRIES) restOneOff(b, fr, sr.script), sr.tries[sr.species] = 0; /* (see ONEOFF_TRIES; after the clearing above, which would take the rest off) */
                char name[16];
                frSpeciesName(fr, sr.species, name); /* (national is the species number for the first 251) */
                snprintf(b->goal, sizeof b->goal, "Soft reset: back to before %s (try %d)", name, tries + 1);
                because(b, "It's gone (knocked out; Snorlax, any end but a catch), and it never comes back: the game as it was before the battle");
                b->throws = 0, b->movedAt = b->progressAt = frFrames(fr);
                b->statusFoe = b->statusTries = b->statusTurn = 0;
                return press(b, 0, 0, 1, "-");
            }
        }
        if (sr.species && frFrames(fr) < sr.waitUntil && frFrames(fr) + 4000 > sr.waitUntil) { /* a little later each try */
            snprintf(b->goal, sizeof b->goal, "Soft reset: a moment before the next try");
            b->movedAt = b->progressAt = frFrames(fr);
            return press(b, 0, 0, 1, "-");
        }
        if (!sr.species && !s.locked) {
            static _Thread_local FRMap at;
            int mapped = 0; /* (read once there's one here: 1, or -1 if it couldn't be) */
            sr.count = 0;
            for (int n = 1; n <= DEX_KANTO; n++)
                if (p->e[n].action == DEX_GET && p->e[n].how == DEX_STATIC && p->e[n].map == here && !dexHave(fr, n) &&
                    !staticGone(fr, here, p->e[n].script, here)) {
                    if (!mapped) mapped = frMapAt(fr, s.mapGroup, s.mapNum, &at) ? 1 : -1;
                    if (mapped > 0 && sr.count < 4 && findPerson(fr, &at, p->e[n].script, &sr.x[sr.count], &sr.y[sr.count]))
                        sr.whoScript[sr.count] = p->e[n].script, sr.who[sr.count++] = n;
                    if (!sr.species && frSaveState(fr, sr.path))
                        sr.species = n, sr.map = here, sr.script = p->e[n].script, sr.waitUntil = 0, sr.keptX = s.x, sr.keptY = s.y;
                }
        }
        for (int k = 0; sr.species && here == sr.map && !s.locked && k < sr.count; k++) /* beside one still there: kept again, for it */
            if (abs(s.x - sr.x[k]) + abs(s.y - sr.y[k]) == 1 && (sr.who[k] != sr.species || s.x != sr.keptX || s.y != sr.keptY) &&
                !dexHave(fr, sr.who[k]) && !staticGone(fr, here, sr.whoScript[k], here)) {
                if (frSaveState(fr, sr.path)) sr.species = sr.who[k], sr.script = sr.whoScript[k], sr.keptX = s.x, sr.keptY = s.y;
                break;
            }
    }
    if (frFlag(fr, 0x82C) && frFrames(fr) % 60 == 0) { /* knocked out for good (no soft reset kept, or out of tries): not looked for
                                       again (the League doesn't bring it back: see the soft reset above) */
        const DexPlan *p = dexNow(fr);
        int here = s.mapGroup << 8 | s.mapNum;
        for (int n = 1; n <= DEX_KANTO; n++)
            if (p->e[n].action == DEX_GET && p->e[n].how == DEX_STATIC && !(n == sr.species && sr.tries[n] < ONEOFF_TRIES) &&
                staticGone(fr, p->e[n].map, p->e[n].script, here)) { /* (from anywhere: run 1, restarted by a deploy, forgot Moltres
                                       was knocked out and never went back; not the one the soft reset's about to put back) */
                bool known = dexStaticLeft(fr, n, here); /* (not while another of its kind is still on its map: the plan,
                                       cached, can still name the one that's gone) */
                for (int k = 0; k < b->goneCount; k++) known |= b->gone[k] == n;
                if (!known && b->goneCount < 4) b->gone[b->goneCount++] = n;
            }
    }
    if (s.overworld && !s.battle && s.partyCount) /* (see ballsOut: the walk and the sail to a Mart only with none in the bag) */
        ballsOut = frFlag(fr, 0x82C) && !ballsHeld(b, fr) && (frMoney(fr) < 1000 || !martWay(b, fr, s.mapGroup << 8 | s.mapNum, s.x, s.y));
    rematching = false; /* (only once it's ready for all of them: see leagueReady) */
    bool shut = frFlag(fr, 0x840) && !frFlag(fr, 0x844); /* the League's shut from the National Dex till Celio's machine links with
                                       Hoenn (the Plateau's door guard: Lorelei's away), and a rematch waited at its door for good */
    (void)shut; /* (a knocked-out legendary no longer sends it back to the League: it never comes back in FireRed and LeafGreen) */
    rematching = rematching || dexRematch(b, fr, &s); /* (and for Oak's National Dex scene) */
    b->forMoney = !rematching && moneyRematch(b, fr, &s);
    rematching = rematching || b->forMoney; /* (and for its prize money) */
    if (rematching && strncmp(frMapLabel(fr, s.mapGroup, s.mapNum), "PokemonLeague_", 14) && !rematchStocked(fr)) /* the one place every way into the League
                                       again passes (dexRematch, moneyRematch): not with a thin bag (see rematchStocked), nor training for it; half an hour, then
                                       looked at again (inside it's one way, on to the Champion: below) */
        rematching = b->forMoney = false, b->rematchAfter = frFrames(fr) + 30 * 3600, memset(&b->pick, 0, sizeof b->pick), b->pick.partySlot = -1; /* (and no one
                                       left in training for it) */
    if (rematching && !strcmp(frMapLabel(fr, s.mapGroup, s.mapNum), "PokemonLeague_HallOfFame"))
        b->goneCount = 0, rematching = false, memset(b->skipUntil, 0, sizeof b->skipUntil); /* (back: look for them again) */
    else if (frFlag(fr, 0x82C) && !strncmp(frMapLabel(fr, s.mapGroup, s.mapNum), "PokemonLeague_", 14)) rematching = true; /* in the League
                                       after the Hall of Fame, its doors shut behind: on to the Champion, the only way out (runs 3 and 6,
                                       restarted inside by a deploy, forgot why they'd come and waited in Bruno's and Lorelei's rooms) */
    /* After the Hall of Fame it must never black out: heal at 70%, and run from the wild at half HP */
    if (frFlag(fr, 0x82C)) b->healAt = b->healAt < 70 ? 70 : b->healAt, b->runAt = b->runAt < 50 ? 50 : b->runAt;
    if (!b->scopeItem) b->scopeItem = frItemId(fr, "SILPH SCOPE");
    ghostsHidden = !frHasItem(fr, b->scopeItem);
    if (s.partyCount && b->mission == BOT_PLAY && s.overworld && !s.battle) teamWants(b, fr, &s);
    bool aside[DEX_SPECIES] = {0}; /* what its long catches have set aside a while (see catchTry), for the plan */
    for (int i = 0; i < 8; i++)
        if (b->catchTally[i].species > 0 && b->catchTally[i].species < DEX_SPECIES && catchAside(b, fr, b->catchTally[i].species))
            aside[b->catchTally[i].species] = true;
    dexAside(aside);
    if (s.partyCount && frFrames(fr) - b->dexAt > 120) b->dex = *dexNow(fr), b->dexAt = frFrames(fr); /* the plan, for showing */
    storyFrom = b->storyFrom;
    if (!b->storyDone && b->mission == BOT_PLAY && s.partyCount) /* where the story's at from the start (the window shows the next
                                                                    step), not only once the story's next */
        while (b->storyDone < STORY_COUNT && stepDone(fr, &s, b->storyDone)) b->storyDone++;
    if ((b->mission == BOT_CATCH || b->mission == BOT_PLAY) && s.overworld && !s.battle) {
        int owned = 0;
        for (int n = 1; n <= 386; n++) owned += frOwned(fr, n);
        if (b->startOwned < 0) b->startOwned = owned;
        b->caught = owned - b->startOwned;
    }
    b->hasTarget = false;
    b->pathLength = 0;
    if (s.whiteout && s.partyCount && !b->blackedOut) { /* blacked out: this run is over, and the next one learns from it */
        b->blackedOut = b->done = true;
        if (b->trainerBattle) { /* outfought: who did it, and what we had (in the PC too) that would have answered it */
            static _Thread_local FRStored stored[420];
            static _Thread_local FRMon have[426];
            char theirs[13], answer[13] = "";
            int count = frStored(fr, stored, 420), n = 0;
            for (int i = 0; i < s.partyCount; i++) have[n++] = s.party[i];
            for (int i = 0; i < count; i++) {
                FRMon *m = &have[n++];
                memset(m, 0, sizeof *m);
                m->speciesId = stored[i].speciesId, m->level = stored[i].level;
                memcpy(m->moves, stored[i].moves, sizeof m->moves), memcpy(m->species, stored[i].species, sizeof m->species);
            }
            int a = teamAnswer(fr, have, n, b->foeTrainer, b->foeSpecies, fightLevel(fr, &s));
            b->lostNow[0] = b->foeTrainer, b->lostNow[1] = b->foeSpecies, b->lostNow[2] = a >= 0 ? have[a].speciesId : 0;
            frSpeciesName(fr, b->foeSpecies, theirs);
            if (a >= 0) snprintf(answer, sizeof answer, "%s", have[a].species);
            snprintf(b->lesson, sizeof b->lesson, "Lost to %s: %s", b->foe, a >= 0 ? answer : "nothing it had would have answered it");
            if (a >= 0) snprintf(b->lesson + strlen(b->lesson), sizeof b->lesson - strlen(b->lesson), " would have answered it");
            snprintf(b->goal, sizeof b->goal, "Blacked out! %s", b->lesson);
        } else { /* worn down by wild Pokémon: heal and run sooner */
            b->healAt = b->healAt + 10 < HEAL_MOST ? b->healAt + 10 : HEAL_MOST;
            b->runAt = b->runAt + 10 < RUN_MOST ? b->runAt + 10 : RUN_MOST;
            snprintf(b->lesson, sizeof b->lesson, "Next run heals at %d%% HP", b->healAt);
            snprintf(b->goal, sizeof b->goal, "Blacked out! %s", b->lesson);
        }
        because(b, "Every Pokémon fainted");
    }
    if (b->done) return press(b, 0, 0, 30, "-");
    if ((s.mapGroup << 8 | s.mapNum) != b->movedMap) b->repairs = 0;
    /* Moved: off this map, or (unless it's walking the grass on purpose) more than 2 tiles from where it last counted as
       moving; going round and round in a few tiles (the spinning floor) is standing still. */
    int reach = b->activity == BOT_HUNT || b->activity == BOT_TRAIN ? 0 : 2;
    if (s.battle || s.locked || !s.overworld || (s.mapGroup << 8 | s.mapNum) != b->movedMap || abs(s.x - b->movedX) + abs(s.y - b->movedY) > reach ||
        b->tradeReady) /* (waiting at the Cable Club for the other run isn't being stuck) */
        b->movedAt = frFrames(fr), b->movedMap = s.mapGroup << 8 | s.mapNum, b->movedX = s.x, b->movedY = s.y;
    if (s.overworld && !s.battle && !s.locked) { /* new ground (see Bot.tilesSeen) */
        uint32_t k = ((uint32_t)(s.mapGroup << 8 | s.mapNum) * 2654435761u ^ (uint32_t)s.x * 73856093u ^ (uint32_t)s.y * 19349663u) & 4095;
        if (!(b->tilesSeen[k >> 3] >> (k & 7) & 1)) b->tilesSeen[k >> 3] |= 1 << (k & 7), b->explored++;
    }
    if (b->storyDone > b->storyPeak) b->storyPeak = b->storyDone;
    long progress = b->wins + b->caught + 50L * b->storyPeak + 1000L * __builtin_popcount(s.badges) + b->explored / 8; /* only what can't go back: wins,
                                      not battles (crossing grass back and forth between two goals meets plenty, all run from); the story
                                      at its furthest, not as it stands (a boulder puzzle's steps come undone as its map's left, and Mt.
                                      Ember's summit, pushed, left and pushed again, counted each time: an hour's loop, never a stall) */
    progress += b->catchWork; /* (a long catch's tries, while they're getting somewhere: see catchTry) */
    for (int i = 0; i < s.partyCount; i++) progress += s.party[i].level;
    if (frFlag(fr, 0x82C)) progress += breedProgress(fr); /* (walking for an egg or a hatch: see breedProgress) */
    /* (a one-off's catch can take fifty balls at one a quarter-minute, past the 10 minutes a stall gets: Zapdos, 3 in 255, at 26%
       HP with nothing to put it to sleep, "No progress in 10 minutes: Catch ZAPDOS: throw a Poké Ball" from run 2's Power Plant
       saves; catchWork above counts those, and stops counting once a hopeless catch is set aside, where counting every ball
       thrown would hide a futile hunt till the money ran out; with the game kept to put it back to, every ball counts: the balls
       and the money come back with the put-back, and ONEOFF_TRIES ends it) */
    if (progress != b->progress || !s.partyCount || b->tradeReady) {
        if (progress - b->progress != (b->explored / 8 - b->exploredWas)) memset(b->tilesSeen, 0, sizeof b->tilesSeen); /* (real progress:
                                       the ground's new again; new ground alone keeps what it's seen, so a loop runs out of it) */
        b->exploredWas = b->explored / 8;
        b->progress = progress, b->progressAt = frFrames(fr), b->recentObject[0] = b->recentObject[1] = 0, b->recentHunt = false;
    }
    if (b->object && b->object != b->recentObject[0]) b->recentObject[1] = b->recentObject[0], b->recentObject[0] = b->object;
    b->recentHunt |= b->activity == BOT_HUNT;
    b->tradeReady = false; /* (until it's seen to be there, below) */
    /* Stalls back to back, before the Hall of Fame: the plans aren't getting out of it (run 4 went in and out of Rock Tunnel
       between Erika and training a Lv 7 Magikarp for the couple inside, for hours), so straight on with the story for 15 game
       minutes, into its fights, as a test's rush does (a loss is a lesson then; after the Hall of Fame, never) */
    static _Thread_local struct { const Bot *b; int streak; long last, until; } stall;
    if (stall.b != b) stall.b = b, stall.streak = 0, stall.until = 0;
    if (stall.until && (frFrames(fr) >= stall.until || frFrames(fr) < stall.last || frFlag(fr, 0x82C))) b->rush = false, stall.until = 0;
    if (frFrames(fr) - b->progressAt > 10 * 3600) { /* moving, maybe, but getting nowhere (two goals trading places, a
                                                       loop through doors): count it, and start its plans over */
        stall.streak = frFrames(fr) - stall.last < 25 * 3600 && frFrames(fr) >= stall.last ? stall.streak + 1 : 1, stall.last = frFrames(fr);
        if (stall.streak >= 2 && !frFlag(fr, 0x82C) && !b->rush) b->rush = true, stall.until = frFrames(fr) + 15 * 3600, b->ambush = 0;
        b->stuck++, b->progressAt = b->movedAt = frFrames(fr), b->repairs++;
        snprintf(b->stuckWhy, sizeof b->stuckWhy, "No progress in 10 minutes: %s", b->goal);
        b->quietUntil = frFrames(fr) + 30 * 3600; /* whatever two jobs were trading places, the side ones (raising, stones,
                                       gifts and trades, the six, training picks) rest half an hour: the story and the hunt go on */
        b->raiseUntil = 0, b->getNational = b->getWas = 0;
        worldForget(fr);
        memset(b->skipUntil, 0, sizeof b->skipUntil);
        /* (not the story's own next step: set aside, there's nothing else to do; run 2 sat an hour by the Secret Key) */
        const char *name = b->object ? frSymName(fr, b->object) : NULL;
        bool story = false;
        for (int k = 0; name && b->storyDone < STORY_COUNT && k < 4 && STORY[b->storyDone].targets[k]; k++)
            story |= strstr(name, STORY[b->storyDone].targets[k]) != NULL;
        if (b->object && !story) b->skip[0] = b->object, b->skipUntil[0] = frFrames(fr) + 60 * 3600; /* but not whatever it was after: an
                                                                                    hour on, with everything else tried first */
        /* ...and kept through what starts over: the second stall on the same thing sets it aside for hours, as does one on the
           same post-game story step (never a step before the Hall of Fame: the story needs it) */
        rememberStall(b, fr);
        memset(b->scenes, 0, sizeof b->scenes), memset(b->sceneMaps, 0, sizeof b->sceneMaps);
        b->avoidCount = b->noWay = 0, b->sticky = 0, b->todoAt = -100000;
    }
    if (frFrames(fr) - b->movedAt > 2 * 3600) { /* self-repair: free to walk, yet still for two game minutes, whatever the reason
                                                   (no plan, a way it thinks is shut): forget every way, target and tile it
                                                   gave up on and plan afresh. Still stuck after that, it leaves this map by
                                                   any door it can reach (below). */
        worldForget(fr);
        memset(b->skipUntil, 0, sizeof b->skipUntil);
        b->avoidCount = b->noWay = 0, b->sticky = 0, b->todoAt = -100000, b->movedAt = frFrames(fr), b->repairs++;
        memset(b->scenes, 0, sizeof b->scenes), memset(b->sceneMaps, 0, sizeof b->sceneMaps);
        b->stuck++;
        rememberStall(b, fr);
        b->quietUntil = frFrames(fr) + 30 * 3600; /* the side jobs (a stone, Porygon, raising, the six) rest half an hour, as after a
                                       10-minute stall: run 2 stood in One Island's Center for "a Fire Stone in Celadon", no way there */
        snprintf(b->stuckWhy, sizeof b->stuckWhy, "Still for 2 minutes: %s", b->goal);
        snprintf(b->goal, sizeof b->goal, "Stuck: starting its plans over");
        because(b, "Two minutes on one tile");
        return press(b, 0, 0, 20, "wait");
    }
    FRSlots sl;
    if (s.partyCount && frSlots(fr, &sl)) return slots(b, fr, &sl); /* (B, as for a screen it doesn't know, would ask to quit) */
    FRMenu mu;
    if (b->optioning && s.battle) b->optioning = false; /* (a battle came first, as START was swallowed by a trainer's sight: not a try that got nowhere) */
    if (b->optioning && !s.battle) { /* the game's own options: START, OPTION, TEXT SPEED, BATTLE SCENE, B (see optionsMenus) */
        bool up = frMenu(fr, &mu) != 0, late = frFrames(fr) - b->optionsAt > 30 * 60;
        if (late && !up) b->optioning = false, b->optionsRest = optionsSet(fr) ? 0 : frFrames(fr) + (++b->optionsTries < 2 ? 10 : 120) * 3600;
        else if (up || (!s.overworld && !late)) return optionsMenus(b, fr, &mu, late);
        else if (optionsSet(fr)) { /* saved: START's menu comes back up over the field once it has faded in (optionsMenus closes it) */
            if (s.locked) return press(b, 0, 0, 4, "-");
            b->optioning = false, b->optionsTries = 0;
        } else if (!s.locked) return press(b, FR_START, 4, 12, "START"); /* (the first press may have gone as it stepped) */
    }
    if (b->healing && s.partyCount && !s.battle && (frMenu(fr, &mu) || !s.overworld) && !mu.battle) return healMenus(b, fr, &s, &mu);
    if (b->teaching && s.partyCount && !s.battle && (frMenu(fr, &mu) || !s.overworld) && !mu.battle) {
        if (!mu.menu) return press(b, FR_A, 4, 12, "A"); /* a message between screens ("Which move should be forgotten?") */
        /* the step that opened them: once that move's known it backs out (not on to the next HM, with this learner) */
        return teachMenus(b, fr, &s, &mu, STORY[b->teachStep].item, STORY[b->teachStep].move);
    }
    int fish = frFishing(fr);
    if (fish >= 0) { /* the line's out: nothing while the dots come (A then reels in nothing), A through what follows */
        b->fishing = false, b->activity = BOT_HUNT;
        snprintf(b->goal, sizeof b->goal, fish >= FR_FISH_HOOKED ? "Fishing: reel it in" : "Fishing with the %s", dexHowName(b->huntHow));
        if (fish >= FR_FISH_HOOKED) return press(b, FR_A, 2, 2, "A");
        return press(b, 0, 0, 1, "-");
    }
    if (b->fishing && frFrames(fr) - b->fishingAt > 600) { /* the menus never got there: from the field again, and not from this tile (the game refuses the rod at some
                                       shores: see noFish) */
        b->fishing = false;
        if (noFish.b == b && noFish.usedAt >= b->fishingAt) noFishAdd(b, s.mapGroup << 8 | s.mapNum, s.x, s.y); /* (only if the rod was used: a swallowed START, a battle,
                                       isn't a refusal) */
    }
    if (b->fishing && s.partyCount && !s.battle && (frMenu(fr, &mu) || !s.overworld) && !mu.battle) return rodMenus(b, fr, &mu);
    FRShop mart;
    if (s.bag && b->shopping && b->talking && frShop(fr, &mart) >= FR_SHOP_SELL) return shop(b, fr, &mart); /* the bag a Mart's SELL opened */
    if (s.bag) { /* the bag, opened from a battle to throw a ball (Poké Balls pocket, 2) or heal (Items, 0): the pocket, the
                    item's slot, A to pick, A to use. Out of one, B: healItem outlives a field heal or a Repel, and on the
                    field's bag (a rod's, given up on) it once pressed left at a message for good. */
        bool heal = b->inBattle && !b->throwing && b->healItem;
        int pocket, index, want = heal ? 0 : 2, slot = frBagSlot(fr, want, heal ? b->healItem : b->ball);
        if (!b->inBattle || (!b->throwing && !heal) || slot < 0 || !frBagCursor(fr, &pocket, &index)) return press(b, FR_B, 4, 12, "B");
        snprintf(b->goal, sizeof b->goal, heal ? "Get a healing item out of the bag" : "Get a Poké Ball out of the bag");
        if (pocket != want) return press(b, pocket < want ? FR_RIGHT : FR_LEFT, 4, 12, pocket < want ? "right" : "left");
        if (index != slot) return press(b, index < slot ? FR_DOWN : FR_UP, 4, 8, index < slot ? "down" : "up");
        if (heal) b->itemTries = b->itemKey == b->planKey ? b->itemTries + 1 : 1, b->itemKey = b->planKey; /* (see battle) */
        return press(b, FR_A, 4, 16, "A");
    }
    /* flying: there (on the town's map, free to walk) ends it; half a minute without, it's given up */
    if (b->flyTo >= 0) {
        if (s.overworld && !s.locked && (s.mapGroup << 8 | s.mapNum) == towns[b->flyTo].map) b->flyTo = -1;
        else if (frFrames(fr) - b->flyAt > 1800) /* (and not again for a while, nor to there) */
            b->flyBad = b->flyTo, b->flyBadUntil = frFrames(fr) + 30 * 3600, b->flyTo = -1, b->flyCheck = frFrames(fr) + 3 * 3600;
        else if (s.partyCount && !s.battle && (frMenu(fr, &mu) || !s.locked || !s.overworld))
            return flyMenus(b, fr, &s, &mu); /* (a message up on the field: read on as usual, below) */
    }
    int flyX, flyY;
    if (b->flyTo < 0 && !s.battle && frFlyCursor(fr, &flyX, &flyY)) /* Fly's map up with nowhere to go (a flight given up): off it */
        return press(b, FR_B, 4, 12, "B: off Fly's map");
    if (b->fieldMove) { /* a field move from the party menu (a STEP_FIELD's), half a minute at most */
        if (frFrames(fr) - b->fieldAt > 1800) b->fieldMove = 0;
        else if (s.partyCount && !s.battle && (frMenu(fr, &mu) || !s.locked || !s.overworld)) return fieldMenus(b, fr, &s, &mu);
    }
    /* an in-game trade's party screen: the one they want */
    if (b->getNational && s.partyCount && frMenu(fr, &mu) && mu.menu == FR_MENU_PARTY && !mu.battle) {
        DexEntry errand = errandEntry(b, fr);
        const DexEntry *e = &errand;
        int slot = -1;
        for (int i = 0; i < s.partyCount && e->how == DEX_TRADE && slot < 0; i++)
            if (frNational(fr, s.party[i].speciesId) == e->from) slot = i;
        if (slot >= 0) {
            snprintf(b->goal, sizeof b->goal, "Trade %s", s.party[slot].species);
            return mu.cursor != slot ? press(b, mu.cursor < slot ? FR_DOWN : FR_UP, 4, 8, mu.cursor < slot ? "down" : "up") : press(b, FR_A, 4, 16, "A");
        }
    }
    /* the Day Care lady's party screen: the parent, then Ditto (A on them, A on STORE) */
    if (b->breedStep == BREED_DEPOSIT && s.partyCount && frMenu(fr, &mu) && (mu.menu == FR_MENU_PARTY || mu.menu == FR_MENU_PARTY_ACTIONS) && !mu.battle &&
        !strcmp(frMapLabel(fr, s.mapGroup, s.mapNum), "FourIsland_PokemonDayCare")) {
        const DexTable *t = dexTable(fr);
        FRDaycare dc;
        frDaycare(fr, &dc);
        bool parentThere = false, dittoThere = false;
        for (int i = 0; i < 2; i++) {
            int n = dc.species[i] ? frNational(fr, dc.species[i]) : 0;
            dittoThere |= n && n == t->ditto, parentThere |= n && n != t->ditto;
        }
        int slot = -1, e = b->breedFor;
        FRMonData read;
        for (int i = 0; i < s.partyCount; i++)
            if (!frPartyData(fr, i, &read)) return press(b, 0, 0, 2, "wait"); /* (read mid-change: see breedJob) */
        for (int pass = 0; pass < 2 && slot < 0; pass++) /* (the parent first) */
            for (int i = 0; i < s.partyCount && slot < 0; i++) {
                int n = eggIn(fr, i) ? 0 : frNational(fr, s.party[i].speciesId);
                bool parent = n && n != t->ditto && n < DEX_SPECIES && t->breeds[n] && (t->egg[n] == e || (t->egg[n] == 29 && e == 32));
                if (pass ? n && n == t->ditto && !dittoThere : parent && !parentThere) slot = i;
            }
        b->activity = BOT_TEAM;
        if (slot < 0) return snprintf(b->goal, sizeof b->goal, "Day Care: no one else to leave"), press(b, FR_B, 4, 12, "B");
        snprintf(b->goal, sizeof b->goal, "Leave %s at the Day Care", s.party[slot].species);
        if (mu.menu == FR_MENU_PARTY) return pickRow(b, mu.cursor, slot, s.party[slot].species);
        if (!mu.count) return press(b, 0, 0, 2, "wait"); /* (its list still being made) */
        for (int i = 0; i < mu.count; i++)
            if (mu.items[i] == 14) return pickRow(b, mu.cursor, i, "STORE"); /* (MENU_STORE) */
        return press(b, FR_B, 4, 12, "B");
    }
    /* a script's list of choices, with one wanted (b->choiceRow: the Game Corner's coins and prizes, the Seagallop's ports): that
       row, once; not the floor list of a lift talked to on the way there (its floor: see the panel, below) */
    if (s.partyCount && b->choiceRow >= 0 && b->teamOp != TEAM_FETCH && !b->elevatorTo && frMenu(fr, &mu) && mu.menu == FR_MENU_CHOICE && !mu.battle) {
        if (b->sailRows && b->sailRows < FERRY_PAGE && mu.count == FERRY_PAGE && frVar(fr, 0x4076) >= 5) { /* the Rainbow Pass's first
                                       page, the port on the second: OTHER (its 5th row) */
            snprintf(b->goal, sizeof b->goal, "Sail to %s: the next page", PORTS[b->sailTo].name);
            return pickRow(b, mu.cursor, mu.cursor == -1 ? 0 : 4, "OTHER");
        }
        if (b->sailRows && mu.count != b->sailRows) /* not the Seagallop's list it worked out: EXIT, the last row, and no sailing
                                                        for half an hour (rather than off to the wrong island) */
            b->choiceRow = mu.count - 1, b->sailRows = 0, b->ferryRest = frFrames(fr) + 30 * 3600;
        if (b->sailRows) snprintf(b->goal, sizeof b->goal, "Sail to %s", PORTS[b->sailTo].name);
        else snprintf(b->goal, sizeof b->goal, "Choose row %d", b->choiceRow + 1);
        if (mu.cursor == b->choiceRow && b->sailRows) { /* a sailing: four in 10 game minutes is going round (the Lostelle errand has
                                                           three), and the ferry rests half an hour */
            long first = b->sailAt[b->sailIx % 4];
            b->sailAt[b->sailIx++ % 4] = frFrames(fr);
            if (first && frFrames(fr) - first < 10 * 3600) b->ferryRest = frFrames(fr) + 30 * 3600;
        }
        if (mu.cursor == b->choiceRow) b->choiceRow = -1, b->sailRows = 0;
        return pickRow(b, mu.cursor, mu.cursor == -1 ? 0 : b->choiceRow < 0 ? mu.cursor : b->choiceRow, "this one");
    }
    /* the field's menus: START, the party screen, the PC, while sorting the team out (B out of them otherwise) */
    if (s.partyCount && frMenu(fr, &mu) && !mu.battle && mu.menu <= FR_MENU_BOX_EXIT && (mu.menu != FR_MENU_CHOICE || b->teamOp == TEAM_FETCH))
        return organize(b, fr, &s, &mu);
    if (mu.menu == FR_MENU_FORGET_MOVE) { /* the move to forget (or the new one, 4: don't learn it) */
        evolutionForget(b, fr, &s);
        int target = b->forget >= 0 ? b->forget : 4;
        snprintf(b->goal, sizeof b->goal, target < 4 ? "Forget a move for a stronger one" : "Don't learn the new move");
        if (mu.cursor != target) return press(b, mu.cursor < target ? FR_DOWN : FR_UP, 4, 8, mu.cursor < target ? "down" : "up");
        return press(b, FR_A, 4, 16, "A");
    }
    if (s.partyMenu && !mu.battle) /* the field's party screen mid-swap; B now and then, for a message nothing's reading (a save
                                      made on "It won't have any effect", resumed by a bot that wasn't healing, waited for good) */
        return b->presses++ % 30 < 29 ? press(b, 0, 0, 4, "wait") : press(b, FR_B, 4, 8, "B");
    if (s.partyMenu) { /* the battle's: who it's switching to, or (one fainted) whoever'd do best (A on them, A on SHIFT).
                          While it's open the game keeps the party in the screen's order, the one out first. */
        FRBattle bt;
        frBattle(fr, &bt);
        bt.partySlot = 0;
        if (bt.doubles && s.partyCount > 1) s.party[1].hp = 0; /* in a double battle the two out come first: its partner's
                                                                 "already in battle" */
        if (b->healItem && !b->throwing && s.party[0].hp > 0) { /* a healing item from the bag: on the one out, or a Revive on
                                                                    the one it's for */
            int slot = frPartyCursor(fr), target = b->healSpecies ? -1 : 0;
            for (int i = 1; i < s.partyCount && b->healSpecies; i++)
                if (s.party[i].speciesId == b->healSpecies && s.party[i].level == b->healLevel && !s.party[i].hp) target = i;
            if (target < 0) b->healItem = b->healSpecies = 0; /* no one down to revive now: it's done */
            else {
                snprintf(b->goal, sizeof b->goal, "%s %s", b->healSpecies ? "Revive" : "Heal", s.party[target].species);
                if (mu.menu != FR_MENU_PARTY) return press(b, FR_A, 4, 16, "A");
                return slot != target ? press(b, slot < target ? FR_DOWN : FR_UP, 4, 8, slot < target ? "down" : "up") : press(b, FR_A, 4, 16, "A");
            }
        }
        int next = -1;
        for (int i = 1; i < s.partyCount && b->switchTo >= 0 && next < 0; i++)
            if (s.party[i].speciesId == b->switchSpecies && s.party[i].level == b->switchLevel && s.party[i].hp > 0) next = i;
        if (next < 0 && bt.trainer && !bt.doubles) { /* the one out fainted: whoever the plan from here sends */
            TeamPlan plan;
            next = planFromHere(b, fr, &s, &bt, -1, bt.foeSlot, TEAM_FREE, -1, 0, &plan);
            if (next >= 0 && s.party[next].hp <= 0) next = -1;
        }
        if (next < 0) next = bench(fr, &s, &bt, true, 101, 0);
        if (bt.once && !bt.trainer && !bt.doubles && b->mission == BOT_PLAY && b->switchTo < 0 && ballsHeld(b, fr) && !dexHave(fr, frNational(fr, bt.mon[1].species))) { /* a one-off's catch, the one out
                                       down: whoever stands up to its hits for the most turns (the party's in the screen's order: the one
                                       out first, fainted) */
            double bestRoom = 0;
            for (int i = 1; i < s.partyCount; i++) {
                if (!s.party[i].speciesId || s.party[i].hp <= 0 || eggIn(fr, i)) continue;
                FRBattler c;
                teamBattler(fr, &s.party[i], &c);
                double hit = 0;
                for (int k = 0; k < 4; k++) hit = fmax(hit, botExpectedDamage(fr, &bt.mon[1], &c, k) * 1.25);
                double room = s.party[i].hp / fmax(hit, 1);
                if (room > bestRoom) bestRoom = room, next = i;
            }
        }
        for (int i = 1; i < s.partyCount && next < 0; i++)
            if (s.party[i].hp > 0) next = i;
        if (next <= 0) return press(b, FR_B, 4, 12, "B");
        int slot = frPartyCursor(fr);
        snprintf(b->goal, sizeof b->goal, "Send out %s", s.party[next].species);
        b->activity = BOT_BATTLE;
        if (mu.menu != FR_MENU_PARTY) return press(b, FR_A, 4, 16, "A"); /* SHIFT (first of its actions), or a message to clear */
        if (b->switchTo >= 0 && b->switchTries >= 2) return press(b, FR_B, 4, 16, "B"); /* "can't be switched out!": back to fighting */
        if (slot != next) return press(b, slot < next ? FR_DOWN : FR_UP, 4, 8, slot < next ? "down" : "up");
        if (b->switchTo >= 0) b->switchTries++;
        return press(b, FR_A, 4, 16, "A");
    }
    static _Thread_local struct { const Bot *b; int from, slot, off; long since; bool keep, held; } evolution; /* (decided as each one starts: the copies
                                       change as it's done, and the last of two Bulbasaurs, the other evolving, read as one to keep) */
    if (s.evolving) evolution.off = 0;
    else if (++evolution.off > 90) evolution.b = NULL; /* (a scene is over after a few seconds off it, not a frame between two screens of it) */
    if (s.evolving) { /* B would cancel it */
        int from = 0, into = 0, slot = -1;
        bool stops = false, evolving = frEvolvingMon(fr, &from, &into, &slot, &stops);
        char name[13], to[13];
        frSpeciesName(fr, evolving ? from : s.party[0].speciesId, name), frSpeciesName(fr, into, to);
        b->activity = BOT_EVOLVE;
        if (evolving && (evolution.b != b || evolution.from != from || evolution.slot != slot))
            evolution.b = b, evolution.from = from, evolution.slot = slot, evolution.since = frFrames(fr),
            evolution.keep = stops && frFlag(fr, 0x82C) && (dexKeepOne(fr, frNational(fr, from)) || (livingOn(fr) && !livingAllows(fr, frNational(fr, from), frNational(fr, into)))); /* (the living dex: never the
                                       last of a species, see living.h) */
        if (evolving && (evolution.b == b && evolution.since == frFrames(fr))) evolution.held = evolution.keep; /* (what was decided, for the words after it) */
        /* Too late for B: it stops the evolution in the state the two sprites cycle in (8), and after that it's only "No": to "Delete a
           move to make room for it?" and to "Stop learning it?", round and round for good (three runs sat there for an hour, an evolution
           that had gone through, or one stopped with a move to learn, and the choice made again, "the fleet's last of its kind" now that
           the Pokémon's no longer one, B held). The Pokémon being what it becomes, or twenty game seconds of B, ends it as well. */
        if (evolving && evolution.keep && (frEvolutionState(fr) > 8 || (slot >= 0 && slot < s.partyCount && s.party[slot].speciesId == into) ||
                                           frFrames(fr) - evolution.since > 1200)) evolution.keep = false;
        if (evolving && evolution.keep) { /* the fleet's last of its kind, and a run lacks it: kept as it is, to lend (B held through the
                                       scene stops it, as it would every level after: an Ivysaur raised for the runs that lack one,
                                       fighting on, would have been a Venusaur) */
            b->keptFrom = frNational(fr, from);
            snprintf(b->goal, sizeof b->goal, "Keep %s from evolving", name);
            because(b, "The fleet's last %s, and a run lacks it: kept to lend, not made a %s", name, to);
            return press(b, FR_B, 30, 2, "B");
        }
        if (evolving && evolution.held && slot >= 0 && slot < s.partyCount && s.party[slot].speciesId != into) { /* (stopped: the scene's words on) */
            snprintf(b->goal, sizeof b->goal, "%s stopped evolving", name);
            because(b, "B stopped it: on through the scene's words, A (a move to learn is Yes to forget one)");
            return press(b, FR_A, 4, 16, "A");
        }
        snprintf(b->goal, sizeof b->goal, "%s is evolving!", name);
        because(b, "Letting it happen: B would stop it");
        return press(b, FR_A, 4, 16, "A");
    }
    if (s.battle) return battle(b, fr);
    if (b->inBattle && s.overworld) { /* a battle just ended (back on the field: not just the screen between the party menu
                                         and the battle); outcome 7 is "caught it" */
        b->inBattle = false;
        b->battles++;
        b->trainerBattles += b->trainerBattle;
        b->wins += b->outcome == 1;
        b->outcome = 0; /* a lost battle is a blackout only if the game says so (losing the first rival battle isn't) */
        b->todoAt = -100000;
    }
    if (b->shopping && b->talking) {
        FRShop sh;
        if (frShop(fr, &sh) || !s.overworld || s.locked) return shop(b, fr, &sh);
    }
    if (s.naming && s.partyCount) { /* a nickname: none (START puts the cursor on OK, A takes it; B would only rub letters out) */
        snprintf(b->goal, sizeof b->goal, "No nickname, thanks");
        return press(b, b->presses++ % 2 ? FR_A : FR_START, 4, 16, b->presses % 2 ? "START" : "OK");
    }
    if (!s.overworld && s.partyCount && !strcmp(frMapLabel(fr, s.mapGroup, s.mapNum), "PokemonLeague_HallOfFame")) { /* the Hall of
                                       Fame's screens ("LEAGUE CHAMPION! CONGRATULATIONS!") and the credits wait for A, not B */
        snprintf(b->goal, sizeof b->goal, "The Hall of Fame");
        because(b, "Champion!");
        return press(b, FR_A, 4, 30, "A");
    }
    if (!s.overworld && s.partyCount) { /* B backs out of what it doesn't know; every fourth, A, for a scene's text that only A moves
                                           on ("Take good care of CH'DING!" after a trade) */
        snprintf(b->goal, sizeof b->goal, "Wait out the screen change");
        return b->presses++ % 4 == 3 ? press(b, FR_A, 4, 8, "A") : press(b, FR_B, 4, 8, "B");
    }
    if (!s.overworld) {
        snprintf(b->goal, sizeof b->goal, "Get through the intro");
        bool start = ++b->presses % 16 == 15;
        return press(b, start ? FR_START : FR_A, 4, 8, start ? "START" : "A");
    }
    /* A scene stepped into (a trigger tile underfoot as the controls lock) counts against its tile, toward walling off the map's
       triggers (see repeats, below), only if it turned the player back: off that tile once it's over (a guard walking you back, a
       warp out). One that lets you through leaves you on it, and is part of the way however often it starts. Counted, Vermilion's
       ticket check, passed with the ticket on each trip aboard, walled off the two triggers across the pier, the ferry sailor
       stands in its third lane, and the dock was shut off from the city: every new game stood at (23,34), the Center's door and
       the city's edges given up on one by one, then "no way there from here" for two minutes, there or aboard the S.S. Anne.
       Pokémon Tower 5F's purified zone, healing at each step in, cut that floor in two the same way, and its stairs down were
       given up on from the far side (runs 1 and 2 stood at (10,16)). (scene: the one started, till it's over) */
    static _Thread_local struct { const Bot *b; int key, map, x, y; } scene;
    if (scene.b != b) scene.b = b, scene.key = -1;
    if (s.locked && !b->wasLocked) { /* did stepping somewhere start this? */
        static _Thread_local FRMap here;
        scene.key = -1;
        for (int i = 0; frMap(fr, &here) && i < here.coordCount; i++) {
            if (!here.coords[i].active || here.coords[i].x != s.x || here.coords[i].y != s.y) continue;
            const char *name = frSymName(fr, here.coords[i].script);
            if (name && strstr(name, "SafariZone_Entrance_EventScript_EntryTrigger")) { /* the Safari Zone's desk: YES to going in
                                                                                       if there's $500 (no scene to wall off) */
                b->talking = frMoney(fr) >= WORLD_SAFARI_FEE;
                break;
            }
            if (storyTrigger(fr, frMapLabel(fr, here.group, here.num), here.coords[i].script) >= 0) { /* a story step's own scene (the
                                       bikers', Bill's sail home), stepped into on purpose: A through it, YES to what it asks */
                b->talking = true;
                break;
            }
            if (b->sailRows && name && strstr(name, "VermilionCity_EventScript_CheckTicket")) break; /* Vermilion's pier, on the way to
                                       the ferry: the Seagallop's list (the row it wants: see the choice list), not a wall (it sails
                                       off: a warp, which would count as turned back) */
            scene.key = (here.group << 8 | here.num) * FR_MAX_EVENTS + i; /* by the tile: a guard that turns you back fires the same
                                                                             one again */
            scene.map = here.group << 8 | here.num, scene.x = s.x, scene.y = s.y;
            break;
        }
    }
    if (!s.locked && b->wasLocked && scene.key >= 0) { /* it's over: turned back, it counts against the map */
        bool back = (s.mapGroup << 8 | s.mapNum) != scene.map || s.x != scene.x || s.y != scene.y;
        if (getenv("FR_DEBUG_ROUTE")) /* DEBUG */
            fprintf(stderr, "scene %d at (%d,%d) on %s: %s\n", scene.key % FR_MAX_EVENTS, scene.x, scene.y,
                    frMapLabel(fr, scene.map >> 8, scene.map & 255), back ? "turned back" : "let through");
        if (back) {
            int slot = 0;
            while (slot < 7 && b->scenes[slot] && b->sceneMaps[slot] != scene.key) slot++;
            if (b->sceneMaps[slot] != scene.key) b->scenes[slot] = 0; /* (all 8 in use: the last one's taken over, from 0) */
            b->sceneMaps[slot] = scene.key, b->scenes[slot]++;
        }
        scene.key = -1;
    }
    b->wasLocked = s.locked;
    if (s.locked && b->elevatorTo) { /* an elevator's panel: its floors in map order, then EXIT */
        int floors[16], count = worldFloors(fr, s.mapGroup << 8 | s.mapNum, floors, 16), row = -1, cursor, rows;
        frMenuCursor(fr, &cursor, &rows);
        for (int i = 0; i < count; i++)
            if (floors[i] == b->elevatorTo) row = i;
        if (count && rows == count + 1 && row >= 0 && cursor >= 0 && cursor < rows) { /* the floor list is up */
            snprintf(b->goal, sizeof b->goal, "Take the elevator");
            if (cursor == row) b->elevatorTo = 0;
            return pickRow(b, cursor, row, "this floor");
        }
    }
    if (s.locked && b->breedStep && s.partyCount && !strncmp(frMapLabel(fr, s.mapGroup, s.mapNum), "FourIsland", 10)) { /* the Day Care's
                                       people: her questions and his (see breedAnswer), and her list of the two she has (taking the
                                       parent back: its row) */
        uint32_t asked = frYesNoText(fr);
        if (asked) return breedAnswer(b, fr, asked);
        int row = !strcmp(frMapLabel(fr, s.mapGroup, s.mapNum), "FourIsland_PokemonDayCare") ? frListRow(fr) : -1;
        if (row >= 0 && b->breedStep == BREED_RETRIEVE) {
            const DexTable *t = dexTable(fr);
            FRDaycare dc;
            frDaycare(fr, &dc);
            int want = 2, e = b->breedFor; /* (EXIT, if the parent's not there; of two, one that isn't for what's bred now) */
            for (int i = 0; i < 2; i++) {
                int n = dc.species[i] ? frNational(fr, dc.species[i]) : 0;
                bool kin = e && n > 0 && n < DEX_SPECIES && (t->egg[n] == e || (t->egg[n] == 29 && e == 32));
                if (n && n != t->ditto && (want == 2 || !kin)) want = i;
            }
            snprintf(b->goal, sizeof b->goal, "Day Care: take the parent back");
            return pickRow(b, row, want, want < 2 ? "this one" : "EXIT");
        }
    }
    if (s.locked) { /* A in conversations it started (so YES to the nurse); B otherwise (so NO to a nickname) */
        const char *what = !s.partyCount ? "Listen to the story" : b->justPicked ? "No nickname, thanks" : b->talking ? "Talk it through"
                         : b->trainerBattle && s.mapGroup == 4 && s.mapNum == 3 ? "Hear the rival out" : "Read on";
        snprintf(b->goal, sizeof b->goal, "%s", what);
        if (!b->talking) b->activity = BOT_SCENE;
        /* Back at the Safari Zone's desk mid-trip, "leave early?": YES, since the bot only walks out meaning to (NO warps it
           straight back in, and out again, forever) */
        bool leaving = frVar(fr, 0x406E) == 2 && !strcmp(frMapLabel(fr, s.mapGroup, s.mapNum), "FuchsiaCity_SafariZone_Entrance");
        bool a = !s.partyCount || b->talking || leaving;
        /* Waiting for a list to choose a row from (b->choiceRow: the Game Corner's coins and prizes, the Seagallop's ports): an A that starts on the very
           frame the list is made picks its first row (text FAST made it the same frame, every try: the prize clerk gave an Abra for Porygon's 9999 coins,
           over and over). The pace varies, so a try that misses isn't a try that misses again. */
        int rest = b->choiceRow >= 0 ? 8 + (int)(frFrames(fr) / 12 % 5) : 8;
        return press(b, a ? FR_A : FR_B, 4, rest, a ? "A" : "B");
    }
    b->justPicked = b->talking = false;
    if (b->sellNow) b->sellNow = false, b->sellSince = frMoney(fr) >= SELL_BELOW && !pocketFull(fr) ? 0 : b->sellSince; /* (free to walk: the Mart's
                                       words are over; short still, the trip goes on, on the same clock: see sell) */
    if (s.forced) return press(b, 0, 0, 4, "wait"); /* carried along (the spinning floor): nothing to press till it stops */
    FRMap m;
    if (!frMap(fr, &m)) return press(b, 0, 0, 10, "wait");
    m.surf = s.surfing || worldCanSurf(fr);
    m.climb = worldCanClimb(fr);
    if (s.surfing) m.water[s.y * m.width + s.x] = 1; /* the way off from under it: the shade under Vermilion's Center is ground
                                                       at the water's level a surfer can sit on (run 5 saw no way off it) */
    /* Everyone placed on the map is in the way, spawned or not (the game only spawns people near the camera), so a route
       doesn't change just because the camera came closer: where they are if spawned, where they were placed if not. */
    for (int i = 0; i < m.templateCount && m.liveCount < 64; i++) {
        bool spawned = false;
        for (int j = 0; j < m.liveCount; j++) spawned |= m.live[j].localId == m.templates[i].localId;
        if (!spawned && !(m.templates[i].flag && frFlag(fr, m.templates[i].flag)))
            m.live[m.liveCount++] = (typeof(m.live[0])){m.templates[i].x, m.templates[i].y, m.templates[i].localId};
    }
    /* Trees it can Cut aren't in the way: it walks up to them and cuts them down (see the step below). */
    int trees[16][2], treeCount = 0, sceneWalls = 0;
    for (int i = 0; i < m.templateCount; i++) {
        if (!worldCuttable(fr, m.templates[i].script)) continue;
        for (int j = 0; j < m.liveCount; j++)
            if (m.live[j].localId == m.templates[i].localId) {
                if (treeCount < 16) trees[treeCount][0] = m.live[j].x, trees[treeCount++][1] = m.live[j].y;
                m.live[j--] = m.live[--m.liveCount];
            }
    }
    const char *label = frMapLabel(fr, m.group, m.num);
    bool dex = frFlag(fr, FR_FLAG_GOT_POKEDEX);
    if (s.partyCount && (b->mission == BOT_GET_STARTER || (b->mission == BOT_BEAT_RIVAL && b->trainerBattles) ||
                         (b->mission == BOT_REACH_VIRIDIAN && !strcmp(label, "ViridianCity")) || (b->mission == BOT_DELIVER_PARCEL && dex) ||
                         (b->mission == BOT_CATCH && b->catchLimit && b->caught >= b->catchLimit) || (b->mission == BOT_BEAT_BROCK && s.badges & 1))) { /* BOT_PLAY ends after the last gym it knows (see its gym stage) */
        b->done = true;
        if (b->mission == BOT_BEAT_BROCK) snprintf(b->goal, sizeof b->goal, "Beat Brock! Got the Boulder Badge");
        else if (b->mission == BOT_CATCH) snprintf(b->goal, sizeof b->goal, "Caught %d new Pokémon!", b->caught);
        else if (b->mission == BOT_DELIVER_PARCEL) snprintf(b->goal, sizeof b->goal, "Got the Pokédex!");
        else if (b->mission == BOT_REACH_VIRIDIAN) snprintf(b->goal, sizeof b->goal, "Made it to Viridian City!");
        else if (b->trainerBattles) snprintf(b->goal, sizeof b->goal, b->wins ? "Beat the rival!" : "Lost to the rival");
        else snprintf(b->goal, sizeof b->goal, "Got %s!", s.party[0].species);
        return press(b, 0, 0, 1, "-");
    }
    int here = m.group << 8 | m.num, w = m.width;
    if (here != b->lastMap) b->lastMap = here, b->avoidCount = b->idleOnTarget = b->sameSpot = b->noWay = 0, b->steppedOff = false;
    b->sameSpot = s.x == b->lastX && s.y == b->lastY ? b->sameSpot + 1 : 0;
    b->lastX = s.x, b->lastY = s.y;
    if (optionsJob(b, fr, &s)) return press(b, FR_START, 4, 12, "START"); /* (the game's own options: see optionsMenus) */

    /* Pick the goal tiles. */
    planned = b->pcRound ? 2 : 1, b->pcRound = false;
    b->huntMap = -1;
    static _Thread_local uint8_t goal[128 * 128];
    memset(goal, 0, sizeof goal);
    enum { NONE, DOOR, TRIGGER, TALK, EDGE, WALK, FISH } kind = NONE;
    int talkX = -1, talkY = -1, push = 1;
    bool breedWalk = false; /* walking about for an egg or a hatch (see breedJob) */
    uint32_t sign = 0; /* talking to a sign-like event (it may cover several tiles) */
    int statueX = -1, statueY = -1; /* the Pokémon Mansion: a switch to press */
    int boulder = -1;               /* on a Strength puzzle's map: its STORY step */
    int trigger = -1;               /* on the map of a STEP_GO with trigger tiles: its STORY step */
    int field = -1;                 /* on a STEP_FIELD's map: its STORY step */
    FRExit leaving;   /* errands: the door or edge it's heading for */
    bool away = false; /* ...if any */
    if (!s.partyCount || b->mission == BOT_BEAT_RIVAL) { /* the opening (later missions meet the rival on their way out) */
        b->activity = BOT_STORY;
        because(b, s.partyCount ? "The rival is waiting" : "No Pokémon yet: Oak has three to choose from");
        if (!b->ballScript) b->ballScript = frSym(fr, SCRIPTS[b->starter]);
        if (!s.partyCount && findPerson(fr, &m, b->ballScript, &talkX, &talkY)) {
            kind = TALK;
            talkGoals(fr, &m, b, talkX, talkY, goal);
            snprintf(b->goal, sizeof b->goal, "Pick %s's Poké Ball", NAMES[b->starter]);
        } else if (m.group == 4) { /* inside a Pallet Town house: outside if a door goes there, else downstairs */
            bool outside = false;
            for (int i = 0; i < m.warpCount; i++) outside |= m.warps[i].group == 3;
            for (int i = 0; i < m.warpCount; i++)
                if (outside ? m.warps[i].group == 3 : m.warps[i].group == 4 && m.warps[i].num == 0) kind = DOOR, doorGoal(&m, b, i, goal);
            snprintf(b->goal, sizeof b->goal, s.partyCount && m.num == 3 ? "Leave the lab" : outside ? "Head outside" : "Go downstairs");
        } else {
            int pick = -1; /* before the starter: the northmost trigger tile not already tried, so Oak stops you */
            for (int i = 0; i < m.coordCount && !s.partyCount; i++)
                if (!avoided(b, m.coords[i].x, m.coords[i].y) && (pick < 0 || m.coords[i].y < m.coords[pick].y)) pick = i;
            if (pick >= 0) {
                kind = TRIGGER;
                goal[m.coords[pick].y * w + m.coords[pick].x] = 1;
                snprintf(b->goal, sizeof b->goal, "Walk north, toward the tall grass");
            } else {
                kind = EDGE;
                for (int x = 0; x < w; x++) goal[x] = !blocked(&m, b, x, 0);
                snprintf(b->goal, sizeof b->goal, "Head north");
            }
        }
    } else { /* errands: a place (by name, or the nearest of a kind) and maybe someone to talk to there */
        static _Thread_local char who[96], wantedNames[96], text[96];
        const char *person = NULL, *what = "Head for Viridian City", *kindOf = NULL; /* kindOf: a label ending, like "_Mart" */
        bool shop = false, hunt = false, train = false, pc = false, gymStep = false, toSomeone = false; /* toSomeone: a gift or trade */
        bool breeding = false; /* the Day Care's errand (see breedJob) */
        bool saleDue = false;  /* the bag's valuables to a Mart first (see below) */
        Breeding breed;
        int destination = -1, depth = 8, g, n, hp = 0, maxHp = 0, errandStep = -1, stoneSlot = -1, stone = 0, storeMap = -1;
        if (frFindMap(fr, "CeladonCity_DepartmentStore_4F", &g, &n)) storeMap = g << 8 | n;
        Areas destArea = {0};
        for (int i = 0; i < s.partyCount; i++) hp += s.party[i].hp, maxHp += s.party[i].maxHp;
        int stage = b->mission >= BOT_CATCH && !dex ? BOT_DELIVER_PARCEL : b->mission; /* no Pokédex, no Poké Balls for sale (and
                                                                                          the old man blocks the way north) */
        if (!b->ball) b->ball = frItemId(fr, "POKé BALL");
        b->activity = BOT_TRAVEL;
        b->why[0] = 0;
        int up = 0; /* the lead: the first still standing (a fainted one first sent run 6 for a Center it couldn't reach from Victory
                       Road; the team's HP still says when to heal) */
        while (up < s.partyCount - 1 && !s.party[up].hp) up++;
        int leadHp = s.party[up].maxHp ? s.party[up].hp * 100 / s.party[up].maxHp : 0, teamHp = maxHp ? hp * 100 / maxHp : 0;
        const FRMon *lead = &s.party[0], *ace = NULL; /* ace: the strongest after the lead, who comes in when the lead can't cope */
        for (int i = 1; i < s.partyCount; i++)
            if (!ace || s.party[i].level > ace->level) ace = &s.party[i];
        bool aceHurt = ace && ace->level > lead->level && ace->hp * 100 < ace->maxHp * b->healAt;
        WorldRoute toObject;
        b->object = 0;
        b->waiting = false; /* (set again only while walking up to a trainer that walks a loop) */
        bool trainFor = false; /* training for a trainer, not a gym */
        char raiseInto[13] = ""; /* ...or raising one to evolve into this */
        b->teamOp = TEAM_NONE, b->teaching = b->healing = b->healCure = b->healPP = b->opening = b->swapping = b->leagueStock = false, b->hiddenMap = -1, b->choiceRow = -1, b->sailRows = 0;
        b->shopping = false, b->elevatorTo = 0; /* (each set again below only while this plan's word is with a Mart's clerk, or a lift's
                                panel. Left over from the last Mart, shopping made every later talk a shopping trip, to a sign, a PC, an
                                item, a trainer or a lift, and the shop's handling pressed A through whatever came up: at the Rocket
                                Hideout's lift that was the floor list, its cursor on the floor it was already on, and run 3 picked that
                                over and over, "Done shopping", through four stalls) */
        b->breedStep = BREED_NONE, b->breedStore = false; /* (breedJob says, below) */
        b->provideFor = frFlag(fr, 0x82C) && b->mission == BOT_PLAY ? dexProvide(fr, &b->provideFrom, &b->provideHow) : 0; /* (what it
                                       makes for the fleet: its claim on the cards, see shareFleet; the raise and the plan's wants do it) */
        /* A story step done, wherever it comes in the story and whatever this plan's stage: what was shut may be open now, so the
           ways given up on, what was set aside and the scenes counted get another look, as when the steps done from the first move
           on (below). Three Island's bikers stand in the way to Bond Bridge till they're beaten, and the way, given up on while
           they stood there, stayed shut half an hour after: the steps done from the first were held at the Rock Smash lesson still
           to come, and run 3, back from the Center for PP, stood "no way there from here" for Berry Forest till a stall's repair
           forgot it. */
        int stepsDone = 0;
        for (int k = 0; k < STORY_COUNT; k++) stepsDone += stepDone(fr, &s, k);
        if (stepsDone > b->stepsDone) {
            worldForget(fr);
            memset(b->skipUntil, 0, sizeof b->skipUntil);
            memset(b->scenes, 0, sizeof b->scenes), memset(b->sceneMaps, 0, sizeof b->sceneMaps);
        }
        b->stepsDone = stepsDone;
        bool oneOff = atOneOff(b, fr, &s); /* at a one-off battle with the way open: its errand, nothing else here (see atOneOff) */
        bool hurtNow = hp * 100 < maxHp * b->healAt || leadHp < b->healAt || aceHurt; /* (as the stage's own hurt, below) */
        for (int i = 0; i < s.partyCount; i++) hurtNow |= s.party[i].hp > 0 && poisoned(&s.party[i]);
        if (stage == BOT_PLAY && b->mission == BOT_PLAY && !oneOff && !hurtNow && healsHeld(fr) < 3 && frMoney(fr) >= shopReserve(fr) + 1000 &&
            strncmp(label, "VictoryRoad_", 12) && strncmp(label, "PokemonLeague_", 14) && frFrames(fr) - b->healShopAt > 30 * 3600 &&
            nearby(fr, here, s.x, s.y, "_Mart"))
            stage = BOT_BEAT_BROCK; /* short of healing items, with a Mart near: that before what's in reach (run 2's new games went into
                                       Viridian Forest with ¥3000 and nothing, Weedle poisoned Squirtle, and walking out it fainted:
                                       nine blackouts running), see below. Surfing too: on Route 23 the way to Viridian's Mart
                                       began with Surf, and on the water it went fishing from the shore instead, and back, for good.
                                       Not before healing, though: hurt or poisoned, the stage heals first, as always (a new game's
                                       Squirtle, poisoned by the Bug Catchers' Weedles in Viridian Forest, was sent off to the Mart
                                       with two Potions and an Antidote in the bag, and fainted of it on the way) */
        if (stage == BOT_PLAY) { /* everything in reach first: item balls, then trainers, then Pokémon to catch; then the next gym */
            if (here != b->todoMap || frFrames(fr) - b->todoAt > 240) {
                static _Thread_local Frontier scan;
                frontierScan(fr, here, s.x, s.y, 5, &scan);
                frontierKeep(fr, &b->todo, &scan);
                b->todo = scan, b->todoMap = here, b->todoAt = frFrames(fr);
            }
            if ((strstr(frMapLabel(fr, s.mapGroup, s.mapNum), "VictoryRoad") && !frFlag(fr, 0x899)) || !strncmp(frMapLabel(fr, s.mapGroup, s.mapNum), "PokemonLeague_", 14))
                b->lowPP = false; /* going back for PP (by Route 23) sets its boulders back: on to the League's Center; and
                                     inside the League there's no Center to go back to: on with what's left. (Once the Plateau's
                                     been reached it can be flown back to: on replay, run 6 came back in to train a Zubat with its
                                     Exeggutor still out of PP) */
            if (b->lowPP && !nearby(fr, here, s.x, s.y, "_PokemonCenter_1F"))
                b->lowPP = false; /* nor with no way to one (the Mansion's switch as it is: four runs stood in its basement for
                                     PP, the Secret Key in reach) */
            bool hurt = hp * 100 < maxHp * b->healAt || leadHp < b->healAt || aceHurt || b->lowPP || b->healFirst; /* (the lead: the first
                                                                                                         still standing, as below) */
            bool sick = false; /* poisoned: a cure from the bag, or a Center (it faints of it, walking) */
            for (int i = 0; i < s.partyCount; i++) sick |= s.party[i].hp > 0 && poisoned(&s.party[i]);
            hurt |= sick;
            hurt |= b->mission == BOT_PLAY && s.party[0].hp == 0 && !inMansion(fr, here) && !boulderPuzzle(fr, &s); /* the one put first
                                           (to raise, train or open) fainted: no EXP while it's down (run 1's Nidoran♀ led fainted for an
                                           hour, Alakazam fighting in its place); not in the Mansion or a boulder puzzle, as the catching
                                           stage's `down` (there it went to that stage to heal, wasn't sent to heal, hunted, found
                                           nothing to hunt with the Pokédex left for after the Hall of Fame, and stood: the Mansion's
                                           saves, "Nowhere to hunt from here" for good) */
            bool quiet = frFrames(fr) < b->quietUntil || boulderPuzzle(fr, &s); /* the side jobs resting after a stall (see it above), or
                                       in a boulder puzzle that leaving sets back (see boulderPuzzle) */
            hurt &= strncmp(label, "PokemonLeague_", 14) != 0; /* no Center in there: the bag before each of them (below), and
                                                                   on with what's left */
            int keyRoom = !strcmp(label, "PokemonMansion_B1F") && !frFlag(fr, 0x1A8) ? worldArea(fr, here, s.x, s.y, true) : 0;
            static _Thread_local struct { FR *fr; long until; } keyFirst; /* (once it's for the key it stays for it while that holds:
                                       a way round a wall can take it further from the ball than 8 tiles, then back) */
            bool nearKey = abs(s.x - 5) + abs(s.y - 7) <= 8 || (keyFirst.fr == fr && frFrames(fr) < keyFirst.until && frFrames(fr) + 600 >= keyFirst.until);
            if (hurt && keyRoom && keyRoom == worldArea(fr, here, 5, 7, true) && nearKey && teamHp >= 25)
                hurt = false, keyFirst.fr = fr, keyFirst.until = frFrames(fr) + 600; /* the Secret Key's ball (5,7) a few steps away in the same room, the team not in danger: picked up first,
                                 then out to heal through the switches (run 6 stood beside it for hours, its lead fainted, for a Center
                                 the switch shut off). Further off, or the team low, it goes out to heal first (a blackout restarts) */
            /* The next gym's fighter leads from the start, to train on the way (they share the EXP with whoever comes in
               when it's outmatched), rather than only once everything else is done. */
            int gym = nextGym(fr, &s), done = 0;
            if (gym >= 0) planFighter(b, fr, &s, gym);
            while (done < STORY_COUNT && stepDone(fr, &s, done)) done++;
            if (done != b->storyDone) { /* the story moved on (a ticket, a badge): what was shut may be open now */
                b->storyDone = done;
                worldForget(fr);
                memset(b->skipUntil, 0, sizeof b->skipUntil);
                memset(b->scenes, 0, sizeof b->scenes), memset(b->sceneMaps, 0, sizeof b->sceneMaps); /* (the Silph Scope: Pokémon
                                                                          Tower's Marowak can be beaten now, so its scene ends) */
            }
            /* Breeding at the Day Care (as the last decision had it, after the Hall of Fame) comes before everything below it in the chain, so what's in reach
               isn't looked for while it walks for its eggs: the frontier's searches were half of what each step cost, at Four Island, with nothing there to find */
            bool breeding0 = b->breedStep != BREED_NONE && b->mission == BOT_PLAY && frFlag(fr, 0x82C);
            /* The bag's valuables to a Mart (see sell), once money's short after the Hall of Fame: before the long jobs below it (the Day Care's
               eggs, the raise, the team's training), which took the decision for hours (run 3, ₽3,008, walked for Eevee eggs with its Nuggets
               unsold: the Day Care job starts from ₽2,000) */
            saleDue = b->mission == BOT_PLAY && !b->rush && !oneOff && frFlag(fr, 0x82C) && (frMoney(fr) < SELL_BELOW || pocketFull(fr)) && frFrames(fr) >= b->sellAfter &&
                           frFrames(fr) >= b->quietUntil && strncmp(label, "VictoryRoad_", 12) && strncmp(label, "PokemonLeague_", 14) && !boulderPuzzle(fr, &s) &&
                           valuables(fr, NULL) && martNear(fr, here, s.x, s.y); /* (not out of a boulder puzzle: leaving sets the boulders back) */
            if (!saleDue && !b->sellNow) b->sellSince = 0; /* (its twenty minutes are the trip's: a gap of something else, a heal, a hatch, and the trip gave up on coming back, at the counter too) */
            const FrontierItem *item = hurt || b->rush || breeding0 ? NULL : nearestTodo(b, fr, here, s.x, s.y, FRONTIER_ITEM, &toObject), *trainer = NULL;
            if (!item && !hurt && !b->rush && !breeding0) trainer = nearestTodo(b, fr, here, s.x, s.y, FRONTIER_TRAINER, &toObject);
            /* Once only catching is left in reach: raise whoever's nearest to evolving into something new, first. It leads
               meanwhile; the gym's fighter takes over again once it's evolved. */
            b->raising = false;
            bool leagueNext = !frFlag(fr, 0x82C); /* (nothing raised just for the Pokédex till the Hall of Fame: the user's rules; run 1
                                       raised Weedles, Caterpies and a Goldeen through the PC for 27 game hours before the League, its
                                       League team untrained) */
            if (!hurt && !b->rush && !quiet && !oneOff && !item && !trainer && !leagueNext && !breeding0 && !boulderPuzzle(fr, &s) && /* (not in a boulder
                                       puzzle, where leaving for the PC sets the boulders back: runs 4 and 5 went from Mt. Ember's
                                       boulders to the PC for a Paras and back, over and over) */
                !(b->ambush > 0 && !frTrainerBeaten(fr, b->ambush))) {
                WorldRoute near; /* the grass it'd train in: here, or the nearest */
                int wild = trainingGround(fr, here) ? here : worldRoute(fr, here, s.x, s.y, 4, ^bool(int map, int area) {
                    return worldGrass(fr, map, area) && trainingGround(fr, map);
                }, &near) ? near.map : -1;
                /* One being raised stays the job for 20 game minutes (judged from another spot, the cost can come out
                   different, and it'd flip between that and something else at a map's edge) */
                bool keep = b->raiseUntil > frFrames(fr) && b->raise.found && raiseCandidate(fr, &s, wild, b->raise.species, 100, &b->raise);
                if (!keep && (b->raising = raiseCandidate(fr, &s, wild, 0, 100, &b->raise))) b->raiseUntil = frFrames(fr) + 20 * 3600;
                b->raising |= keep;
            }
            bool lineup = gym >= 0 && !hurt && !quiet && !b->raising && !oneOff && b->pick.found && (b->pick.partySlot < 0 || (b->pick.partySlot > 0 && training(b, &s))) &&
                          !trainer && !(b->ambush > 0 && !frTrainerBeaten(fr, b->ambush)) && /* (a fight next: its opener leads... */
                          !(b->openFor > 0 && !frTrainerBeaten(fr, b->openFor) && frFrames(fr) - b->openAt <= 1800); /* ...one whose
                                         scene's on the way too: Mt. Moon's Super Nerd, and the trainee and Metapod swapped places 59 times) */
            /* (a stone in the bag for one in the PC goes first: the six would put it back before it's used, and fetch it again) */
            bool stoneFirst = b->mission == BOT_PLAY && !quiet && stoneJob(b, fr, &s, &stoneSlot, &stone) && frHasItem(fr, stone);
            bool swap = !hurt && !b->rush && gym >= 0 && !stoneFirst && !quiet && labelEndsWith(fr, here, "_PokemonCenter_1F") && swapFor(b, fr, &s, gym);
            breedJob(b, fr, &s, !quiet && !oneOff && !rematching && !b->rush && frMoney(fr) >= 2000, &breed); /* (see breedJob) */
            if (hurt) { /* before anything else: the catching stage heals first */
                stage = BOT_CATCH;
            } else if (plateauFirst(fr, &s) && frFindMap(fr, "IndigoPlateau_Exterior", &g, &n)) { /* (see plateauFirst) */
                destination = g << 8 | n, what = "On to the Indigo Plateau";
                b->activity = BOT_STORY;
                because(b, "Through Victory Road: the Plateau first, which can be flown back to from anywhere");
            } else if (b->trade && b->tradeSpecies) { /* lending one from the PC: out of it first (the fleet clears tradeSpecies
                                      once it's in the party) */
                b->activity = BOT_TRADE;
                b->fetch = (TeamPick){true, -1, b->tradeBox, b->tradeSlot, b->tradeSpecies, b->tradeLevel, b->tradeLevel, 0, ""};
                frSpeciesName(fr, b->tradeSpecies, b->fetch.name);
                b->teamOp = TEAM_FETCH, b->swapping = true, b->storeSpecies = 0;
                if (b->breedStep && breed.store >= 0) /* (breeding: not the parent or Ditto on their way to the Day Care, which run 1
                                       put away for Dragonite and went back to the PC for after the loan) */
                    b->storeSpecies = s.party[breed.store].speciesId, b->storeLevel = s.party[breed.store].level;
                kindOf = "_PokemonCenter_1F", pc = true;
                snprintf(text, sizeof text, "Take %s out of the PC, to lend", b->fetch.name);
                what = text;
                because(b, "%s", b->tradeWhat);
            } else if (b->trade) { /* a trade lined up: any Pokémon Center's 2F, where the fleet plugs in the cable (trade.c
                                      walks it to the counter, linked) */
                b->activity = BOT_TRADE;
                if (labelEndsWith(fr, here, "_PokemonCenter_2F") && !s.locked) {
                    b->tradeReady = true, b->activity = BOT_TRADE_WAIT;
                    snprintf(b->goal, sizeof b->goal, "%s: waiting at the Cable Club", b->tradeWhat);
                    return press(b, 0, 0, 1, "-");
                }
                kindOf = "_PokemonCenter_2F", what = b->tradeWhat;
                because(b, "Trades are at a Pokémon Center's Cable Club, upstairs");
            } else if (saleDue) { /* (see above: the sale's own branch below) */
                stage = BOT_BEAT_BROCK;
            } else if (b->breedStep) { /* breeding at Four Island's Day Care (see breedJob): ahead of what's in reach and the hunt (no
                                      run has one to lend, so nothing else gets it), its errand below, as the story's are */
                stage = BOT_BEAT_BROCK, breeding = true;
            } else if (swap) { /* at a Pokémon Center: the six for the road (swapFor), one from the PC at a time */
                b->teamOp = TEAM_FETCH, b->swapping = true;
                kindOf = "_PokemonCenter_1F", pc = true;
                snprintf(text, sizeof text, "Take %s out of the PC", b->fetch.name);
                what = text;
                because(b, "%s is one of the six for the road to %s", b->fetch.name, STORY[gym].name);
            } else if (lineup) {
                const char *leader = strstr(STORY[gym].name, "· ") ? strstr(STORY[gym].name, "· ") + 3 : STORY[gym].name;
                b->teamOp = b->pick.partySlot < 0 ? TEAM_FETCH : TEAM_LEAD;
                whyTrain(b, b->pick.name, b->pick.need, leader, ": it leads and trains on the way");
                if (b->teamOp == TEAM_LEAD) {
                    b->activity = BOT_TEAM;
                    snprintf(b->goal, sizeof b->goal, "Put %s first in the party", b->pick.name);
                    return press(b, FR_START, 4, 12, "START");
                }
                kindOf = "_PokemonCenter_1F", pc = true;
                snprintf(text, sizeof text, "Take %s out of the PC", b->pick.name);
                what = text;
            } else if (b->rush) { /* tests: straight to the story */
                stage = BOT_BEAT_BROCK;
            } else if (item) {
                b->object = item->script, b->activity = BOT_ITEM;
                const char *sym = frSymName(fr, item->script);
                snprintf(text, sizeof text, sym && strstr(sym, "_FossilScie") ? "Have the %s revived" : "Pick up the %s", item->name);
                what = text;
                because(b, "Every item in reach comes before the next gym");
            } else if (trainer) {
                int species[6], levels[6], n = frTrainerParty(fr, trainer->trainer, species, levels), top = 0;
                for (int i = 0; i < n; i++) top = levels[i] > top ? levels[i] : top;
                /* Ready by the team plan (see readyAgainst); if not, whoever'd get the team there trains (leading). */
                if (b->readyFor != trainer->trainer || b->readyParty != s.party[0].speciesId * 8 + s.partyCount || frFrames(fr) - b->readyAt > 1800) {
                    b->ready = readyAgainst(b, fr, &s, trainer->trainer, &b->readyPick);
                    b->readyFor = trainer->trainer, b->readyParty = s.party[0].speciesId * 8 + s.partyCount, b->readyAt = frFrames(fr);
                }
                const TeamPick *t = &b->readyPick;
                bool behind = !b->ready && t->partySlot >= 0 && t->partySlot < s.partyCount && s.party[t->partySlot].level < t->need;
                if (!b->ready && !t->found) { /* not even with one of them trained: they can wait (they're not in the way) */
                    int slot = 0;
                    for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
                    b->skip[slot] = trainer->script, b->skipUntil[slot] = frFrames(fr) + 30 * 3600;
                    return press(b, 0, 0, 1, "-");
                }
                if (lead->hp * 100 < lead->maxHp * 70 || (ace && ace->hp * 100 < ace->maxHp * 70) || b->lowPP) {
                    b->healFirst = true; /* until the nurse: a trainer kept from far off can drop out of reach a map back
                                            (Route 4 to Route 3), and it'd turn round at the edge */
                    kindOf = "_PokemonCenter_1F", person = "_EventScript_Nurse", what = "Heal up before the next trainer";
                    because(b, b->lowPP ? "%s's attacks are nearly out of PP" : "There's no running from a trainer: %s is at %d%% HP", lead->species, leadHp);
                } else if (behind && t->partySlot > 0) {
                    return lead_(b, &s, t->partySlot, trainer->name), press(b, FR_START, 4, 12, "START");
                } else if (behind) {
                    hunt = train = trainFor = true, depth = 4;
                    b->trainTo = t->need;
                    snprintf(who, sizeof who, "%s", trainer->name);
                    because(b, "The team isn't ready for %s: %s at Lv %d would get it there", trainer->name, lead->species, t->need);
                } else if (frTrainerDouble(fr, trainer->trainer) && partnerFor(&s) > 1 && s.party[partnerFor(&s)].level > s.party[1].level) {
                    b->teamOp = TEAM_PARTNER, b->activity = BOT_TEAM;
                    snprintf(b->goal, sizeof b->goal, "Put %s second, for a double battle", s.party[partnerFor(&s)].species);
                    because(b, "%s battle two at once: the strongest two go out first", trainer->name);
                    return press(b, FR_START, 4, 12, "START");
                } else if (!frTrainerDouble(fr, trainer->trainer) && !sceneFirst(b, fr, trainer->trainer) && open(b, fr, &s, trainer->trainer, trainer->name)) {
                    return press(b, FR_START, 4, 12, "START");
                } else {
                    b->object = trainer->script, b->activity = BOT_TRAINER;
                    snprintf(text, sizeof text, "Battle %s", trainer->name);
                    what = text;
                    because(b, "Every trainer in reach comes before the next gym: theirs go up to Lv %d", top);
                }
            } else if (b->raising) {
                const TeamPick *r = &b->raise;
                int evolved;
                frEvolution(fr, r->species, &evolved);
                frSpeciesName(fr, evolved, raiseInto);
                char target[13];
                frSpeciesName(fr, b->provideFor, target);
                if (b->provideFor && b->provideHow == DEX_PROVIDE_RAISE && frNational(fr, r->species) == b->provideFrom && frNational(fr, evolved) == b->provideFor)
                    because(b, "%s becomes %s at Lv %d: no run has one to lend, and a run lacks it", r->name, raiseInto, r->need);
                else if (b->provideFor && b->provideHow == DEX_PROVIDE_RAISE && frNational(fr, r->species) == b->provideFrom)
                    because(b, "%s becomes %s at Lv %d, on its way to %s: no run has one to lend", r->name, raiseInto, r->need, target);
                else if (livingOn(fr)) because(b, "%s becomes %s at Lv %d: a spare of it, and the living dex lacks the %s", r->name, raiseInto, r->need, raiseInto);
                else because(b, "%s becomes %s at Lv %d, and the Pokédex lacks it: quicker than finding one", r->name, raiseInto, r->need);
                if (r->partySlot == 0) {
                    hunt = train = true, depth = 4;
                    b->trainTo = r->need;
                } else {
                    b->teamOp = r->partySlot < 0 ? TEAM_FETCH : TEAM_LEAD;
                    if (b->teamOp == TEAM_LEAD) {
                        b->activity = BOT_TEAM;
                        snprintf(b->goal, sizeof b->goal, "Put %s first in the party", r->name);
                        return press(b, FR_START, 4, 12, "START");
                    }
                    kindOf = "_PokemonCenter_1F", pc = true;
                    snprintf(text, sizeof text, "Take %s out of the PC", r->name);
                    what = text;
                }
            } else if (b->ambush > 0 && !frTrainerBeaten(fr, b->ambush) && !ambushReady(b, fr, &s, b->ambush)) {
                char name[32];
                const TeamPick *t = &b->ambushPick;
                frTrainerName(fr, b->ambush, name);
                if (t->partySlot > 0 && t->partySlot < s.partyCount) return lead_(b, &s, t->partySlot, name), press(b, FR_START, 4, 12, "START");
                hunt = train = trainFor = true, depth = 4;
                b->trainTo = t->need;
                snprintf(who, sizeof who, "%s", name);
                because(b, "%s is waiting up ahead, and there's no walking away: %s at Lv %d would get the team ready", name, lead->species, t->need);
            } else { /* catch what's left while there are balls (or money for them), then the gym */
                WorldRoute probe;
                /* where: anywhere the frontier has seen them (it keeps what it saw from elsewhere), so the answer doesn't
                   flip as the horizon moves with the player; on its way to buy balls, it goes on buying */
                bool walledIn = !strncmp(label, "VictoryRoad_", 12); /* leaving Victory Road sets its boulders back: no Mart
                                                     trips from inside (it pushed 1F's onto the switch, went for balls, and
                                                     came back to push it again); the Plateau's Mart is on the way */
                bool armed = ballsHeld(b, fr), seen = b->wantBalls && !ballsHeld(b, fr);
                if (!armed && ballMoney(b, fr) && !walledIn) { /* money for balls only counts with a Mart it can get to: run 5, out
                                       of balls at Mt. Ember (the Sevii Marts are a ferry away), stood "no way there" for hours */
                    WorldRoute mart;
                    armed = worldRoute(fr, here, s.x, s.y, 24, ^bool(int map, int area) {
                        (void)area;
                        return labelEndsWith(fr, map, "_Mart") || !strcmp(frMapLabel(fr, map >> 8, map & 255), "IndigoPlateau_PokemonCenter_1F");
                    }, &mart);
                }
                for (int i = 0; i < b->todo.count && !seen; i++) seen |= b->todo.items[i].kind == FRONTIER_CATCH && !b->todo.items[i].done;
                stage = armed && seen && frFrames(fr) >= b->huntAfter && !boulderPuzzle(fr, &s) && !oneOff &&
                        !(__builtin_popcount(s.badges) >= 8 && !frFlag(fr, 0x82C)) /* (8 badges: the League first, the Pokédex after) */ && worldRoute(fr, here, s.x, s.y, 8, ^bool(int map, int area) {
                    return huntOdds(fr, map, area, NULL) >= 1; /* rare ones too (those the plan hunts) */
                }, &probe) ? BOT_CATCH : BOT_BEAT_BROCK;
            }
        }
        if (stage == BOT_CATCH) {
            int balls = ballsHeld(b, fr);
            bool down = b->mission == BOT_PLAY && s.party[0].hp == 0 && !inMansion(fr, here) && !boulderPuzzle(fr, &s); /* the one put
                                       first fainted (see hurt): a Center's, not a Potion; not from the Mansion or a boulder puzzle,
                                       where the way out is the switches or leaving sets the boulders back (run 6, its Spearow down,
                                       waited "no way through" beside the Secret Key: the team's HP still sends it out if it's low) */
            bool sick = false;
            for (int i = 0; i < s.partyCount; i++) sick |= s.party[i].hp > 0 && poisoned(&s.party[i]);
            if (hp * 100 < maxHp * b->healAt || leadHp < b->healAt || aceHurt || b->lowPP || b->healFirst || down || sick) { /* the team, its lead or its ace */
                int standing = 0;
                for (int i = 0; i < s.partyCount; i++) standing += s.party[i].speciesId && s.party[i].hp > 0;
                if (!b->lowPP && !b->healFirst && (!down || sick || standing <= 1) && fieldHeal(b, fr, &s, here, s.x, s.y, b->healAt)) { /* far from a Center: the bag
                                       (not when it's going to one anyway, for PP or to go in at full strength) */
                    snprintf(b->goal, sizeof b->goal, "Heal from the bag");
                    because(b, "No Pokémon Center near: a healing item from the bag");
                    return press(b, FR_START, 4, 12, "START");
                }
                kindOf = "_PokemonCenter_1F", person = "_EventScript_Nurse", what = b->lowPP ? "Restore PP at the nearest Pokémon Center" : "Heal up at the nearest Pokémon Center";
                if (down) because(b, "%s fainted, and it's the one put first", s.party[0].species);
                else if (sick) because(b, "Poisoned: it loses HP with every few steps");
                else if (b->healFirst) because(b, "A trainer or a scene's ahead: going in at full strength");
                else if (b->lowPP) because(b, "%s's attacks are nearly out of PP", s.party[0].species);
                else if (leadHp < b->healAt) because(b, "%s is down to %d%% HP", s.party[up].species, leadHp);
                else if (aceHurt) because(b, "%s is down to %d%% HP", ace->species, ace->hp * 100 / ace->maxHp);
                else because(b, "The team is down to %d%% HP", teamHp);
            } else if (!balls && ballMoney(b, fr)) {
                kindOf = ballMart(b, fr, here, s.x, s.y), person = "_EventScript_Clerk", what = "Buy balls at the nearest Mart", shop = true, b->wantBalls = true;
                because(b, "Out of Poké Balls, with ₽%d to spend", frMoney(fr));
            } else if (!balls && frMoney(fr) < 200) {
                b->done = true;
                snprintf(b->goal, sizeof b->goal, "Out of Poké Balls and money");
                return press(b, 0, 0, 1, "-");
            } else if (boulderPuzzle(fr, &s) || oneOff || frFrames(fr) < b->huntAfter) { /* (healed enough: on with the boulders, not a
                                       hunt there, see boulderPuzzle; nor a hunt while hunting rests, as after "Nowhere to hunt from
                                       here", which came round again every frame when the healing brought it here) */
                stage = BOT_BEAT_BROCK;
            } else
                hunt = true, depth = 8, b->wantBalls = false;
        }
        if (stage == BOT_CATCH) {
        } else if (stage == BOT_BEAT_BROCK && breeding) { /* the Day Care (see breedJob) */
            static _Thread_local char breedText[96];
            char sp[13] = "", parent[13] = "";
            frSpeciesName(fr, b->breedFor, sp), frSpeciesName(fr, b->breedParent, parent);
            const char *at = b->breedStep == BREED_DEPOSIT || b->breedStep == BREED_RETRIEVE ? "FourIsland_PokemonDayCare" : "FourIsland";
            if (b->breedStep == BREED_FETCH || b->breedStep == BREED_STORE) kindOf = "_PokemonCenter_1F"; /* (the nearest: the only one
                                       that knows a field move never goes in the PC, so the way on is as before) */
            else if (frFindMap(fr, at, &g, &n)) destination = g << 8 | n;
            depth = 48, what = breedText, b->activity = BOT_TEAM;
            static _Thread_local struct { const Bot *b; long at; int makes; } bred; /* (what it's for, as it's picked: every 5 game seconds) */
            if (bred.b != b || bred.at != b->breedAt) bred.b = b, bred.at = b->breedAt, bred.makes = b->breedFor ? dexMakes(fr, b->breedFor) : 0;
            char makes[13] = "";
            if (bred.makes) frSpeciesName(fr, bred.makes, makes);
            if (b->breedFor && livingOn(fr)) { /* (the living dex: one of each species held, the evolutions' lower forms too, see living.h) */
                const Living *lv = livingNow(fr);
                because(b, "For the living dex: %d more %s to hold (and to evolve), hatched from %s and a Ditto", lv->make[b->breedFor], sp, parent);
            } else if (b->breedFor && bred.makes && frOwned(fr, b->breedFor)) /* (one held, but not enough: one for each evolution to make) */
                because(b, "For the Pokédex: no run has a %s to lend, so a %s to evolve, hatched from %s and a Ditto", makes, sp, parent);
            else if (b->breedFor) because(b, "For the Pokédex: no run has a %s to lend, so one hatched from %s and a Ditto", sp, parent);
            else because(b, "Nothing more to breed now: the parent comes back, Ditto stays for the next");
            switch (b->breedStep) {
            case BREED_FETCH: /* the parent or Ditto out of the PC, someone put away for them if the party's full */
                b->fetch = breed.fetch, b->teamOp = TEAM_FETCH, b->swapping = true, pc = true;
                b->storeSpecies = breed.store >= 0 ? s.party[breed.store].speciesId : 0, b->storeLevel = breed.store >= 0 ? s.party[breed.store].level : 0;
                snprintf(breedText, sizeof breedText, "Take %s out of the PC, for the Day Care", b->fetch.name);
                break;
            case BREED_STORE: /* room for the egg, or the parent back */
                b->breedStore = true, pc = true;
                b->storeSpecies = s.party[breed.store].speciesId, b->storeLevel = s.party[breed.store].level;
                snprintf(breedText, sizeof breedText, "Put %s in the PC: room for the Day Care", s.party[breed.store].species);
                break;
            case BREED_DEPOSIT:
                person = "_EventScript_DaycareWoman";
                snprintf(breedText, sizeof breedText, "Leave %s%s at the Day Care", breed.deposit[0] >= 0 ? s.party[breed.deposit[0]].species : "",
                         breed.deposit[0] >= 0 && breed.deposit[1] >= 0 ? " and DITTO" : breed.deposit[1] >= 0 ? "DITTO" : "");
                break;
            case BREED_RETRIEVE:
                person = "_EventScript_DaycareWoman";
                snprintf(breedText, sizeof breedText, "Take the parent back from the Day Care");
                break;
            case BREED_EGG:
            case BREED_REJECT:
                person = "_EventScript_DaycareMan";
                snprintf(breedText, sizeof breedText, "The Day Care man has an egg: %s", b->breedStep == BREED_EGG ? "take it" : "no, thanks");
                break;
            default: { /* walking about: steps */
                int eggs = 0, left = 0;
                for (int i = 0; i < s.partyCount; i++) {
                    FRMonData d;
                    if (frPartyData(fr, i, &d) && d.egg) eggs++, left = d.friendship > left ? d.friendship : left;
                }
                breedWalk = true;
                if (eggs) snprintf(breedText, sizeof breedText, "Walk till the egg hatches (%d cycles left)", left);
                else snprintf(breedText, sizeof breedText, "Walk till the Day Care has a %s egg", sp);
            }
            }
            if (person) {
                destArea = targetArea(fr, destination, at, person);
                uint32_t script = frSym(fr, b->breedStep == BREED_EGG || b->breedStep == BREED_REJECT ? "FourIsland_EventScript_DaycareMan"
                                                                                                     : "FourIsland_PokemonDayCare_EventScript_DaycareWoman");
                if (script && script != b->recentObject[0]) /* (what a stall counts: see getErrand's) */
                    b->recentObject[1] = b->recentObject[0], b->recentObject[0] = script;
            }
        } else if (stage == BOT_BEAT_BROCK && saleDue) { /* short of money after the Hall of Fame: the valuables to a Mart (see sell) */
            if (!b->sellSince) b->sellSince = frFrames(fr);
            if (frFrames(fr) - b->sellSince > 20 * 3600) { /* 20 game minutes and none sold (no way to the clerk, or no talking
                                       to them): left two hours */
                b->sellAfter = frFrames(fr) + 120 * 3600, b->sellSince = 0;
                return press(b, 0, 0, 1, "-");
            }
            kindOf = "_Mart", person = "_EventScript_Clerk", shop = true, depth = 24;
            what = "Sell valuables at the nearest Mart";
            because(b, "₽%d, and no trainers left to pay out: the bag's valuables fetch ₽%d", frMoney(fr), valuables(fr, NULL));
        } else if (stage == BOT_BEAT_BROCK && b->mission == BOT_PLAY && !oneOff && (!b->rush || healsHeld(fr) < 3) && (healsHeld(fr) < 3 || !ballsHeld(b, fr)) && frMoney(fr) >= shopReserve(fr) + 1000 &&
                   strncmp(label, "VictoryRoad_", 12) && strncmp(label, "PokemonLeague_", 14) && /* (not from inside Victory Road: see
                                                                walledIn; nor the League, where there's no way out to one) */
                   frFrames(fr) - b->healShopAt > 30 * 3600 && nearby(fr, here, s.x, s.y, "_Mart")) { /* low on healing items, with
                                         money: a Mart first (once in a while: the nearest may not sell them), if there's one in
                                         reach (run 1 stood in the Rocket Hideout's B2F for an hour, none in reach from there) */
            kindOf = ballsHeld(b, fr) ? "_Mart" : ballMart(b, fr, here, s.x, s.y), person = "_EventScript_Clerk", shop = true; /* (no balls: one that sells Poké Balls, if there's a way) */
            what = ballsHeld(b, fr) ? "Stock up on healing items at the nearest Mart" : "Buy Poké Balls at the nearest Mart";
            if (!ballsHeld(b, fr)) because(b, "No Poké Balls left (a shiny could turn up any time), and ₽%d to spend", frMoney(fr));
            else because(b, "Only %d healing items in the bag, and ₽%d to spend", healsHeld(fr), frMoney(fr));
        } else if (stage == BOT_BEAT_BROCK && b->mission == BOT_PLAY && frFrames(fr) >= b->quietUntil && !boulderPuzzle(fr, &s) && !oneOff && porygonJob(b, fr, &s, here)) {
            /* (see porygonJob: its destination, person and choice are set) */
            destination = b->cornerMap, person = b->cornerPerson, depth = 48, what = b->cornerWhat;
            destArea = targetArea(fr, destination, frMapLabel(fr, destination >> 8, destination & 255), person);
            b->activity = BOT_STORY;
            if (b->cornerPerson == SLOT_MACHINE) because(b, "Porygon (%d coins of %d): the clerk sells no more past 9950", frCoins(fr), b->cornerPrice);
            else because(b, "Porygon: no run has one to lend or hatch, and it's the Game Corner's (%d coins of %d)", frCoins(fr), b->cornerPrice);
        } else if (stage == BOT_BEAT_BROCK && b->mission == BOT_PLAY && frFrames(fr) >= b->quietUntil && !boulderPuzzle(fr, &s) && !oneOff && stoneJob(b, fr, &s, &stoneSlot, &stone) &&
                   (frHasItem(fr, stone) || stoneWay(b, fr, here, s.x, s.y, stone, storeMap))) { /* (where it'll go for it: see stoneWay) */
            char item[16], into[13] = "something", why[96];
            frItemName(fr, stone, item);
            if (stoneInto) frSpeciesName(fr, stoneInto, into);
            if (frFlag(fr, 0x82C) && stoneInto) /* (after the Hall of Fame it's for the Pokédex) */
                snprintf(why, sizeof why, "It evolves into %s: for the Pokédex%s", into, dexMustMake(fr, stoneInto) ? ", and no run has one to lend" : "");
            else snprintf(why, sizeof why, "It evolves into something stronger for the team");
            static _Thread_local char stoneText[64];
            if (frHasItem(fr, stone) && stoneSlot < 0) { /* in the PC: out of it, for the weakest of the party whose field moves another
                                       has or can learn (spareFromField, as the six's pick goes; this went by level alone, and run 4, its
                                       Pidgeot as weak as any after the League, put away its only flyer for a Clefairy's Moon Stone: with
                                       Teach Fly back, its trips to the PC tripped the watchdog, which rests the lessons too, and it
                                       walked on to Bill with no flyer and stalled on Route 2, stuck-04-1-2), else the weakest */
                int weakest = -1;
                for (int pass = 0; pass < 2 && weakest < 0; pass++)
                    for (int i = 1; i < s.partyCount; i++)
                        if ((pass || spareFromField(fr, &s, i, b->stonePick.species)) && !eggIn(fr, i) &&
                            (weakest < 0 || s.party[i].level < s.party[weakest].level))
                            weakest = i;
                b->fetch = b->stonePick, b->teamOp = TEAM_FETCH, b->swapping = true;
                b->storeSpecies = weakest >= 0 ? s.party[weakest].speciesId : 0, b->storeLevel = weakest >= 0 ? s.party[weakest].level : 0;
                snprintf(stoneText, sizeof stoneText, "Take %s out of the PC: a %s for it", b->stonePick.name, item);
                kindOf = "_PokemonCenter_1F", pc = true, what = stoneText;
                because(b, "%s", why);
            } else if (frHasItem(fr, stone)) { /* START, BAG, the stone, USE, them: healMenus, done once they've evolved */
                b->healing = true, b->healItem = stone, b->healTarget = stoneSlot, b->healFrom = s.party[stoneSlot].hp;
                b->stoneFrom = s.party[stoneSlot].speciesId;
                snprintf(b->goal, sizeof b->goal, "Use a %s on %s", item, s.party[stoneSlot].species);
                because(b, "%s", why);
                return press(b, FR_START, 4, 12, "START");
            } else if (hiddenItem(fr, stone, &b->hiddenMap, &b->hiddenX, &b->hiddenY) && strcmp(item, "FIRE STONE") && strcmp(item, "WATER STONE") &&
                       strcmp(item, "THUNDERSTONE") && strcmp(item, "LEAF STONE")) { /* not sold: one hidden (a Moon Stone) */
                snprintf(stoneText, sizeof stoneText, "Find the hidden %s", item);
                destination = b->hiddenMap, depth = 48, what = stoneText;
                because(b, "%s evolves with one, and they aren't sold", stoneSlot >= 0 ? s.party[stoneSlot].species : b->stonePick.name);
            } else {
                b->hiddenMap = -1;
                snprintf(stoneText, sizeof stoneText, "Buy a %s in Celadon", item);
                destination = storeMap, person = "_EventScript_Clerk", shop = true, b->buyItem = stone, depth = frFlag(fr, 0x82C) ? 48 : 12, what = stoneText;
                if (frFlag(fr, 0x82C) && stoneInto) because(b, "%s", why);
                else because(b, "%s evolves with one: stronger for the team", stoneSlot >= 0 ? s.party[stoneSlot].species : b->stonePick.name);
            }
        } else if (stage == BOT_BEAT_BROCK && b->mission == BOT_PLAY && (frFrames(fr) >= b->quietUntil || oneOff) && !boulderPuzzle(fr, &s) && getErrand(b, fr, &s, here)) { /* a gift,
                                       an in-game trade, a fossil; after the Hall of Fame, a one-off battle */
            DexEntry errand = errandEntry(b, fr);
        const DexEntry *e = &errand;
            b->object = 0; /* (not an item or a trainer: their route isn't worked out here, and a stale one read garbage) */
            static _Thread_local char getPerson[64], getText[80];
            const char *label = frMapLabel(fr, e->map >> 8, e->map & 255), *name = frSymName(fr, e->script);
            snprintf(getPerson, sizeof getPerson, "%s", name && !strncmp(name, label, strlen(label)) ? name + strlen(label) : "");
            char sp[13], want[13] = "";
            frSpeciesName(fr, b->getNational, sp);
            if (e->from) frSpeciesName(fr, e->from, want);
            if (e->how == DEX_TRADE) snprintf(getText, sizeof getText, "Trade a %s for %s", want, sp);
            else if (e->how == DEX_FOSSIL) snprintf(getText, sizeof getText, b->fossilGiven == b->getNational ? "Collect %s, revived" : "Revive %s from its fossil", sp);
            else if (e->how == DEX_STATIC) snprintf(getText, sizeof getText, "Catch %s: a one-off battle", sp);
            else snprintf(getText, sizeof getText, "Get %s: a gift", sp);
            destination = e->map, person = getPerson, depth = 24, what = getText;
            if (e->how == DEX_FOSSIL && !frHasItem(fr, e->param) && b->fossilGiven != b->getNational && amberMap(fr, e->param) >= 0) { /* the
                                       Old Amber first: the scientist at the back of Pewter's museum */
                destination = amberMap(fr, e->param), person = "_EventScript_OldAmberScientist";
                snprintf(getText, sizeof getText, "Get the OLD AMBER from Pewter's museum");
            }
            destArea = targetArea(fr, destination, frMapLabel(fr, destination >> 8, destination & 255), person); /* (where they stand:
                                       the museum's back room for the Old Amber, by its own door) */
            toSomeone = e->how == DEX_GIFT || e->how == DEX_TRADE;
            if (e->script && e->script != b->recentObject[0]) /* (what a stall counts: an errand has no object, and run 1's stalls on
                                       Lapras's giver were never counted, each starting over as if it were the first) */
                b->recentObject[1] = b->recentObject[0], b->recentObject[0] = e->script;
            b->activity = BOT_STORY;
            because(b, "For the Pokédex: %s", e->text);
            bool sure = b->getNational == 150 && frItemCount(fr, frItemId(fr, "MASTER BALL")); /* (Mewtwo: the Master Ball, kept for it, as
                                       the story's step has it: on replay, run 4, its Poké Balls spent on Zapdos, went off to buy more,
                                       "Buy balls for MEWTWO", and stalled twice) */
            if (e->how == DEX_STATIC && here == e->map && !s.locked && (sure || ballsHeld(b, fr))) { /* there, with balls to throw (with
                                       none it's off for them first, below, and the lead's put first on coming back): who leads into it,
                                       a strong one that can put it to sleep or paralyze it (run 6 led with a Lv 30 Electrode, down
                                       before Zapdos was) */
                static const char *CALM[9] = {"SPORE", "SLEEP POWDER", "HYPNOSIS", "SING", "LOVELY KISS", "GRASSWHISTLE", "STUN SPORE", "THUNDER WAVE", "GLARE"};
                int lead = -1, leadScore = -1;
                for (int i = 0; i < s.partyCount; i++) {
                    if (s.party[i].hp * 2 < s.party[i].maxHp) continue;
                    int ab = s.party[i].ability; /* not one that poisons, burns or hurts what touches it: Static 9, Rough Skin 24,
                                       Effect Spore 27, Poison Point 38, Flame Body 49 (Nidoqueen's poisoned Zapdos, which then fainted of it) */
                    int score = s.party[i].level - (ab == 9 || ab == 24 || ab == 27 || ab == 38 || ab == 49 ? 1000 : 0);
                    for (int k = 0; k < 4; k++) {
                        FRMove mv;
                        for (int c = 0; c < 9 && s.party[i].level >= 40 && s.party[i].moves[k] && s.party[i].pp[k] && frMoveInfo(fr, s.party[i].moves[k], &mv); c++)
                            if (!strcmp(mv.name, CALM[c])) score += 100;
                    }
                    if (score > leadScore) leadScore = score, lead = i;
                }
                if (lead > 0) return lead_(b, &s, lead, sp), press(b, FR_START, 4, 12, "START");
            }
            WorldRoute mart;
            if (e->how == DEX_STATIC && !sure && ballsWorth(b, fr) < 30 && (ballsHeld(b, fr) ? frMoney(fr) - shopReserve(fr) >= 1200 : frMoney(fr) >= 1000) &&
                (frFrames(fr) >= b->quietUntil || !ballsHeld(b, fr)) && /* (what's kept back stays: see shop) */
                (!ballsHeld(b, fr) || (here != e->map &&
                worldRoute(fr, here, s.x, s.y, 24, ^bool(int map, int area) { return labelEndsWith(fr, map, "_Mart"); }, &mart)))) { /* (whatever
                                       balls the money buys; not once it's there, nor with no Mart a walk away, if it has some: run 5 solved Mt. Ember's summit, went
                                       for balls, found no way, and left, which put the boulders back. Not a sail either (martWay): Mt. Ember's Mart is a ferry away,
                                       and a rehearsal fleet's run 4, on the Summit Path with thirteen balls, sailed for more, which put the boulders back, and the
                                       story walked it back to push them, sailed again, round and round) */ /* one chance: balls to spare first (a stock of fifty
                                       Poké Balls' worth, whatever kind the Mart sells) */
                kindOf = ballMart(b, fr, here, s.x, s.y), person = "_EventScript_Clerk", shop = true, b->stockUp = 50, b->wantBalls = true, depth = 24, destination = -1;
                destArea.count = 0;
                snprintf(getText, sizeof getText, "Buy balls for %s", sp);
            }
            bool inParty = e->how != DEX_TRADE;
            for (int i = 0; i < s.partyCount && !inParty; i++) inParty = frNational(fr, s.party[i].speciesId) == e->from;
            if (!inParty) { /* what they want is in the PC: out of it first, at a Pokémon Center */
                static _Thread_local FRStored st[420];
                int count = frStored(fr, st, 420);
                for (int i = 0; i < count; i++)
                    if (frNational(fr, st[i].speciesId) == e->from) {
                        b->fetch = (TeamPick){true, -1, st[i].box, st[i].slot, st[i].speciesId, st[i].level, st[i].level, 0, ""}; /* (as swapFor's:
                                                    not the trainee's, which with no gym left ahead read STORY[-1]) */
                        memcpy(b->fetch.name, st[i].species, sizeof b->fetch.name);
                        b->teamOp = TEAM_FETCH, b->swapping = true, b->storeSpecies = 0; /* (the PC's own pick makes room, keeping field
                                                    moves: not whoever the last job meant to put away) */
                        break;
                    }
                kindOf = "_PokemonCenter_1F", pc = true, person = NULL, destination = -1, depth = 8, destArea.count = 0;
                snprintf(getText, sizeof getText, "Take %s out of the PC", want);
                because(b, "To trade for %s", sp);
            }
        } else if (stage == BOT_BEAT_BROCK) { /* the story's next step (see STORY): a gym, or someone to see */
            int step = 0;
            while (b->mission == BOT_PLAY && step < STORY_COUNT && storyPast(b, fr, &s, step)) step++;
            if (step < STORY_COUNT && notYet(fr, step)) step = STORY_COUNT; /* (Oak's National Dex scene: the post-game hunt first) */
            if (step < STORY_COUNT && errand(step)) errandStep = step;
            if (step == STORY_COUNT) { /* the Champion: the post-game, the rest of the Pokédex (the plan opens everything that's in
                                          the wild once the Hall of Fame's done), not a stop */
                if (frFrames(fr) < b->huntAfter) { /* waiting at a Pokémon Center (three runs stood in the Safari Zone) */
                    if (labelEndsWith(fr, here, "_PokemonCenter_1F")) {
                        b->movedAt = b->progressAt = frFrames(fr); /* (waiting on purpose: not stuck) */
                        const DexPlan *left = dexNow(fr); /* what's missing, and why: not "everything's caught" (it never is) */
                        int byTrade = 0, other = 0;
                        for (int n = 1; n <= DEX_KANTO; n++) {
                            const DexEntry *e = &left->e[n];
                            if (e->action == DEX_OWNED || e->action == DEX_NONE) continue;
                            if (e->action == DEX_GET && (e->how == DEX_VERSION || e->how == DEX_RUN)) byTrade++;
                            else other++;
                        }
                        snprintf(b->goal, sizeof b->goal, "Post-game: %d left, none it can get itself now", byTrade + other);
                        because(b, "%d by trade from other runs, %d need what isn't built yet", byTrade, other); /* (Sevii, the
                                       legendaries past puzzles, the Old Amber, a Moon Stone, in-game trades' bait) */
                        return press(b, 0, 0, 20, "wait");
                    }
                    kindOf = "_PokemonCenter_1F", what = "Post-game: to a Pokémon Center to wait", depth = 24;
                    because(b, "Nothing left it can get itself now: trades come there");
                } else if (!ballsHeld(b, fr) && ballMoney(b, fr) && dexNow(fr)->counts[DEX_CATCH] + dexNow(fr)->counts[DEX_HUNT] + dexNow(fr)->counts[DEX_NEED] &&
                           martWay(b, fr, here, s.x, s.y)) { /* out of balls with something to catch: a Mart first, sailed to if need be
                                       (the catching stage's own check went by a Mart a walk away: run 4, its balls spent, hunted Haunter in
                                       Five Island's Lost Cave and ran from every one, "On the way somewhere") */
                    snprintf(b->story, sizeof b->story, "Post-game · the Pokédex");
                    kindOf = ballMart(b, fr, here, s.x, s.y), person = "_EventScript_Clerk", what = "Buy balls at the nearest Mart", shop = true, b->wantBalls = true, depth = 24;
                    because(b, "Out of Poké Balls, with ₽%d to spend: nothing's caught without", frMoney(fr));
                } else if (!ballsHeld(b, fr) && !ballMoney(b, fr) && dexNow(fr)->counts[DEX_CATCH] + dexNow(fr)->counts[DEX_HUNT] + dexNow(fr)->counts[DEX_NEED]) {
                    /* no balls and no money for them, with something to catch: a hunt would only run from every one (a rehearsal fleet's run 4, ₽72, hunted Dugtrio in
                       Diglett's Cave for hours, and run 2, ₽8, stood at the Safari desk, "no way there", a stall every two game minutes): half an hour at a Center
                       (the branch above), where the trades come, and then looked at again */
                    b->huntAfter = frFrames(fr) + 30 * 3600;
                    snprintf(b->goal, sizeof b->goal, "Post-game: no balls, and no money for them");
                    because(b, "₽%d: a hunt with nothing to throw only runs; the trades come to a Center", frMoney(fr));
                    return press(b, 0, 0, 20, "wait");
                } else {
                snprintf(b->story, sizeof b->story, "Post-game · the Pokédex");
                hunt = true, depth = 24, b->activity = BOT_HUNT;
                because(b, "Champion: on to the rest of the Pokédex");
                }
            } else {
            snprintf(b->story, sizeof b->story, "%s", STORY[step].name);
            if (STORY[step].map && frFindMap(fr, STORY[step].map, &g, &n)) destination = g << 8 | n;
            depth = 24; /* the story goes further afield than errands do */
            const char *leader = strstr(STORY[step].name, "· ") ? strstr(STORY[step].name, "· ") + 3 : STORY[step].name;
            if (STORY[step].kind == STEP_TEACH) {
                b->activity = BOT_TEAM;
                b->teachStep = step;
                int pressed = teach(b, fr, &s, STORY[step].item, STORY[step].move);
                if (pressed >= 0) return pressed;
                kindOf = "_PokemonCenter_1F", pc = true, depth = 8; /* no one in the party can learn it: fetch who can */
                snprintf(text, sizeof text, "Take %s out of the PC", b->pick.name);
                what = text;
                because(b, "%s can learn %s", b->pick.name, STORY[step].move);
            } else if (STORY[step].kind == STEP_GO) { /* there, and wait for it; or onto its trigger tiles (below) */
                if (STORY[step].flag == 0x82C && !strncmp(label, "PokemonLeague_", 14) && here != destination) { /* Lance's room: the
                                       Champion's battle starts on walking in, so the bag first, as before each of the Elite Four,
                                       and the plan's opener first (it went in as Lance left it: run 5's Lapras at 8 HP) */
                    if (fieldHeal(b, fr, &s, here, s.x, s.y, leagueHealAt(fr))) {
                        because(b, "No leaving the League: the bag before the Champion");
                        return press(b, FR_START, 4, 12, "START");
                    }
                    if (open(b, fr, &s, championTrainer(b, fr), "the Champion")) return press(b, FR_START, 4, 12, "START");
                }
                snprintf(text, sizeof text, "Story: %s", STORY[step].name);
                what = text;
                because(b, STORY[step].targets[0] ? "Its scene starts on stepping there" : STORY[step].flag == 0x82C ? "Everything's done: on to the last battle"
                                                                                                                 : "Getting there moves the story on");
                if (here == destination && STORY[step].targets[0]) trigger = step;
                else if (here == destination) return press(b, 0, 0, 20, "wait");
            } else if (STORY[step].kind == STEP_BOULDER && !ballsHeld(b, fr) && legendPast(b, fr, step) && !ballsOut) { /* (balls to be had:
                                       see ballsOut) */
                /* boulders a legendary's past (Seafoam's, Mt. Ember's) with no balls to throw at it: balls first, by the Seagallop if
                   need be, since leaving for them puts the boulders back (run 6, Moltres's four pushed with only the Master Ball, set
                   off for balls; below the foot's two, put back, the puzzle came first again, and up it went, and down, for good) */
                char name[16];
                frSpeciesName(fr, legendPast(b, fr, step), name);
                kindOf = ballMart(b, fr, here, s.x, s.y), person = "_EventScript_Clerk", shop = true, b->stockUp = legendPast(b, fr, step) == 126 ? 20 : 50, b->wantBalls = true,
                depth = 24, destination = -1; /* (Magmar, a 5% grass species with a catch rate of 45, isn't a bird: ₽24,000 of Ultra Balls at an island's Mart) */
                snprintf(text, sizeof text, "Buy balls for %s first", name);
                what = text;
                because(b, "%s is past these boulders, and there are no balls to throw at it", name);
            } else if (STORY[step].kind == STEP_BOULDER) { /* to the boulder; on its map, Strength and the pushes (below) */
                snprintf(text, sizeof text, "Story: %s", STORY[step].name);
                what = text;
                because(b, "Strength: a boulder on the switch brings a barrier down");
                { /* the way there: beside where it starts (on its map too: Seafoam B1F's second boulder is in a part reached only
                     by 1F's ladder, and run 1 stood in the other part with no way through) */
                    static _Thread_local FRMap at;
                    if (frMapAt(fr, destination >> 8, destination & 255, &at))
                        for (int i = 0; i < at.templateCount; i++)
                            for (int d = 0; at.templates[i].localId == STORY[step].boulder && d < 4; d++) {
                                int a = worldArea(fr, destination, at.templates[i].x + DX[d], at.templates[i].y + DY[d], false), k = 0;
                                while (k < destArea.count && destArea.area[k] != a) k++;
                                if (a && k == destArea.count && k < 4) destArea.area[destArea.count++] = a;
                            }
                    bool near = !destArea.count;
                    for (int d = -1, own = worldArea(fr, here, s.x, s.y, false); d < 4 && !near && (d < 0 || !own); d++) { /* (on a tile
                                       of no area of its own, where the last boulder was, any side: the Ruby Path's B2F pushed one
                                       off (9,3) and stood there, which is the left side's area first, and the next boulder's is
                                       the right side's) */
                        int a = d < 0 ? own : worldArea(fr, here, s.x + DX[d], s.y + DY[d], false);
                        for (int k = 0; a && k < destArea.count; k++) near |= destArea.area[k] == a;
                    }
                    for (int i = 0; here == destination && !near && i < m.liveCount; i++) { /* or a way to it on the live map: a
                                       boulder pushed off where it starts opens a way the planner (by where they start) doesn't
                                       know, and the player stays put as it's pushed (B3F's (10,4) right, then to (15,13)) */
                        bool push;
                        if (m.live[i].localId == STORY[step].boulder)
                            near = boulderMove(&m, b, STORY[step].boulder, s.x, s.y, m.live[i].x, m.live[i].y, STORY[step].toX, STORY[step].toY, &push) >= 0;
                    }
                    if (here == destination && near) boulder = step;
                }
            } else if (STORY[step].kind == STEP_FIELD) { /* to its tile; there, the move (below) */
                snprintf(text, sizeof text, "Story: %s", STORY[step].name);
                what = text;
                because(b, "%s from the party menu, standing there, opens the way", STORY[step].move);
                int a = destination >= 0 ? worldArea(fr, destination, STORY[step].toX, STORY[step].toY, false) : 0;
                if (a) destArea.area[destArea.count++] = a;
                if (here == destination) field = step;
            } else if (STORY[step].kind == STEP_TALK) { /* whoever of its targets is there, once it's on their map */
                person = STORY[step].targets[0];
                for (int i = 0; here == destination && i < 4 && STORY[step].targets[i]; i++) {
                    int x, y, side, trainer;
                    snprintf(who, sizeof who, "%s%s", label, STORY[step].targets[i]);
                    if ((trainer = talkTrainer(fr, frSym(fr, who))) > 0 && frTrainerBeaten(fr, trainer)) continue; /* beaten: on to the next */
                    if (notMine(fr, frSym(fr, who))) continue; /* the Dojo's ball this run's slot doesn't take */
                    if (findPerson(fr, &m, frSym(fr, who), &x, &y) || findSign(&m, frSym(fr, who), &x, &y, &side)) {
                        person = STORY[step].targets[i];
                        break;
                    }
                }
                snprintf(text, sizeof text, "Story: %s", STORY[step].name);
                what = text;
                because(b, "Everything in reach is done: on with the story");
                destArea = targetArea(fr, destination, STORY[step].map, person);
                snprintf(who, sizeof who, "%s%s", STORY[step].map, person);
                int level, wild = frScriptWild(fr, frSym(fr, who), &level);
                WorldRoute mart;
                bool sure = frNational(fr, wild) == 150 && frItemCount(fr, frItemId(fr, "MASTER BALL")); /* (Mewtwo: the Master Ball, kept for it) */
                if (wild > 0 && !frOwned(fr, frNational(fr, wild)) && ballsWorth(b, fr) < 15 && (ballsHeld(b, fr) ? frMoney(fr) - shopReserve(fr) >= 1200 : frMoney(fr) >= 1000) && !sure && frFrames(fr) >= b->quietUntil &&
                    worldRoute(fr, here, s.x, s.y, 8, ^bool(int map, int area) { return labelEndsWith(fr, map, "_Mart"); }, &mart)) { /* (with no
                                       Mart a walk away, on with what it has: run 3, on One Island, waited for one for Mewtwo for hours) */
                    /* a battle there's no second go at (Snorlax): plenty of balls first */
                    char name[16];
                    frSpeciesName(fr, wild, name);
                    kindOf = ballMart(b, fr, here, s.x, s.y), person = "_EventScript_Clerk", shop = true, b->stockUp = 20, depth = 8;
                    snprintf(text, sizeof text, "Stock up on balls for %s", name);
                    because(b, "There's one chance to catch %s: running or knocking it out loses it", name);
                }
            } else {
                /* Who fights the leader (see team.h): worked out again when the party changes, and now and then. It leads
                   the party, fetched from the PC if need be, and trains to the level it'd win at. */
                planFighter(b, fr, &s, step);
                const TeamPick *p = &b->pick;
                b->teamOp = !p->found || p->partySlot == 0 ? TEAM_NONE : p->partySlot < 0 ? TEAM_FETCH : training(b, &s) ? TEAM_LEAD : TEAM_NONE;
                b->trainTo = p->found ? p->need : 0; /* (only as far as readiness asks: no level cap, no set levels) */
                /* The League: once in, there's no leaving till it's won (or lost), so all the training's done before, to
                   the level the hardest still ahead (up to the Champion) asks; inside, none, and healing's from the bag. */
                bool league = STORY[step].map && !strncmp(STORY[step].map, "PokemonLeague_", 14);
                bool inLeague = league && !strncmp(frMapLabel(fr, s.mapGroup, s.mapNum), "PokemonLeague_", 14);

                int stockWant = 0;
                if (inLeague) { /* the whole team fights each of them: everyone back up, cured, and near full while the bag's deep
                                   (healing here costs no turn; in there, each item gives them a free hit) */
                    b->trainTo = 0;
                    if (fieldHeal(b, fr, &s, here, s.x, s.y, leagueHealAt(fr))) {
                        because(b, "No leaving the League: the bag before %s", leader);
                        return press(b, FR_START, 4, 12, "START");
                    }
                }
                destination = -1; /* until it's ready */
                if (b->teamOp == TEAM_FETCH) {
                    kindOf = "_PokemonCenter_1F", pc = true;
                    snprintf(text, sizeof text, "Take %s out of the PC", p->name);
                    what = text;
                    whyTrain(b, p->name, p->need, leader, "");
                } else if (b->teamOp == TEAM_LEAD) {
                    b->activity = BOT_TEAM;
                    snprintf(b->goal, sizeof b->goal, "Put %s first in the party", p->name);
                    whyTrain(b, p->name, p->need, leader, ": it leads while it trains");
                    return press(b, FR_START, 4, 12, "START");
                } else if (!inLeague && (lead->hp * 100 < lead->maxHp * (b->healAt + 10) || aceHurt || b->lowPP)) {
                    kindOf = "_PokemonCenter_1F", person = "_EventScript_Nurse", what = b->lowPP ? "Restore PP at the nearest Pokémon Center" : "Heal up at the nearest Pokémon Center";
                    if (b->lowPP) because(b, "%s's attacks are nearly out of PP", lead->species);
                    else if (aceHurt) because(b, "%s is down to %d%% HP", ace->species, ace->hp * 100 / ace->maxHp);
                    else because(b, "%s is down to %d%% HP", lead->species, leadHp);
                } else if (p->found && p->partySlot >= 0 ? training(b, &s) : lead->level < b->trainTo && !b->rush) {
                    hunt = train = true, depth = 4;
                    if (p->found) whyTrain(b, p->name, p->need, leader, "");
                    else because(b, "Everything in reach is done; Lv %d before %s", b->trainTo, STORY[step].name);
                } else if (hp < maxHp && !inLeague) {
                    kindOf = "_PokemonCenter_1F", person = "_EventScript_Nurse", what = "Heal up to full before the gym";
                    because(b, "There's no running from a gym battle");
                } else if (league && !inLeague && leagueNeed(fr, &stockWant) && frFrames(fr) - b->leagueShopAt > 10 * 3600 && b->leagueTalks < 4 &&
                           !strncmp(label, "IndigoPlateau", 13)) {
                    kindOf = "_Mart", person = "_EventScript_Clerk", shop = true, b->leagueStock = true, depth = 4; /* (the Plateau's: see
                                       leagueNeed; once its menu's been up, then in with what it has; four words with no menu, given up:
                                       a test run, fresh from the nurse beside the clerk, talked once and went in with an empty bag) */
                    what = "Stock up for the League";
                    because(b, "No Mart or Center inside, and a loss is a new game: Revives, healing items, Full Heals (₽%d)", frMoney(fr));
                } else if (!sceneFirst(b, fr, storyTrainer(fr, step)) && open(b, fr, &s, storyTrainer(fr, step), leader)) {
                    return press(b, FR_START, 4, 12, "START");
                } else {
                    if (frFindMap(fr, STORY[step].map, &g, &n)) destination = g << 8 | n;
                    const int room = destination;
                    WorldRoute held;
                    if (league && !inLeague && room >= 0 && frFindMap(fr, "IndigoPlateau_PokemonCenter_1F", &g, &n) &&
                        !worldRoute(fr, here, s.x, s.y, 8, ^bool(int map, int area) { return map == room; }, &held)) {
                        /* the League's held (its rooms aren't linked: see world.c): wait at the Plateau's Center, rather than
                           try every door on Victory Road's floors (run 5, between 2F and 3F) */
                        destination = g << 8 | n;
                        what = "Wait at the Indigo Plateau: the League is held";
                        because(b, "No challenging the Elite Four until the team can win it");
                        if (here == destination) b->movedAt = b->progressAt = frFrames(fr); /* waiting there on purpose: not stuck */
                    } else {
                    person = STORY[step].targets[0], gymStep = true;
                    destArea = targetArea(fr, destination, STORY[step].map, person);
                    snprintf(text, sizeof text, "Challenge %s", STORY[step].name);
                    what = text;
                    if (b->forMoney && league && !inLeague) because(b, "₽%d, and nothing left to sell: the League pays out again", frMoney(fr));
                    else because(b, "%s is Lv %d and at full HP", lead->species, lead->level);
                    if (here == destination && !strcmp(STORY[step].map, "VermilionCity_Gym") && !frFlag(fr, 0x264)) {
                        /* Lt. Surge's door: two switches in the trash cans, the second next to the first; the game keeps
                           which ones in variables 0x4000 and 0x4001 (flag 1: the first is found; 0x264: both) */
                        static _Thread_local char can[48];
                        snprintf(can, sizeof can, "_EventScript_TrashCan%d", frVar(fr, frFlag(fr, 1) ? 0x4001 : 0x4000));
                        person = can;
                        snprintf(text, sizeof text, "Find the %s switch in the trash cans", frFlag(fr, 1) ? "second" : "first");
                        because(b, "Lt. Surge's door opens with two hidden switches");
                    }
                    }
                }
            }
            } /* (the post-game, above) */
        } else if (stage == BOT_DELIVER_PARCEL) {
            if (!b->parcel) b->parcel = frItemId(fr, "OAK'S PARCEL");
            const char *place = "PalletTown_ProfessorOaksLab";
            because(b, "Oak's errand opens the way: no Pokédex, no Poké Balls for sale");
            if (!frHasItem(fr, b->parcel))
                place = "ViridianCity_Mart", person = "_EventScript_Clerk", what = "Pick up Oak's Parcel at the Viridian Mart";
            else if (hp * 10 < maxHp * 7)
                place = "ViridianCity_PokemonCenter_1F", person = "_EventScript_Nurse", what = "Heal up at the Pokémon Center";
            else
                person = "_EventScript_ProfOak", what = "Take the Parcel to Oak";
            if (frFindMap(fr, place, &g, &n)) destination = g << 8 | n;
        } else if (destination < 0 && !kindOf && frFindMap(fr, "ViridianCity", &g, &n)) /* (not over the Plateau, from plateauFirst, nor
                                       for the nearest of a kind: a PC job at the Plateau, its Center a door away, flew to Viridian's
                                       for it, Fly aiming at this) */
            destination = g << 8 | n;

        /* A scene that keeps starting on this map (a guard who walks you back) means its trigger tiles are a wall for
           now. One that starts once (a tutorial, a rival) is just part of the way. */
        bool repeats = false;
        for (int i = 0; i < 8; i++) repeats |= b->sceneMaps[i] / FR_MAX_EVENTS == here && b->scenes[i] >= 2;
        for (int i = 0; i < m.coordCount; i++) /* ...unless it stands on one (Pokémon Tower's healing zone): that would wall it in */
            if (m.coords[i].active && m.coords[i].x == s.x && m.coords[i].y == s.y) repeats = false;
        for (int i = 0; repeats && i < m.coordCount && m.liveCount < 64; i++)
            if (m.coords[i].active) m.live[m.liveCount++] = (typeof(m.live[0])){m.coords[i].x, m.coords[i].y, -1}, sceneWalls++;
        if (b->ambush > 0 && (frTrainerBeaten(fr, b->ambush) || ambushReady(b, fr, &s, b->ambush))) b->ambush = 0;
        for (int i = 0; b->ambush > 0 && here == b->ambushMap && !repeats && i < m.coordCount && m.liveCount < 64; i++) /* not ready
                                                                                                    for whoever's waiting: not yet */
            if (m.coords[i].active && frScriptTrainer(fr, m.coords[i].script) == b->ambush)
                m.live[m.liveCount++] = (typeof(m.live[0])){m.coords[i].x, m.coords[i].y, -1}, sceneWalls++;
        b->nursing = person && strstr(person, "Nurse");
        if (b->nursing) b->activity = BOT_HEAL;
        if (shop) b->activity = BOT_SHOP;
        if (pc) b->activity = BOT_TEAM;
        if (pc && frFrames(fr) < b->pcBlockUntil) { /* (see the PC watchdog in organize: not to it till then) */
            pc = false, b->teamOp = TEAM_NONE, b->swapping = false;
            if (labelEndsWith(fr, here, "_PokemonCenter_1F")) { /* nothing else to do: waiting it out where it is, on purpose (run 2
                                       stood outside the Plateau's Center with nowhere to go, and was counted stuck) */
                b->movedAt = b->progressAt = frFrames(fr);
                snprintf(b->goal, sizeof b->goal, "A PC loop: its jobs rest a while");
                because(b, "It went back to the PC for the same thing too often");
                return press(b, 0, 0, 20, "wait");
            }
            kindOf = "_PokemonCenter_1F", what = "A PC loop: to a Pokémon Center to wait"; /* (a Center's, not its PC) */
        }
        if (gymStep) b->activity = BOT_GYM;
        else if (person && destination >= 0 && stage == BOT_BEAT_BROCK && !b->nursing) b->activity = BOT_STORY;
        if (!hunt && !train && !b->object && (destination >= 0 || kindOf) && s.overworld && !s.locked && b->mission == BOT_PLAY) {
            int t = flyTarget(b, fr, &s, here, destination, kindOf, &destArea);
            if (t >= 0) {
                b->flyTo = t, b->flyAt = frFrames(fr);
                because(b, "Flying beats walking there");
                return press(b, FR_START, 4, 12, "START");
            }
        }
        WorldRoute r = toObject;
        bool found = b->object != 0;
        __block int best = 0; /* hunting: the best odds in reach, so a floor where they're 6% beats a nearer 1% one (Clefairy
                                 in Mt. Moon: 1F 1%, B2F 6%) */
        if (hunt && !train)
            worldReach(fr, here, s.x, s.y, depth, ^(int map, int area, int d) {
                int odds = huntOdds(fr, map, area, NULL);
                if (odds > best) best = odds;
            });
        if (hunt && !train && b->mission == BOT_PLAY && frFlag(fr, 0x82C) && !b->object) { /* none a walk away: flown or sailed to the
                                       best there is (see farHunt), as a story errand goes */
            static _Thread_local char farNames[64], farText[96];
            int far = farHunt(b, fr, here, best, farNames, sizeof farNames);
            if (far >= 0) {
                char where[48];
                worldPretty(frMapLabel(fr, far >> 8, far & 255), where, sizeof where);
                hunt = false, destination = far, depth = 48, destArea.count = 0, kindOf = NULL, person = NULL;
                snprintf(farText, sizeof farText, "To %s, to hunt", where);
                what = farText;
                because(b, "Nothing it wants a walk away: %s there", farNames);
                if (s.overworld && !s.locked) {
                    int t = flyTarget(b, fr, &s, here, destination, NULL, &destArea);
                    if (t >= 0) {
                        b->flyTo = t, b->flyAt = frFrames(fr);
                        because(b, "%s at %s: a flight away", farNames, where);
                        return press(b, FR_START, 4, 12, "START");
                    }
                }
            }
        }
        int lv = s.partyCount ? s.party[0].level : 0, foundPass = -1; /* training: the one leading */
        if (train && !found && b->mission == BOT_PLAY && s.partyCount && s.party[0].speciesId) { /* where it gets its EXP
                                       soonest (see trainingSpot) */
            FRSpecies sp;
            int to = b->pick.found && b->pick.need > lv ? b->pick.need : b->trainTo > lv ? b->trainTo : lv + 1, town;
            frSpeciesInfo(fr, s.party[0].speciesId, &sp);
            const int spot = trainingSpot(b, fr, &s, here, s.x, s.y, frExperience(fr, sp.growth, to) - frExperience(fr, sp.growth, lv), &town);
            if (spot >= 0 && town < 0) {
                found = worldRoute(fr, here, s.x, s.y, 24, ^bool(int map, int area) { return map == spot && worldGrass(fr, map, area); }, &r);
                if (found) foundPass = 0;
            } else if (spot >= 0 && !b->object && s.overworld && !s.locked) {
                char name[40];
                worldPretty(frMapLabel(fr, spot >> 8, spot & 255), name, sizeof name);
                b->flyTo = town, b->flyAt = frFrames(fr);
                because(b, "%s gets its EXP soonest at %s: a flight away", s.party[0].species, name);
                return press(b, FR_START, 4, 12, "START");
            }
        }
        for (int pass = 0; pass < 3 && !found; pass++) { /* hunting: somewhere they're common, else where the odds are within a
                                                             third of the best; training: where they're near its level, else the
                                                             nearest (run 6 raised a Lv 27 Doduo on Route 2's Lv 3 Pidgeys) */
            int odds = pass ? (best * 2 / 3 > 1 ? best * 2 / 3 : 1) : 20, reach = train ? (pass ? 8 : 24) : depth; /* (training at its
                                       level: as far as it takes, flown to; run 2 raised a Lv 25 Hitmonchan in Victory Road's 40s) */
            if (pass == 2 && (!destArea.count || inMansion(fr, destination) || toSomeone)) break; /* (the Mansion: its switches, below;
                                       someone giving or trading out of reach: not their map for them, but later, below) */
            if (pass == 2) destArea.count = 0; /* the story target's own area out of reach as the ROM lays it out (Lt. Surge behind
                                            beams the switches take down): its map will do, and what's there gets solved on arrival */
            found = worldRoute(fr, here, s.x, s.y, reach, ^bool(int map, int area) {
                bool wild = worldGrass(fr, map, area); /* tall grass, or a cave's floor */
                if (train) return wild && trainingGround(fr, map) && (pass || (wildLevel(fr, map) * 3 >= lv * 2 && wildLevel(fr, map) <= lv + 5));
                if (hunt) return huntOdds(fr, map, area, NULL) >= odds;
                bool near = !destArea.count;
                for (int k = 0; k < destArea.count; k++) near |= area == destArea.area[k];
                if (kindOf && !strcmp(kindOf, "_Mart") && !strcmp(frMapLabel(fr, map >> 8, map & 255), "IndigoPlateau_PokemonCenter_1F"))
                    return true; /* the Plateau's Mart is a counter in its Center: the only one north of Victory Road */
                return kindOf ? labelEndsWith(fr, map, kindOf) : map == destination && near;
            }, &r);
            if (found) foundPass = pass;
        }
        int mapType = frMapType(fr, here >> 8, here & 255); /* (Fly's only from outdoors: towns, routes, the sea) */
        if (train && foundPass != 0 && !b->object && b->mission == BOT_PLAY && s.overworld && !s.locked && flyer(fr, &s) >= 0 && !onSevii(fr, here) &&
            (mapType == 1 || mapType == 2 || mapType == 3 || mapType == 6)) { /* none at its level
                                       a walk away: grass at its level by a town it can fly to (from the Indigo Plateau, a walk only
                                       reaches Victory Road's 40s and Route 22's 3s) */
            if (townCount < 0) readTowns(fr);
            int town = -1, fewest = 9;
            for (int i = 0; i < townCount; i++) {
                WorldRoute t;
                if (towns[i].map == here || !frFlag(fr, towns[i].flag) || (i == b->flyBad && frFrames(fr) < b->flyBadUntil)) continue;
                if (worldRoute(fr, towns[i].map, towns[i].x, towns[i].y, 8, ^bool(int map, int area) {
                        return worldGrass(fr, map, area) && trainingGround(fr, map) && wildLevel(fr, map) * 3 >= lv * 2 && wildLevel(fr, map) <= lv + 5;
                    }, &t) && t.doors < fewest) fewest = t.doors, town = i;
            }
            if (town >= 0) {
                b->flyTo = town, b->flyAt = frFrames(fr);
                because(b, "Grass at %s's level is a flight away", s.party[0].species);
                return press(b, FR_START, 4, 12, "START");
            }
        }
        if (!found && !hunt && !kindOf && destination >= 0 && depth >= 24) { /* the story further than that (run 5: Viridian to Mr. Fuji's
                                                                             floor, by Rock Tunnel, is 30 doors) */
            bool strict = destArea.count && (inMansion(fr, destination) || toSomeone); /* (where they stand, as above: the Secret Key
                                       across B1F from its stairs was "in reach" by the map alone, and it walked into "no way") */
            found = worldRoute(fr, here, s.x, s.y, 48, ^bool(int map, int area) {
                bool near = !strict;
                for (int k = 0; k < destArea.count && !near; k++) near = area == destArea.area[k];
                return map == destination && near;
            }, &r);
        }
        if (!found && !hunt && (destination >= 0 || kindOf)) { /* a way the planner doesn't see, past boulders pushed aside, from
                                       another part of this map (see liveAreas) */
            bool strict = destArea.count && (inMansion(fr, destination) || toSomeone);
            const Areas near = destArea;
            const char *of = kindOf;
            const int to = destination;
            WorldRoute *way = &r;
            found = liveAreas(b, fr, &m, here, s.x, s.y, ^bool(int x, int y) {
                return worldRoute(fr, here, x, y, 48, ^bool(int map, int area) {
                    bool ok = !strict;
                    for (int k = 0; k < near.count && !ok; k++) ok = area == near.area[k];
                    if (of && !strcmp(of, "_Mart") && !strcmp(frMapLabel(fr, map >> 8, map & 255), "IndigoPlateau_PokemonCenter_1F")) return true;
                    return of ? labelEndsWith(fr, map, of) : map == to && ok;
                }, way);
            });
        }
        if (!found && !hunt && (destination >= 0 || kindOf) && stage == BOT_BEAT_BROCK && b->mission == BOT_PLAY) { /* another island, or
                                       Kanto from one: by the Seagallop (its sailor, and the row: see the choice list); a Mart too (a
                                       one-off's balls: One Island has none, and Mt. Ember's summit, Moltres's boulders pushed, went
                                       "no way there from here, later" and out to wait, which put them back, and up again, for good) */
            int port = seagallop(b, fr, here, s.x, s.y, destination, kindOf, &r);
            if (port < 0) { /* (no walk to a port from here: from past boulders pushed aside, see liveAreas) */
                WorldRoute was = r, *way = &r;
                __block int sailed = -1;
                const char *of = kindOf;
                const int to = destination;
                if (!liveAreas(b, fr, &m, here, s.x, s.y, ^bool(int x, int y) { return (sailed = seagallop(b, fr, here, x, y, to, of, way)) >= 0; })) r = was;
                else port = sailed;
            }
            static _Thread_local char sail[96];
            if (port >= 0) {
                found = true, person = PORTS[port].sailor, destArea.count = 0, shop = pc = false; /* (the sailor's words aren't a Mart's
                                       clerk's, nor a PC) */
                snprintf(sail, sizeof sail, "Sail from %s to %s", PORTS[port].name, PORTS[b->sailTo].name);
                what = sail;
                because(b, "No walking there: the Seagallop sails to %s", PORTS[b->sailTo].name);
                static _Thread_local long portFly; /* a long walk to the port (Vermilion, from the far side of Kanto): flown, if it can be.
                                       Once in 10 game seconds, since this and the story's own (above) each look afresh for the other */
                if (r.doors >= 5 && (frFrames(fr) - portFly > 600 || frFrames(fr) < portFly) && s.overworld && !s.locked) {
                    Areas any = {0};
                    int t = flyTarget(b, fr, &s, here, r.map, NULL, &any);
                    portFly = frFrames(fr);
                    if (t >= 0) {
                        b->flyTo = t, b->flyAt = frFrames(fr);
                        because(b, "Flying beats walking to the Seagallop");
                        return press(b, FR_START, 4, 12, "START");
                    }
                }
            } else if (port == -2 && s.overworld && !s.locked) { /* no walk to the port: flown to it, if it can be (else, below:
                                       outside first, to fly) */
                Areas any = {0};
                int t = flyTarget(b, fr, &s, here, r.map, NULL, &any);
                if (t >= 0) {
                    b->flyTo = t, b->flyAt = frFrames(fr);
                    because(b, "No walking to the Seagallop from here: flying");
                    return press(b, FR_START, 4, 12, "START");
                }
            } else if (sevii() && frFrames(fr) < b->ferryRest) { /* resting after a loop: at a Pokémon Center, waiting on purpose */
                if (labelEndsWith(fr, here, "_PokemonCenter_1F")) {
                    b->movedAt = b->progressAt = frFrames(fr);
                    snprintf(b->goal, sizeof b->goal, "The Seagallop rests a while: waiting");
                    because(b, "It sailed round in circles");
                    return press(b, 0, 0, 20, "wait");
                }
                found = worldRoute(fr, here, s.x, s.y, 8, ^bool(int map, int area) { return labelEndsWith(fr, map, "_PokemonCenter_1F"); }, &r);
                person = NULL, shop = pc = false, what = "The Seagallop rests a while: to a Pokémon Center to wait";
            }
        }
        if (found && train && b->mission == BOT_PLAY && r.map != here && r.doors >= 6 && s.overworld && !s.locked) { /* far: flown to */
            Areas any = {0};
            int t = flyTarget(b, fr, &s, here, r.map, NULL, &any);
            if (t >= 0) {
                b->flyTo = t, b->flyAt = frFrames(fr);
                because(b, "Flying beats walking there");
                return press(b, FR_START, 4, 12, "START");
            }
        }
        if (!found && hunt && !train && b->mission == BOT_PLAY) { /* nowhere to hunt from here (walled into Victory Road): on with
                                       the story, and hunting again in 10 game minutes (this ended run 6's game) */
            b->huntAfter = frFrames(fr) + 10 * 3600;
            snprintf(b->goal, sizeof b->goal, "Nowhere to hunt from here: on with the story");
            return press(b, 0, 0, 1, "-");
        }
        if (!found && hunt && !train) {
            b->done = true;
            snprintf(b->goal, sizeof b->goal, "Caught everything nearby! (%d new)", b->caught);
            return press(b, 0, 0, 1, "-");
        }
        bool mansionWay = false; /* the Mansion's switch is what's in the way: it's going somewhere in there, or it's shut in (a
                                   way out open, it's somewhere too far for this walk: out, and flown, as from anywhere else) */
        if (!found && (inMansion(fr, here) || inMansion(fr, destination))) {
            WorldRoute out;
            mansionWay = inMansion(fr, destination) || !worldRoute(fr, here, s.x, s.y, 6, ^bool(int map, int area) { return !inMansion(fr, map); }, &out);
        }
        if (mansionWay) { /* a floor further on the Mansion's way: the part of it by its statue (3F's other stairs come up in a
                             pocket with neither the statue nor the holes) */
            static const struct { const char *label; int x, y; } floors[3] = {{"PokemonMansion_B1F", -1, -1}, {"PokemonMansion_3F", 12, 6},
                                                                              {"PokemonMansion_2F", 2, 17}};
            for (int i = 0; i < (frHasItem(fr, frItemId(fr, "SECRET KEY")) ? 1 : 3) && !found; i++) {
                int g, n, spot = 0;
                if (floors[i].x >= 0 && frFindMap(fr, floors[i].label, &g, &n)) spot = worldArea(fr, g << 8 | n, floors[i].x, floors[i].y, true);
                if (!strcmp(label, floors[i].label) && (!spot || worldArea(fr, here, s.x, s.y, true) == spot)) break; /* there: its statue, if any */
                const char *floor = floors[i].label;
                found = worldRoute(fr, here, s.x, s.y, depth, ^bool(int map, int area) {
                    return !strcmp(frMapLabel(fr, map >> 8, map & 255), floor) && (!spot || area == spot);
                }, &r);
            }
            if (found) hunt = pc = false, person = NULL, b->object = 0;
        }
        if (((!found && mansionWay) || (inMansion(fr, here) && frFrames(fr) - b->walledAt < 1200)) && mansionStatue(fr, here, s.x, s.y, !inMansion(fr, destination), &statueX, &statueY)) { /* a
                                       switch first: when the world sees no way, or saw one the switch has shut (it's laid out as the
                                       ROM has it; runs 2 and 5 stood at B1F's stairs, the way the world saw walled off) */
            found = true, hunt = pc = false, person = NULL, b->object = 0, r.map = here, r.doors = 0;
            snprintf(text, sizeof text, "Press the Mansion's statue switch (%s)", frFlag(fr, 0x26C) ? "it's on" : "it's off");
            what = text;
            because(b, "No way on with the switch as it is");
        }
        if (!found) {
            /* The world is built from the ROM's layout, which can have this map wrong: walls the story has taken down
               since (Lt. Surge's beams). If it sees no way off this map at all, leave by any door the live map shows;
               from the next map, plans work again. */
            WorldRoute out;
            if (b->getNational && stage == BOT_BEAT_BROCK && person) { /* a gift or a trade with no way there from here: half an hour on,
                                       from wherever it's got to by then (run 3 went in and out of Vermilion for its Farfetch'd) */
                DexEntry errand = errandEntry(b, fr);
        const DexEntry *e = &errand;
                int slot = 1;
                for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
                b->skip[slot] = e->script, b->skipUntil[slot] = frFrames(fr) + 30 * 3600;
                b->getNational = b->getWas = 0, b->getAt = -100000;
                snprintf(b->goal, sizeof b->goal, "%s: no way there from here, later", what);
                return press(b, 0, 0, 20, "wait");
            }
            if (errandStep >= 0) { /* on with the story without it */
                int slot = 0;
                for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
                b->skip[slot] = errandScript(fr, errandStep), b->skipUntil[slot] = frFrames(fr) + 30 * 3600;
                snprintf(b->goal, sizeof b->goal, "%s: no way there from here, later", what);
                return press(b, 0, 0, 20, "wait");
            }
            int inside = frMapType(fr, here >> 8, here & 255); /* (indoors with a flyer: out, to fly there; runs 1 and 6 waited in the
                                       Plateau's Center for Bill in Cinnabar, Fly only working outdoors) */
            bool flyOut = flyer(fr, &s) >= 0 && inside != 1 && inside != 2 && inside != 3 && inside != 6 && !onSevii(fr, here);
            if (flyOut && worldRoute(fr, here, s.x, s.y, 4, ^bool(int map, int area) {
                    int t = frMapType(fr, map >> 8, map & 255);
                    return t == 1 || t == 2 || t == 3 || t == 6;
                }, &out)) { /* (outside: from there it flies, see flyTarget) */
                static _Thread_local char outside[96];
                snprintf(outside, sizeof outside, "%s: outside first, to fly", what);
                what = outside, r = out, found = true, hunt = pc = false, person = NULL, kindOf = NULL, b->object = 0;
            } else {
            if (b->repairs < 2 && worldRoute(fr, here, s.x, s.y, 1, ^bool(int map, int area) { return map != here; }, &out)) {
                snprintf(b->goal, sizeof b->goal, "%s (no way there from here)", what);
                return press(b, 0, 0, 20, "wait");
            }
            static _Thread_local char escape[96];
            snprintf(escape, sizeof escape, "%s: out of here first", what);
            what = escape, hunt = pc = false, person = NULL, b->object = 0, r.map = here;
            anyDoors(fr, &m, b, goal);
            kind = DOOR;
            }
        }
        int dg, dn, dx, dy; /* an elevator set to the wrong floor: the panel first */
        bool panel = r.doors && !r.hop.edge && r.hop.group < 0 && worldElevator(fr, here) && frDynamicWarp(fr, &dg, &dn, &dx, &dy) && (dg << 8 | dn) != r.hopMap;
        const char *place = frMapLabel(fr, r.map >> 8, r.map & 255);
        if (hunt && !train) b->huntMap = r.map, huntOdds(fr, r.map, r.area, &b->huntHow);
        if (!hunt || train) b->huntHow = DEX_GRASS;
        b->passing = b->mission == BOT_PLAY && !train && !(b->pick.found && b->pick.partySlot == 0 && lead->level < b->pick.need); /* the
                     fighter in training fights on the way; hunting, the rest are run from (a Lv 80 lead knocking out every Zubat
                     in Mt. Moon only runs out of PP and walks back to the Center) */
        if (hunt) {
            char name[64];
            worldPretty(place, name, sizeof name);
            int odds = train ? 0 : dexWantedThere(fr, r.map, b->huntHow, wantedNames, sizeof wantedNames);
            if (raiseInto[0]) snprintf(text, sizeof text, "Raise %s into %s: Lv %d of %d", s.party[0].species, raiseInto, s.party[0].level, b->trainTo);
            else if (trainFor) snprintf(text, sizeof text, "Train for %s: Lv %d of %d", who, s.party[0].level, b->trainTo);
            else if (train) snprintf(text, sizeof text, "Train on %s: %s Lv %d of %d", name, s.party[0].species, s.party[0].level, b->trainTo);
            else if (b->huntHow >= DEX_OLD_ROD) snprintf(text, sizeof text, "Fish on %s with the %s: %s", name, dexHowName(b->huntHow), wantedNames);
            else snprintf(text, sizeof text, "%s on %s: %s", b->huntHow == DEX_SURF ? "Surf" : "Hunt", name, wantedNames);
            what = text;
            b->activity = train ? BOT_TRAIN : BOT_HUNT;
            if (!train) because(b, "%d%% of encounters%s there are ones the Pokédex plan wants now", odds, b->huntHow >= DEX_OLD_ROD ? " (bites)" : "");
        }
        snprintf(b->goal, sizeof b->goal, "%s", what);
        snprintf(b->plan, sizeof b->plan, "%s", r.plan);
        if (r.doors) leaving = r.hop, away = true;
        if (panel) { /* the panel, to send the elevator to the floor the route wants */
            for (int i = 0; i < m.signCount; i++)
                if (frSymName(fr, m.signs[i].script) && strstr(frSymName(fr, m.signs[i].script), "FloorSelect")) talkX = m.signs[i].x, talkY = m.signs[i].y;
            kind = TALK, away = false, b->elevatorTo = r.hopMap;
            talkGoals(fr, &m, b, talkX, talkY, goal);
        } else if (r.doors && r.hop.edge) {
            kind = EDGE;
            push = edgeGoal(fr, &m, b, &r.hop, r.hopArea, goal);
        } else if (r.doors && r.hop.warp < 0 && r.hop.group >= 0) { /* thin ice, to fall through (see world.c): onto it, which cracks
                                 it, then off and back on (see the door's step, below) */
            if (r.hop.x < w && r.hop.y < m.height) goal[r.hop.y * w + r.hop.x] = 1, kind = DOOR;
        } else if (r.doors) { /* the door, or any going the same way: to the same spot (a doormat's tiles; Mt. Moon's ladders
                                 all go to the floor below, but each to its own spot), or right beside it */
            int from = worldArea(fr, here, r.hop.x, r.hop.y, true);
            for (int i = 0; i < m.warpCount; i++) {
                bool same = r.hop.group < 0 ? m.warps[i].group == 0x7F : m.warps[i].group == r.hop.group && m.warps[i].num == r.hop.num;
                same &= m.warps[i].warp == r.hop.warp || abs(m.warps[i].x - r.hop.x) + abs(m.warps[i].y - r.hop.y) <= 1;
                if (same && worldArea(fr, here, m.warps[i].x, m.warps[i].y, true) == from) kind = DOOR, doorGoal(&m, b, i, goal);
            }
        } else if (breedWalk) { /* back and forth across the town, steps for an egg or a hatch: to a tile 6 to 10 away (none where
                                   wild ones turn up, nor water, a door or a trigger), and from there to another, on land (Four
                                   Island's water has wild ones) */
            if (!s.surfing) m.surf = false;
            if (b->breedX < 0 || b->breedX >= w || b->breedY >= m.height || (s.x == b->breedX && s.y == b->breedY) || blocked(&m, b, b->breedX, b->breedY)) {
                b->breedX = -1;
                for (int y = 0; y < m.height; y++)
                    for (int x = 0; x < w; x++) {
                        int far = abs(x - s.x) + abs(y - s.y);
                        goal[y * w + x] = far >= 6 && far <= 10 && !blocked(&m, b, x, y) && !m.water[y * w + x] && !frEncounterType(fr, m.group, m.num, x, y);
                    }
                for (int i = 0; i < m.warpCount; i++)
                    if (m.warps[i].x >= 0 && m.warps[i].y >= 0 && m.warps[i].x < w && m.warps[i].y < m.height) goal[m.warps[i].y * w + m.warps[i].x] = 0;
                for (int i = 0; i < m.coordCount; i++)
                    if (m.coords[i].x >= 0 && m.coords[i].y >= 0 && m.coords[i].x < w && m.coords[i].y < m.height) goal[m.coords[i].y * w + m.coords[i].x] = 0;
            } else
                goal[b->breedY * w + b->breedX] = 1;
            kind = WALK;
        } else if (hunt && !train && b->huntHow >= DEX_OLD_ROD) { /* fish: to ground beside water a rod reaches (then, there, the
                                                                    rod: below) */
            bool level = false; /* shore at ground level (elevation 3) first: a raised platform's edge is refused (see noFish); but only ground the bot can walk
                                   to from where it is (an area of its own: 0 is none), else the platform's edge stays what there is */
            static _Thread_local int levelOff = -1;
            if (levelOff < 0) levelOff = getenv("FR_NO_LEVEL_FISH") != NULL; /* (TEST: no ground-level preference, the refused-spot memory alone) */
            int mine = levelOff ? 0 : worldArea(fr, here, s.x, s.y, false);
            for (int y = 0; y < m.height && mine > 0; y++)
                for (int x = 0; x < w; x++)
                    if (!blocked(&m, b, x, y) && !m.water[y * w + x] && fishFrom(&m, x, y) >= 0 && !noFishHas(b, here, x, y) && m.elevation[y * w + x] == 3 &&
                        worldArea(fr, here, x, y, false) == mine)
                        level = true;
            for (int y = 0; y < m.height; y++)
                for (int x = 0; x < w; x++)
                    if (!blocked(&m, b, x, y) && !m.water[y * w + x] && fishFrom(&m, x, y) >= 0 && !noFishHas(b, here, x, y) && (!level || m.elevation[y * w + x] == 3)) goal[y * w + x] = 1;
            for (int i = 0; i < m.warpCount; i++) /* not onto a door: that's leaving */
                if (m.warps[i].x >= 0 && m.warps[i].y >= 0 && m.warps[i].x < w && m.warps[i].y < m.height) goal[m.warps[i].y * w + m.warps[i].x] = 0;
            kind = FISH;
        } else if (hunt) { /* walk the grass (or a cave's floor), or surf the water, until something jumps out */
            bool surf = !train && b->huntHow == DEX_SURF;
            for (int y = 0; y < m.height; y++)
                for (int x = 0; x < w; x++)
                    if ((x != s.x || y != s.y) && !blocked(&m, b, x, y) && (surf ? worldWetTile(fr, here, x, y) : worldWildTile(fr, here, x, y))) goal[y * w + x] = 1;
            for (int i = 0; i < w * m.height; i++) /* not onto spinning floor: that's a ride */
                if (frSpinWay(m.behavior[i]) >= 0) goal[i] = 0;
            for (int i = 0; i < m.warpCount; i++) /* not onto a ladder or stairs: that's leaving */
                if (m.warps[i].x >= 0 && m.warps[i].y >= 0 && m.warps[i].x < w && m.warps[i].y < m.height) goal[m.warps[i].y * w + m.warps[i].x] = 0;
            kind = WALK;
        } else if (boulder >= 0 && b->repairs < 2) { /* Strength on (beside the boulder, A, YES: it's off on each new map), then
                                       the pushes; once plans afresh haven't helped, out by any door instead (below: its pushes
                                       came first, and run 6 never left) */
            int bx = -1, by = -1, d;
            bool push = false, out = false; /* out: plans afresh haven't helped (see repairs), and there's a walk to a door: out by
                                               it, below, as for everything else, not the pushes (run 4's went round that, a tile
                                               west to push and a tile east for the door, for days). Walled in, the pushes go on. */
            for (int i = 0; b->repairs >= 2 && !out && i < m.warpCount; i++) out = walkTo(fr, &m, s.x, s.y, m.warps[i].x, m.warps[i].y);
            for (int i = 0; i < m.liveCount; i++)
                if (m.live[i].localId == STORY[boulder].boulder) bx = m.live[i].x, by = m.live[i].y;
            for (int i = 0; bx < 0 && i < m.templateCount; i++) /* out of sight (the game keeps only those near the screen): towards
                                       where it starts, where it comes back (the Ruby Path's B3F, 31 wide) */
                for (int d = 0; m.templates[i].localId == STORY[boulder].boulder && !(m.templates[i].flag && frFlag(fr, m.templates[i].flag)) && d < 4; d++) {
                    int x = m.templates[i].x + DX[d], y = m.templates[i].y + DY[d];
                    if (x >= 0 && y >= 0 && x < w && y < m.height && !blocked(&m, b, x, y)) goal[y * w + x] = 1, kind = WALK;
                }
            if (bx < 0 && kind != WALK) b->todoAt = -100000; /* (gone: down the hole) */
            else if (bx < 0) b->activity = BOT_STORY;
            else if (!frFlag(fr, 0x805)) kind = TALK, talkX = bx, talkY = by, talkGoals(fr, &m, b, bx, by, goal);
            else if (!out && (d = boulderMove(&m, b, STORY[boulder].boulder, s.x, s.y, bx, by, STORY[boulder].toX, STORY[boulder].toY, &push)) >= 0) {
                b->lastDir = d, b->facing = -1;
                b->activity = BOT_STORY;
                return press(b, KEY[d], 16, push ? 24 : 0, push ? "push" : DIR[d]);
            } else { /* stuck against something: out and back in puts every boulder back */
                snprintf(b->goal, sizeof b->goal, "The boulder's stuck: out and back in to reset it");
                anyDoors(fr, &m, b, goal);
                kind = DOOR;
            }
        } else if (field >= 0) { /* onto its tile; there, facing north, START for the party menu (fieldMenus does the rest) */
            int fx = STORY[field].toX, fy = STORY[field].toY;
            b->activity = BOT_STORY;
            if (s.x == fx && s.y == fy) {
                if (frFacing(fr) != 1) return press(b, FR_UP, 6, 6, "up");
                b->fieldMove = 0, b->fieldAt = frFrames(fr);
                for (int id = 1; id <= 354 && !b->fieldMove; id++) {
                    FRMove mv;
                    if (frMoveInfo(fr, id, &mv) && !strcmp(mv.name, STORY[field].move)) b->fieldMove = id;
                }
                return press(b, FR_START, 4, 12, "START");
            }
            if (fx < w && fy < m.height) goal[fy * w + fx] = 1, kind = WALK;
        } else if (trigger >= 0) { /* onto one of the step's trigger tiles that's live (its scene: A through, see storyTrigger) */
            for (int i = 0; i < m.coordCount; i++)
                if (m.coords[i].active && storyTrigger(fr, label, m.coords[i].script) == trigger && !blocked(&m, b, m.coords[i].x, m.coords[i].y))
                    goal[m.coords[i].y * w + m.coords[i].x] = 1, kind = TRIGGER;
            b->activity = BOT_STORY;
        } else if (statueX >= 0) { /* from below, facing it; A, and YES */
            kind = TALK, talkX = statueX, talkY = statueY;
            if (!blocked(&m, b, statueX, statueY + 1)) goal[(statueY + 1) * w + statueX] = 1;
        } else if (b->hiddenMap >= 0 && here == b->hiddenMap) { /* a hidden item: face its tile, A */
            kind = TALK, talkX = b->hiddenX, talkY = b->hiddenY;
            talkGoals(fr, &m, b, talkX, talkY, goal);
        } else if (b->object) { /* an item ball or a trainer, here: walk up and press A */
            if (findPerson(fr, &m, b->object, &talkX, &talkY)) {
                kind = TALK;
                talkGoals(fr, &m, b, talkX, talkY, goal);
                /* One pacing up and down (or side to side) keeps stepping off the tile beside it as the bot steps on, in
                   lockstep: get into its line instead, where it walks up to the bot, or sees it on the bot's next step. */
                if (b->paceObject != b->object) b->paceObject = b->object, b->paceAxis = b->trailCount = 0, b->paceSince = frFrames(fr);
                else if (talkX != b->paceX || talkY != b->paceY) b->paceAxis = talkX != b->paceX ? 2 : 1;
                b->paceX = talkX, b->paceY = talkY;
                bool known = false; /* where it's walked */
                for (int i = 0; i < b->trailCount; i++) known |= b->trail[i][0] == talkX && b->trail[i][1] == talkY;
                if (!known && b->trailCount < 16) b->trail[b->trailCount][0] = talkX, b->trail[b->trailCount++][1] = talkY;
                if (b->activity == BOT_TRAINER && b->paceAxis) memset(goal, 0, sizeof goal);
                if (b->activity == BOT_TRAINER && b->paceAxis && b->trailCount >= 3 && frFrames(fr) - b->paceSince > 1500) {
                    /* still not caught up with (one walking a loop): wait on its way, where it'll come up to the bot */
                    for (int i = 0; i < b->trailCount; i++)
                        if ((b->trail[i][0] != talkX || b->trail[i][1] != talkY) && !blocked(&m, b, b->trail[i][0], b->trail[i][1]))
                            goal[b->trail[i][1] * w + b->trail[i][0]] = 1;
                    b->waiting = true;
                } else
                    for (int d = b->paceAxis == 1 ? 0 : 2; b->activity == BOT_TRAINER && b->paceAxis && d < (b->paceAxis == 1 ? 2 : 4); d++)
                        for (int k = 1, x = talkX + DX[d], y = talkY + DY[d]; k <= 4 && !blocked(&m, b, x, y); k++, x += DX[d], y += DY[d])
                            goal[y * w + x] = 1;
            } else
                b->todoAt = -100000; /* gone: picked up or moved on; look again */
        } else if (pc) { /* the PC: a tile to face (from below) and press A at */
            for (int i = 0; i < w * m.height && talkX < 0; i++)
                if (frIsPC(fr, m.behavior[i])) talkX = i % w, talkY = i / w;
            if (talkX >= 0) kind = TALK, talkGoals(fr, &m, b, talkX, talkY, goal);
        } else if (person) {
            snprintf(who, sizeof who, "%s%s", place, person);
            int side;
            if (findPerson(fr, &m, frSym(fr, who), &talkX, &talkY)) {
                kind = TALK;
                b->shopping = shop;
                talkGoals(fr, &m, b, talkX, talkY, goal);
            } else if (findSign(&m, frSym(fr, who), &talkX, &talkY, &side)) { /* from the side it faces, or any; a sign
                                                                           over several tiles (Silph's card-key doors), any of them */
                kind = TALK, sign = frSym(fr, who);
                for (int i = 0; i < m.signCount; i++) {
                    if (m.signs[i].script != sign || m.signs[i].kind >= 5) continue;
                    talkX = m.signs[i].x, talkY = m.signs[i].y, side = signSide(&m, i);
                    if (!side) talkGoals(fr, &m, b, talkX, talkY, goal);
                    else {
                        int x = talkX + (side == FR_EAST) - (side == FR_WEST), y = talkY + (side == FR_SOUTH) - (side == FR_NORTH);
                        if (!blocked(&m, b, x, y)) goal[y * w + x] = 1;
                    }
                }
            }
        }
    }
    if (b->repairs >= 2 && s.partyCount) { /* plans afresh didn't help: off this map by any door, and try again from there */
        memset(goal, 0, sizeof goal);
        anyDoors(fr, &m, b, goal);
        kind = DOOR;
        snprintf(b->goal, sizeof b->goal, "Stuck: leaving by any door");
    }
    if (kind == NONE && b->getNational && frFrames(fr) - b->movedAt > 1200) { /* an errand's person not on its map (a ball taken is hidden by its flag): set aside half
                                       an hour, not waited for at the door (run 3, Celadon's Eevee) */
        DexEntry errand = errandEntry(b, fr);
        if (errand.script && errand.map == (s.mapGroup << 8 | s.mapNum)) {
            int slot = 1;
            for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
            b->skip[slot] = errand.script, b->skipUntil[slot] = frFrames(fr) + 30 * 3600;
            b->getNational = b->getWas = 0, b->getAt = -100000;
            snprintf(b->goal, sizeof b->goal, "No one to see here for it: later");
            return press(b, 0, 0, 20, "wait");
        }
    }
    if (kind == NONE) return press(b, 0, 0, 20, "wait");

    int length = route(b, &m, s.x, s.y, goal, kind == TALK && abs(talkX - s.x) > abs(talkY - s.y));
    if (breedWalk && kind == WALK) /* (the tile it's walking to, kept till it's there) */
        b->breedX = length > 0 ? b->path[b->pathLength - 1][0] : -1, b->breedY = length > 0 ? b->path[b->pathLength - 1][1] : -1;
    if (sign && length >= 0) { /* of a sign's tiles, the one beside where the way ends */
        int ex = length ? b->path[b->pathLength - 1][0] : s.x, ey = length ? b->path[b->pathLength - 1][1] : s.y;
        for (int i = 0; i < m.signCount; i++)
            if (m.signs[i].script == sign && abs(m.signs[i].x - ex) + abs(m.signs[i].y - ey) == 1) talkX = m.signs[i].x, talkY = m.signs[i].y;
    }
    if (length < 0 && sceneWalls) { /* walling off a scene that repeats may shut it in (the S.S. Anne's ticket check, from
                                       the gangway): if no door can be reached with it walled off, walk through it after all.
                                       (Only something beyond it out of reach, like a ghost in Pokémon Tower: leave it shut.) */
        static _Thread_local uint8_t doors[128 * 128];
        memset(doors, 0, sizeof doors);
        for (int i = 0; i < m.warpCount; i++) doorGoal(&m, b, i, doors);
        if (route(b, &m, s.x, s.y, doors, false) < 0) {
            m.liveCount -= sceneWalls, sceneWalls = 0;
            length = route(b, &m, s.x, s.y, goal, kind == TALK && abs(talkX - s.x) > abs(talkY - s.y));
        }
    }
    if (length < 0 && getenv("FR_DEBUG_ROUTE")) { /* DEBUG */
        fprintf(stderr, "first try: kind %d talk (%d,%d) away %d object %x goals:", kind, talkX, talkY, away, b->object);
        for (int i = 0; i < w * m.height; i++) if (goal[i]) fprintf(stderr, " (%d,%d)", i % w, i / w);
        fprintf(stderr, "\n");
    }
    if (length < 0 && s.partyCount) { /* shut in by ice it cracked on its way (Icefall Cave 1F's, crossed to an item): through it,
                                         down to B1F, and back up the ladder (the ice is whole again on coming back) */
        static _Thread_local uint8_t cracked[128 * 128];
        bool any = false;
        for (int i = 0; i < w * m.height; i++) any |= (cracked[i] = m.behavior[i] == FR_CRACKED_ICE);
        if (any && (length = route(b, &m, s.x, s.y, cracked, false)) >= 0) {
            kind = DOOR, away = false;
            snprintf(b->goal, sizeof b->goal, "No way on: through the cracked ice, and round");
        }
    }
    if (length < 0 && s.partyCount) { /* shut in? A trainer it can reach may be what opens the way (barriers in the Rocket
                                         Hideout come down when the grunt by them is beaten): battle them first */
        memset(goal, 0, sizeof goal);
        int fx = -1, fy = -1;
        for (int i = 0; i < m.templateCount; i++) {
            int trainer = m.templates[i].trainerType ? frTrainerId(fr, m.templates[i].script) : -1, x, y;
            if (trainer <= 0 || frTrainerBeaten(fr, trainer) || !findPerson(fr, &m, m.templates[i].script, &x, &y)) continue;
            talkGoals(fr, &m, b, x, y, goal);
            fx = x, fy = y;
        }
        if (fx >= 0 && (length = route(b, &m, s.x, s.y, goal, false)) >= 0) {
            kind = TALK, talkX = b->path[b->pathLength ? b->pathLength - 1 : 0][0], talkY = b->path[b->pathLength ? b->pathLength - 1 : 0][1];
            for (int i = 0; i < m.templateCount; i++) { /* whose tile the route ends beside */
                int x, y, trainer = m.templates[i].trainerType ? frTrainerId(fr, m.templates[i].script) : -1;
                if (trainer > 0 && !frTrainerBeaten(fr, trainer) && findPerson(fr, &m, m.templates[i].script, &x, &y) &&
                    abs(x - (length ? b->path[b->pathLength - 1][0] : s.x)) + abs(y - (length ? b->path[b->pathLength - 1][1] : s.y)) == 1)
                    talkX = x, talkY = y;
            }
            snprintf(b->goal, sizeof b->goal, "Battle the trainer in the way");
            because(b, "No way on from here: beating them may open it");
            b->activity = BOT_TRAINER;
        }
    }
    if (frFrames(fr) - b->movedAt > 3600) { /* free to walk, yet on the same tile for a game minute: whatever it's after, it
                                               isn't getting there. Leave it (the item or trainer, or the way out) for half an hour. */
        if (b->object) {
            int slot = 0;
            for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
            b->skip[slot] = b->object, b->skipUntil[slot] = frFrames(fr) + 30 * 3600;
        }
        if (away) worldBlock(fr, here, worldArea(fr, here, s.x, s.y, true), &leaving, frFrames(fr) + 30 * 3600);
        else if (b->activity == BOT_HUNT) b->huntAfter = frFrames(fr) + 10 * 3600; /* a hunt here with no walk to its grass: not
                                       again for 10 minutes (run 4 picked the same one each minute, for 20, before the stalls
                                       counted) */
        b->avoidCount = b->noWay = 0, b->todoAt = -100000, b->movedAt = frFrames(fr);
        snprintf(b->goal, sizeof b->goal, "Stuck for a minute: trying something else");
        return press(b, 0, 0, 20, "wait");
    }
    if (length < 0) {
        if (inMansion(fr, here) && statueX < 0) b->walledAt = frFrames(fr); /* (its statue next: see above) */
        snprintf(b->goal, sizeof b->goal, "No way through, waiting");
        if (getenv("FR_DEBUG_ROUTE")) { /* DEBUG */
            fprintf(stderr, "no route from (%d,%d) kind %d avoid %d:", s.x, s.y, kind, b->avoidCount);
            for (int i = 0; i < w * m.height; i++) if (goal[i]) fprintf(stderr, " goal(%d,%d)%s", i % w, i / w, blocked(&m, b, i % w, i / w) ? "blocked" : "");
            for (int i = 0; i < b->avoidCount; i++) fprintf(stderr, " avoid(%d,%d)", b->avoid[i][0], b->avoid[i][1]);
            for (int i = 0; i < m.liveCount; i++) fprintf(stderr, " live(%d,%d)", m.live[i].x, m.live[i].y);
            fprintf(stderr, "\n");
        }
        b->avoidCount = 0; /* someone may have been standing in the way */
        if (away && ++b->noWay >= 5) { /* still shut: plan around it for half an hour */
            worldBlock(fr, here, worldArea(fr, here, s.x, s.y, true), &leaving, frFrames(fr) + 30 * 3600);
            b->noWay = 0;
        } else if (!away && b->object && ++b->noWay >= 5) { /* no way to that item or trainer: leave it for half an hour */
            int slot = 0;
            for (int i = 1; i < 8; i++) slot = b->skipUntil[i] < b->skipUntil[slot] ? i : slot;
            b->skip[slot] = b->object, b->skipUntil[slot] = frFrames(fr) + 30 * 3600;
            b->noWay = 0;
        }
        return press(b, 0, 0, 20, "wait");
    } /* noWay only clears on reaching another map: a way that keeps opening and shutting (a door that doesn't work, then
         one tried again) still counts up to giving up on it */
    for (int i = 0; b->mission == BOT_PLAY && s.partyCount && dex && i < m.coordCount; i++) { /* a trainer's scene ahead (a rival by
                                       the road): only when the party's ready for them. Not before the Pokédex: the rival's first
                                       battle, on the way out of Oak's lab, can't be trained for (and losing it isn't a blackout) */
        bool crossed = false;
        for (int k = 0; k < b->pathLength && m.coords[i].active && !crossed; k++) crossed = b->path[k][0] == m.coords[i].x && b->path[k][1] == m.coords[i].y;
        int trainer = crossed ? frScriptTrainer(fr, m.coords[i].script) : -1;
        if (trainer <= 0 || frTrainerBeaten(fr, trainer)) continue;
        char name[32];
        frTrainerName(fr, trainer, name);
        if (ambushReady(b, fr, &s, trainer)) {
            b->sceneFor = trainer, b->sceneAt = frFrames(fr);
            if (!frTrainerDouble(fr, trainer) && open(b, fr, &s, trainer, name)) return press(b, FR_START, 4, 12, "START");
            continue;
        }
        b->ambush = trainer, b->ambushMap = here;
        return press(b, 0, 0, 1, "-");
    }
    if (b->mission == BOT_PLAY && s.partyCount && !b->nursing && !b->healFirst) { /* a scene ahead (a rival waiting): go in at full strength */
        bool scene = false;
        for (int i = 0; i < m.coordCount && !scene; i++)
            for (int k = 0; k < b->pathLength && m.coords[i].active; k++) scene |= b->path[k][0] == m.coords[i].x && b->path[k][1] == m.coords[i].y;
        if (scene && (s.party[0].hp * 10 < s.party[0].maxHp * 9 || b->lowPP)) {
            b->healFirst = true;
            return press(b, 0, 0, 1, "-");
        }
    }
    b->hasTarget = true;
    b->targetX = length ? b->path[b->pathLength - 1][0] : s.x;
    b->targetY = length ? b->path[b->pathLength - 1][1] : s.y;
    if (kind == TALK) b->targetX = talkX, b->targetY = talkY;

    if (length == 0) { /* standing on the goal */
        if (kind == TALK) { /* face them (they, or the counter, block the way, so this only turns) and press A */
            if (b->waiting && abs(talkX - s.x) + abs(talkY - s.y) != 1) return press(b, 0, 0, 8, "wait for them");
            int d = talkY > s.y ? 0 : talkY < s.y ? 1 : talkX < s.x ? 2 : 3;
            if (b->facing != d) {
                b->facing = d;
                return press(b, KEY[d], 6, 6, DIR[d]);
            }
            b->facing = -1;
            if (b->shopping) { /* ten, or what the money stretches to */
                int worth = frFlag(fr, 0x82C) && (frMoney(fr) < SELL_BELOW || pocketFull(fr)) && frFrames(fr) >= b->sellAfter ? valuables(fr, NULL) : 0;
                if ((b->sellNow = worth > 0)) /* valuables first (see sell) */
                    b->sellWorth = worth, b->sellTries = 0, b->sellSince = b->sellSince ? b->sellSince : frFrames(fr);
                int count = (frMoney(fr) + worth) / 200; /* ten, or what the money stretches to at a Poké Ball's price */
                int held = ballsHeld(b, fr); /* ten more on a trip for balls; else only up to five (each word with the clerk on a
                                                trip for healing items bought ten more: 55 and counting) */
                b->shopFor = b->wantBalls || held < 5 ? held + (count < 10 ? count : 10) : held;
                b->stockFor = b->stockUp; /* (shop scales it to the kind it buys) */
                b->healFor = 10, b->healShopAt = frFrames(fr);
                b->leagueTalks += b->leagueStock; /* (the stock's done once the clerk's menu is up: see shop) */
                b->stockUp = 0;
            }
            if (!s.partyCount) b->justPicked = true;
            else b->talking = true;
            if (talkX >= 0 && talkY >= 0 && talkX < w && talkY < m.height && frIsPC(fr, m.behavior[talkY * w + talkX]))
                b->pcRound = true; /* (see botStep's loop watchdog: the PC's first line and away again is another go too) */
            if (b->nursing) b->lowPP = b->healFirst = false; /* she refills PP too */
            return press(b, FR_A, 4, 12, "A");
        }
        if (kind == TRIGGER) { /* stepping on it should have started a scene; if not, try another */
            if (++b->idleOnTarget > 2) avoid(b, s.x, s.y), b->idleOnTarget = 0;
            return press(b, 0, 0, 8, "wait");
        }
        if (kind == EDGE && away && !s.surfing && m.surf && waterAcross(fr, &m, &leaving, s.x, s.y)) { /* water over the edge: facing
                                       it (by the game's facing), A, YES to Surf (see waterAcross) */
            snprintf(b->action, sizeof b->action, "Surf");
            if (frFacing(fr) != push) return press(b, KEY[push], 6, 6, DIR[push]);
            b->facing = -1, b->talking = true, b->sameSpot = 0;
            return press(b, FR_A, 4, 12, "A: Surf");
        }
        if (kind == EDGE) return press(b, KEY[push], 40, 0, DIR[push]);
        if (kind == FISH) { /* face the water, then the rod (see rodMenus). By the game's facing, not the press: one that
                               didn't turn them (just off a step) cast at the path, "This isn't the time to use that!" */
            int d = fishFrom(&m, s.x, s.y);
            if (d < 0) return press(b, 0, 0, 4, "wait");
            if (frFacing(fr) != d) return press(b, KEY[d], 6, 6, DIR[d]);
            b->fishing = true, b->fishingAt = frFrames(fr);
            return press(b, FR_START, 4, 12, "START");
        }
        /* Doors, stairs and mats warp when you push against them (the bedroom stairs: left). Pushing toward open
           floor would just step off, so take turns pushing at each blocked side. */
        int sides[4], n = 0;
        for (int d = 0; d < 4; d++)
            if (blocked(&m, b, s.x + DX[d], s.y + DY[d])) sides[n++] = d;
        if (m.behavior[s.y * w + s.x] == FR_CRACKED_ICE) /* ice cracked underfoot, to fall through: off it, and back on */
            for (int d = 0; d < 4; d++) {
                int x = s.x + DX[d], y = s.y + DY[d];
                if (!blocked(&m, b, x, y) && m.behavior[y * w + x] != FR_CRACKED_ICE) return press(b, KEY[d], 16, 4, DIR[d]);
            }
        bool pad = m.behavior[s.y * w + s.x] == 0x67; /* a warp pad: no use pushing at all */
        if ((pad || b->sameSpot >= 2 * n + 1) && !b->steppedOff && n < 4) { /* a ladder or hole only works when you step onto
                                                                       it, not on the one you arrived on: step off, then back */
            b->steppedOff = true, b->sameSpot = 0;
            for (int d = 0; d < 4; d++)
                if (!blocked(&m, b, s.x + DX[d], s.y + DY[d])) return press(b, KEY[d], 16, 4, DIR[d]);
        }
        if (b->sameSpot >= 2 * n + 1) { /* some listed doors do nothing (half of a doormat); cross it off */
            avoid(b, s.x, s.y);
            b->sameSpot = 0, b->steppedOff = false;
            return press(b, 0, 0, 1, "-");
        }
        int d = n ? sides[b->sameSpot % n] : b->lastDir;
        return press(b, KEY[d], 40, 0, DIR[d]);
    }

    int nx = b->path[0][0], ny = b->path[0][1], d = ny > s.y ? 0 : ny < s.y ? 1 : nx < s.x ? 2 : 3;
    int gap = abs(nx - s.x) + abs(ny - s.y), mx = (nx + s.x) / 2, my = (ny + s.y) / 2;
    bool hop = gap == 2 && (nx == s.x || ny == s.y) && ledge(&m, my * w + mx) >= 0; /* over a ledge: the step lands past it */
    if (gap != 1 && !hop) return press(b, 0, 0, 4, "wait"); /* planned from mid-step: plan again once it's settled */
    for (int i = 0; i < treeCount; i++)
        if (trees[i][0] == nx && trees[i][1] == ny) { /* a tree in the way: face it, A, and YES to Cut */
            snprintf(b->action, sizeof b->action, "Cut");
            if (b->facing != d) {
                b->facing = d;
                return press(b, KEY[d], 6, 6, DIR[d]);
            }
            b->facing = -1, b->talking = true, b->sameSpot = 0;
            return press(b, FR_A, 4, 12, "A: Cut");
        }
    if (s.surfing && m.behavior[ny * w + nx] == FR_WATERFALL && d == 1) { /* up a waterfall: facing it (by the game's facing: a step
                                       onto it only washes you back), A, YES to Waterfall */
        snprintf(b->action, sizeof b->action, "Waterfall");
        if (frFacing(fr) != d) return press(b, KEY[d], 6, 6, DIR[d]);
        b->facing = -1, b->talking = true, b->sameSpot = 0;
        return press(b, FR_A, 4, 12, "A: Waterfall");
    }
    if (!s.surfing && m.water[ny * w + nx] && !m.water[s.y * w + s.x]) { /* onto the water: face it, A, YES to Surf */
        snprintf(b->action, sizeof b->action, "Surf");
        if (b->facing != d) {
            b->facing = d;
            return press(b, KEY[d], 6, 6, DIR[d]);
        }
        b->facing = -1, b->talking = true, b->sameSpot = 0;
        return press(b, FR_A, 4, 12, "A: Surf");
    }
    if (b->sameSpot >= 4) { /* something invisible to the grid is in the way, or a door that's really a wall */
        avoid(b, nx, ny);
        b->sameSpot = 0;
    }
    b->lastDir = d;
    b->facing = -1;
    /* A step's 16 frames walking; surfing goes twice as fast, so held as long it went two, past a turn in the way (run 4
       surfed past the corner at Vermilion's pond onto the Fan Club's back step, ground a surfer can sit on but no way on) */
    return press(b, KEY[d], s.surfing ? 8 : 16, 0, DIR[d]);
}

uint32_t botStep(Bot *b, FR *fr) {
    if (b->hold > 0) return b->hold--, b->keys;
    if (b->rest > 0) return b->rest--, 0;
    planned = 0;
    decide(b, fr);
    /* A loop watchdog by goals, whatever's behind it: a team job (out of the PC, to the front) taken up again 4 times in 10
       game minutes, and every job that goes to the PC or sorts the team rests half an hour (run 4 walked up to its PC, read
       its first line and went round again, for hours; a watch on the PC's menus never saw it). Taken up again: planned on
       the field after its menus or A at the PC (pcRound). Not each new goal: one trip to the PC is the walk, a word, its
       first menu, its second, the boxes, each a goal of its own, and counting those tripped it at the boxes of every trip
       (run 4 never got Spearow out for Farfetch'd, run 2 never Fearow); nor a battle or a door on the way. */
    if (planned == 2 && (strstr(b->goal, "out of the PC") || strstr(b->goal, "first in the party"))) {
        uint32_t h = 2166136261u;
        for (const char *c = b->goal; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
        int same = 0;
        for (int i = 0; i < 8; i++) same += b->loopHash[i] == h && frFrames(fr) - b->loopAt[i] < 10 * 3600;
        b->loopHash[b->loopIx % 8] = h, b->loopAt[b->loopIx++ % 8] = frFrames(fr);
        if (same >= 3 && frFrames(fr) >= b->pcBlockUntil) {
            b->pcBlockUntil = b->quietUntil = b->teachRetry = frFrames(fr) + 30 * 3600, b->pcLoops++;
            b->raiseUntil = 0, b->getNational = b->getWas = 0;
            snprintf(b->goal, sizeof b->goal, "A loop at the PC: its jobs rest half an hour");
        }
    }
    if (b->hold > 0) return b->blank = 0, b->hold--, b->keys;
    if (b->rest > 0) return b->blank = 0, b->rest--, 0;
    /* Nothing decided for 10 seconds, a game going: a screen it doesn't know (a save made with the field's party screen
       open, resumed after a restart, left run 1 waiting half an hour). Back out of it. */
    if (++b->blank > 600) {
        FRState s;
        frState(fr, &s);
        b->blank = 0;
        if (s.partyCount > 0) return snprintf(b->goal, sizeof b->goal, "Back out of a screen it doesn't know"), b->keys = FR_B, b->hold = 3, FR_B;
    }
    return 0;
}
