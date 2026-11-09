// stats.c: see stats.h. Every frame: the frame goes to the map and the bot's activity, a battle is followed as it
// plays (each battler's HP, who's out, whose move it is), and the bot's stalls are noted. Every 16 frames the rest is
// read as one snapshot (the game's counters, money, the Pokédex, the bag, badges and story marks), which counts once
// three reads in a row agree (a read can catch the save blocks mid-move), dated from the first of them. Each change
// from the last snapshot that counted is something that happened: a catch, a purchase, a badge. The party is read
// then too, each Pokémon known by its personality and OT ID.
#include "stats.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <zlib.h>

enum { STATS_MAGIC = 0x54415453 /* "STAT" */, EVERY = 16, HOLD = 3, RECENT = 600 /* frames: "just now" */ };

typedef struct { /* what's read every EVERY frames, compared as a whole */
    uint32_t counters[STATS_COUNTERS];
    uint32_t money;
    uint8_t owned[49], seen[49];
    uint16_t bag[400];
    uint8_t badges, hms, eliteFour;
    bool champion;
    uint64_t story[2]; /* story steps whose mark is set (up to 128: storyCount) */
} Snapshot;

typedef struct { /* a battle as it plays */
    bool on, trainer, doubles, once, safari;
    int trainerId, fight, shiny; /* fight: its fights[] entry, -1 if none; shiny: its shinies[] entry, -1 */
    char foe[48];
    int wildSpecies, wildLevel, wildNational, habitat, map, outcome;
    StatsWhen at;
    long frames;          /* into it */
    uint32_t moneyAtStart;
    int slot[4], hp[4];   /* each battler's party slot and HP at the last look */
    unsigned out;         /* our party slots that have gone out */
    uint32_t outId[6][2]; /* ...who went out from each (personality, OT ID) */
    int order[6], outCount;
    float low;            /* the party's lowest HP over its max */
    int lowSpecies, lowLevel, fainted;
    int foeSpecies, foeLevel; /* theirs that last hit */
    int throws, lastBall, safariBalls; /* safariBalls: left at the last look */
    bool failing;
} Battle;

struct StatsWork {
    bool primed, fresh; /* fresh: it saw the game start, so any Pokémon that turns up is new */
    bool resumed;       /* picked up from its file: the first snapshot is where it left off */
    bool partySeen;     /* the party's been read once (before that, a game seen mid-way: who's there was there before) */
    Snapshot now, pending;
    int held;
    StatsWhen pendingAt;
    bool pendingInBattle; /* a battle was on as the pending snapshot was first read */
    long frame;
    int map, mapIndex, x, y, nextMap;
    Battle battle, last; /* last: the one that ended last */
    long lastEnded, evolvedAt;
    int stuck;           /* the bot's stuck count, -1 till first seen */
    long progressAt, movedAt;
    bool expKnown[STATS_MONS];
    uint32_t lastExp[STATS_MONS];
    bool scanPC;
    uint8_t moves[355 / 8 + 1]; /* moves someone in the party knows */
    double fpsAt;
    uint64_t fpsFrames;
    bool resolved;      /* the ids below, looked up once */
    int storyCount, storyItem[128], storyMove[128], hm[7], safariEntrance, prizeRoom, tradeRoom;
    uint32_t safariBalls, player, itemInUse; /* itemInUse: gSpecialVar_ItemId, the item last used (a rod, for a bite) */
    int rods[3];
    int wantedMap, wantedHow, wantedOwned, wanted[24], wantedOdds[24], wantedCount; /* hunting: species wanted there */
    long wantedPlan, planAt; /* the plan (Bot.dexAt) the wanted ones were worked out from, and the one last copied */
    uint32_t unpaired, unpairedAt; /* money spent on nothing that came, and when: what comes just after was bought with it */
    int unpairedItem;
    bool trading, justTraded;  /* a link trade on (statsTradeBegin to statsTradeEnd), or ended just now */
    StatsTrade trade;          /* ...it */
    uint32_t borrowed[6][2];   /* ...who came that wasn't its own (personality, OT ID) */
    int borrowedCount;
    uint16_t ownedAtTrade;
    uint64_t framesAtTrade;
    StatsGame *savedGame;      /* the record and this as the trade began, for a failure (kept for the next) */
    struct StatsWork *savedWork;
};

static const char *BADGES[8] = {"Boulder Badge", "Cascade Badge", "Thunder Badge", "Rainbow Badge", "Soul Badge", "Marsh Badge", "Volcano Badge", "Earth Badge"};
static const char *HMS[7] = {"HM01 Cut", "HM02 Fly", "HM03 Surf", "HM04 Strength", "HM05 Flash", "HM06 Rock Smash", "HM07 Waterfall"};
static const char *ELITE_FOUR[4] = {"Lorelei", "Bruno", "Agatha", "Lance"};

static double clockNow(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static StatsWhen when(StatsGame *g, FR *fr) {
    uint32_t play = frPlaySeconds(fr);
    return (StatsWhen){play ? play : g->play, (int64_t)time(NULL), g->frames};
}

int statsMilestoneKey(int kind, int n) {
    switch (kind) {
    case MILESTONE_BADGE: return n >= 1 && n <= 8 ? n - 1 : -1;
    case MILESTONE_STORY: return n >= 0 && n < 64 ? 8 + n : -1;
    case MILESTONE_HM: return n >= 1 && n <= 7 ? 72 + n - 1 : -1;
    case MILESTONE_ELITE_FOUR: return n >= 1 && n <= 4 ? 79 + n - 1 : -1;
    case MILESTONE_CHAMPION: return 83;
    case MILESTONE_HALL_OF_FAME: return 84;
    }
    return -1;
}

static bool hasMilestone(const StatsGame *g, int kind, int n) {
    for (int i = 0; i < g->milestoneCount; i++)
        if (g->milestones[i].kind == kind && g->milestones[i].n == n) return true;
    return false;
}

static void milestone(StatsGame *g, int kind, int n, const char *name, StatsWhen at) {
    if (hasMilestone(g, kind, n) || g->milestoneCount == STATS_MILESTONES) return;
    StatsMilestone *m = &g->milestones[g->milestoneCount++];
    m->kind = kind, m->n = n, m->at = at;
    snprintf(m->name, sizeof m->name, "%s", name);
}

static void toMon(const FRMonData *d, StatsMon *m) {
    memset(m, 0, sizeof *m);
    m->personality = d->personality, m->otId = d->otId;
    m->species = d->speciesId, m->level = d->level, m->hp = d->hp, m->maxHp = d->maxHp, m->item = d->item;
    for (int k = 0; k < 4; k++) m->moves[k] = d->moves[k];
    snprintf(m->nickname, sizeof m->nickname, "%s", d->nickname);
}

static int readParty(FR *fr, StatsMon party[6]) {
    int n = 0;
    FRMonData d;
    for (int i = 0; i < 6; i++)
        if (frPartyData(fr, i, &d) && !d.egg) toMon(&d, &party[n++]);
    return n;
}

static bool borrowed(const StatsWork *w, uint32_t personality, uint32_t otId) {
    for (int i = 0; i < w->borrowedCount; i++)
        if (w->borrowed[i][0] == personality && w->borrowed[i][1] == otId) return true;
    return false;
}

static int monIndex(const StatsGame *g, uint32_t personality, uint32_t otId) {
    for (int i = 0; i < g->monCount; i++)
        if (g->mons[i].now.personality == personality && g->mons[i].now.otId == otId) return i;
    return -1;
}

/* Ours in a battler's party slot, by who's in that slot of the party now. */
static StatsMonRecord *partyMon(StatsGame *g, FR *fr, int slot) {
    FRMonData d;
    int i = slot >= 0 && slot < 6 && frPartyData(fr, slot, &d) ? monIndex(g, d.personality, d.otId) : -1;
    return i >= 0 ? &g->mons[i] : NULL;
}

static int mapEntry(StatsGame *g, int map) {
    for (int i = 0; i < g->mapCount; i++)
        if (g->maps[i].map == map) return i;
    if (g->mapCount == STATS_MAPS) return -1;
    g->maps[g->mapCount].map = map, g->maps[g->mapCount].frames = 0;
    return g->mapCount++;
}

/* A series kept on each change: full, every other point goes, so it spans the whole game at half the detail. */
#define APPEND(list, count, ...)                                                                                       \
    do {                                                                                                               \
        if ((count) == STATS_SERIES) {                                                                                 \
            for (int i_ = 0; i_ < STATS_SERIES / 2; i_++) (list)[i_] = (list)[2 * i_ + 1];                              \
            (count) = STATS_SERIES / 2;                                                                                \
        }                                                                                                              \
        (list)[(count)++] = (__typeof__((list)[0])){__VA_ARGS__};                                                       \
    } while (0)

/* The ids the story, the HMs and a few places go by, looked up once a game (by name, in the ROM). */
static void resolve(StatsWork *w, FR *fr) {
    if (w->resolved) return;
    w->resolved = true;
    w->storyCount = botStoryCount() < 128 ? botStoryCount() : 128;
    for (int k = 0; k < w->storyCount; k++) {
        int badge, var, value, flag;
        const char *move, *item;
        w->storyItem[k] = w->storyMove[k] = 0;
        if (!botStoryMark(k, &badge, &var, &value, &flag, &move, &item)) continue;
        if (item) w->storyItem[k] = frItemId(fr, item);
        for (int id = 1; move && id < 355 && !w->storyMove[k]; id++) {
            FRMove m;
            if (frMoveInfo(fr, id, &m) && !strcmp(m.name, move)) w->storyMove[k] = id;
        }
    }
    for (int h = 0; h < 7; h++) {
        char name[8];
        snprintf(name, sizeof name, "HM%02d", h + 1);
        w->hm[h] = frItemId(fr, name);
    }
    int g, n;
    w->safariEntrance = frFindMap(fr, "FuchsiaCity_SafariZone_Entrance", &g, &n) ? g << 8 | n : -1;
    w->prizeRoom = frFindMap(fr, "CeladonCity_GameCorner_PrizeRoom", &g, &n) ? g << 8 | n : -1;
    w->tradeRoom = frFindMap(fr, "TradeCenter", &g, &n) ? g << 8 | n : -1; /* a link-cable trade (fleet.c) */
    w->safariBalls = frSym(fr, "gNumSafariBalls");
    w->itemInUse = frSym(fr, "gSpecialVar_ItemId");
    static const char *RODS[3] = {"OLD ROD", "GOOD ROD", "SUPER ROD"};
    for (int k = 0; k < 3; k++) w->rods[k] = frItemId(fr, RODS[k]);
    w->player = frTrainerIdNumber(fr);
}

static bool knowsMove(const StatsWork *w, int move) { return move > 0 && move < 355 && w->moves[move / 8] >> move % 8 & 1; }

static void readSnapshot(StatsWork *w, FR *fr, Snapshot *s) {
    memset(s, 0, sizeof *s);
    for (int i = 0; i < STATS_COUNTERS; i++) s->counters[i] = frGameStat(fr, i);
    s->money = frMoney(fr);
    frDexFlags(fr, s->owned, s->seen);
    frBagCounts(fr, s->bag);
    for (int b = 0; b < 8; b++) s->badges |= frFlag(fr, 0x820 + b) << b; /* FLAG_BADGE01_GET on */
    for (int h = 0; h < 7; h++) s->hms |= (w->hm[h] > 0 && w->hm[h] < 400 && s->bag[w->hm[h]]) << h;
    for (int e = 0; e < 4; e++) s->eliteFour |= frFlag(fr, 0x4B8 + e) << e; /* each of the Elite Four beaten (a loss clears them) */
    s->champion = frFlag(fr, 0x82C); /* FLAG_SYS_GAME_CLEAR */
    for (int k = 0; k < w->storyCount; k++) {
        int badge, var, value, flag;
        const char *move, *item;
        botStoryMark(k, &badge, &var, &value, &flag, &move, &item);
        bool done = badge ? s->badges >> (badge - 1) & 1 : var ? frVar(fr, var) >= value : flag ? frFlag(fr, flag) : move ? knowsMove(w, w->storyMove[k])
                  : w->storyItem[k] > 0 && w->storyItem[k] < 400 && s->bag[w->storyItem[k]];
        s->story[k / 64] |= (uint64_t)done << k % 64;
    }
}

static void used(StatsGame *g, int item, int n, bool battle) {
    int i = 0;
    while (i < g->usedCount && g->used[i].item != item) i++;
    if (i == g->usedCount) {
        if (i == STATS_USED) return;
        g->used[g->usedCount++] = (__typeof__(g->used[0])){item, 0, 0};
    }
    if (battle) g->used[i].battle += n;
    else g->used[i].field += n;
}

static void bought(StatsGame *g, int item, int count, int64_t spent) { /* (a negative count and spend take one back) */
    int i = 0;
    while (i < g->boughtCount && g->bought[i].item != item) i++;
    if (i == g->boughtCount) {
        if (i == STATS_BOUGHT) return;
        g->bought[g->boughtCount++] = (__typeof__(g->bought[0])){item, 0, 0};
    }
    g->bought[i].count += count, g->bought[i].spent += spent;
    if (!g->bought[i].count && !g->bought[i].spent) g->bought[i] = g->bought[--g->boughtCount];
}

/* The battle on, or the one that ended just now. */
static Battle *recentBattle(StatsWork *w) { return w->battle.on ? &w->battle : w->last.at.real && w->frame - w->lastEnded < RECENT ? &w->last : NULL; }

/* How a Pokémon came, that the battle didn't bring: by its own data. */
static int howCame(StatsWork *w, int national, int otId, int metLevel) {
    if (w->frame - w->evolvedAt < RECENT) return GOT_EVOLVED;
    if ((uint32_t)otId != w->player || w->map == w->tradeRoom) return GOT_TRADE; /* (its own, traded back evolved) */
    if (metLevel == 0) return GOT_BRED;
    if (national == 138 || national == 140 || national == 142) return GOT_FOSSIL; /* Omanyte, Kabuto, Aerodactyl */
    if (w->map == w->prizeRoom) return GOT_PRIZE;
    return GOT_GIFT;
}

static int wildOdds(FR *fr, int map, int habitat, int species) {
    FRWild wild[16];
    int n = habitat <= FR_SUPER_ROD ? frWild(fr, map >> 8, map & 255, habitat, wild, 16) : 0;
    for (int i = 0; i < n; i++)
        if (wild[i].species == species) return wild[i].percent;
    return 0;
}

/* A species owned for the first time this game. */
static void firstOwned(StatsGame *g, StatsWork *w, FR *fr, int national, StatsWhen at) {
    StatsSpecies *sp = &g->species[national];
    if (sp->caught.real) return;
    sp->caught = at, sp->caughtMap = w->map;
    Battle *b = recentBattle(w);
    if (b && !b->trainer && b->wildNational == national && w->frame - w->evolvedAt >= RECENT) {
        sp->how = b->once ? GOT_STATIC : GOT_WILD;
        sp->level = b->wildLevel, sp->ball = b->safari ? 5 : b->lastBall, sp->throws = b->throws, sp->habitat = b->habitat;
        sp->odds = b->once ? 0 : wildOdds(fr, b->map, b->habitat, b->wildSpecies);
        sp->encountersToCatch = sp->encounters, sp->caughtMap = b->map;
        return;
    }
    for (int i = g->monCount - 1; i >= 0; i--) /* the newest of it */
        if (frNational(fr, g->mons[i].now.species) == national) {
            const StatsMonRecord *m = &g->mons[i];
            bool evolved = false; /* into it: by a level, a stone, or a trade (its own, traded back) */
            for (int e = 0; e < m->evolutionCount; e++) evolved |= frNational(fr, m->evolutions[e].to) == national;
            sp->how = evolved ? GOT_EVOLVED : m->before ? howCame(w, national, m->now.otId, m->metLevel) : m->how;
            sp->level = m->now.level, sp->ball = m->ball;
            return;
        }
    if (w->trading) { /* one it borrowed (or what that evolved into here): the trade registered it */
        sp->how = GOT_TRADE, sp->level = w->trade.got.level;
        return;
    }
    sp->how = w->frame - w->evolvedAt < RECENT ? GOT_EVOLVED : w->map == w->tradeRoom ? GOT_TRADE : GOT_GIFT;
    w->scanPC = true; /* it may have gone straight to the PC */
}

static void snapTeam(StatsGame *g, FR *fr, StatsTeam *t, StatsWhen at) {
    t->at = at;
    t->count = readParty(fr, t->party);
}

static void champion(StatsGame *g, StatsWork *w, FR *fr, StatsWhen at) {
    milestone(g, MILESTONE_CHAMPION, 1, "Champion", at);
    if (g->end != STATS_PLAYING) return;
    g->end = STATS_CHAMPION, g->endedAt = at.real;
    g->hallOfFameCount = g->endTeamCount = readParty(fr, g->hallOfFame);
    memcpy(g->endTeam, g->hallOfFame, sizeof g->endTeam);
    g->endMap = w->map, g->endX = w->x, g->endY = w->y, g->endBadges = g->badges, g->endOwned = g->owned, g->endSeen = g->seen;
}

/* What changed between two snapshots that counted. */
static void commit(StatsGame *g, StatsWork *w, FR *fr, const Snapshot *a, const Snapshot *s, StatsWhen at) {
    if (s->counters[10] > a->counters[10]) milestone(g, MILESTONE_HALL_OF_FAME, 1, "Hall of Fame", at);
    memcpy(g->counters, s->counters, sizeof g->counters);
    /* The bag and money together: what came in as money went out was bought; what came in otherwise, found; what went,
       thrown (a ball, in a battle) or used. */
    int64_t spent = (int64_t)a->money - s->money, gainedWorth = 0;
    bool battle = w->pendingInBattle;
    int gained[16], gainedCount = 0;
    for (int item = 1; item < 400; item++) {
        int d = s->bag[item] - a->bag[item];
        if (d > 0 && gainedCount < 16) gained[gainedCount++] = item, gainedWorth += (int64_t)frItemPrice(fr, item) * d;
        if (d >= 0) continue;
        if (item <= 12 && battle) {
            g->thrown[item] -= d;
            Battle *b = recentBattle(w);
            if (b) b->throws -= d, b->lastBall = item;
        } else if (frItemPocket(fr, item) != 2 && !(item >= w->hm[0] && item <= w->hm[6])) used(g, item, -d, battle);
    }
    bool lost = w->last.outcome == 2 && w->frame - w->lastEnded < RECENT; /* a blackout's money goes to the winner */
    /* The game hands over what was bought a moment before it takes the money (or after): the two pair up when they're on
       the same map within a few seconds. */
    if (spent > 0 && !battle && !lost && !gainedCount) {
        while (spent > 0 && g->foundCount && g->found[g->foundCount - 1].map == w->map && at.play - g->found[g->foundCount - 1].play <= 5) {
            __typeof__(g->found[0]) *x = &g->found[g->foundCount - 1];
            int64_t worth = (int64_t)frItemPrice(fr, x->item) * x->count;
            if (!worth) break; /* (free: a gift) */
            bought(g, x->item, x->count, worth < spent ? worth : spent);
            spent -= worth < spent ? worth : spent, g->foundCount--;
        }
        if (spent > 0) {
            w->unpairedItem = w->map == w->safariEntrance ? SPENT_SAFARI : SPENT_OTHER, w->unpaired = (uint32_t)spent, w->unpairedAt = at.play;
            bought(g, w->unpairedItem, 1, spent);
        }
    } else if (spent > 0 && !battle && !lost)
        for (int i = 0; i < gainedCount; i++) { /* a share of what went out, by price */
            int item = gained[i], d = s->bag[item] - a->bag[item];
            int64_t worth = (int64_t)frItemPrice(fr, item) * d;
            bought(g, item, d, gainedWorth ? spent * worth / gainedWorth : spent / gainedCount);
        }
    else
        for (int i = 0; i < gainedCount; i++) {
            int item = gained[i], d = s->bag[item] - a->bag[item];
            int64_t worth = (int64_t)frItemPrice(fr, item) * d;
            if (w->unpaired && worth && at.play - w->unpairedAt <= 5) { /* paid for just before */
                uint32_t paid = worth < w->unpaired ? (uint32_t)worth : w->unpaired;
                bought(g, w->unpairedItem, paid == w->unpaired ? -1 : 0, -(int64_t)paid), bought(g, item, d, paid);
                w->unpaired -= paid;
                continue;
            }
            if (g->foundCount < STATS_FOUND) g->found[g->foundCount++] = (__typeof__(g->found[0])){item, w->map, d, at.play};
        }
    if (s->money != a->money || !g->walletCount) APPEND(g->wallet, g->walletCount, at.play, s->money);
    g->money = s->money;
    /* The Pokédex */
    bool dexChanged = false;
    for (int n = 1; n <= 386; n++) {
        int byte = (n - 1) / 8, bit = (n - 1) % 8;
        if ((s->seen[byte] >> bit & 1) && !(a->seen[byte] >> bit & 1) && !g->species[n].seen.real)
            g->species[n].seen = at, g->species[n].seenMap = w->map, dexChanged = true;
        if ((s->owned[byte] >> bit & 1) && !(a->owned[byte] >> bit & 1)) firstOwned(g, w, fr, n, at), dexChanged = true;
    }
    g->owned = g->seen = 0;
    for (int i = 0; i < 49; i++) g->owned += __builtin_popcount(s->owned[i]), g->seen += __builtin_popcount(s->seen[i] | s->owned[i]);
    if (dexChanged || !g->dexCount) APPEND(g->dex, g->dexCount, at.play, g->owned, g->seen);
    /* Badges, HMs, the League, the story */
    g->badges = __builtin_popcount(s->badges);
    for (int b = 0; b < 8; b++)
        if ((s->badges & ~a->badges) >> b & 1 && !hasMilestone(g, MILESTONE_BADGE, b + 1)) {
            milestone(g, MILESTONE_BADGE, b + 1, BADGES[b], at);
            snapTeam(g, fr, &g->badgeTeams[b], at);
        }
    for (int h = 0; h < 7; h++)
        if ((s->hms & ~a->hms) >> h & 1) milestone(g, MILESTONE_HM, h + 1, HMS[h], at);
    for (int e = 0; e < 4; e++)
        if ((s->eliteFour & ~a->eliteFour) >> e & 1) milestone(g, MILESTONE_ELITE_FOUR, e + 1, ELITE_FOUR[e], at);
    for (int k = 0; k < w->storyCount; k++)
        if ((s->story[k / 64] & ~a->story[k / 64]) >> k % 64 & 1) milestone(g, MILESTONE_STORY, k, botStoryName(k), at);
    if (s->champion && !a->champion) champion(g, w, fr, at);
}

/* The party: each Pokémon's record, new ones, evolutions, EXP. */
static void readMons(StatsGame *g, StatsWork *w, FR *fr, FRMonData *list, int n, StatsWhen at) {
    for (int k = 0; k < n; k++) {
        FRMonData *d = &list[k];
        if (d->egg) continue;
        int i = monIndex(g, d->personality, d->otId);
        if (i < 0 && w->trading) { /* not its own, in a trade: on loan, only the trade's */
            if (!borrowed(w, d->personality, d->otId) && w->borrowedCount < 6) {
                w->borrowed[w->borrowedCount][0] = d->personality, w->borrowed[w->borrowedCount++][1] = d->otId;
                if (!w->trade.got.species) toMon(d, &w->trade.got);
            }
            continue;
        }
        if (i < 0) {
            if (g->monCount == STATS_MONS) continue;
            i = g->monCount++;
            StatsMonRecord *m = &g->mons[i];
            memset(m, 0, sizeof *m);
            toMon(d, &m->now);
            m->metLocation = d->metLocation, m->metLevel = d->metLevel, m->ball = d->ball;
            int national = frNational(fr, d->speciesId);
            m->before = !w->fresh && !w->partySeen;
            if (!m->before) {
                m->caught = at, m->caughtMap = w->map;
                Battle *b = recentBattle(w);
                if (w->justTraded && borrowed(w, d->personality, d->otId)) m->how = GOT_TRADE; /* came in a trade and stayed */
                else if (b && !b->trainer && b->outcome != 1 && b->wildSpecies == d->speciesId && d->metLevel == b->wildLevel) {
                    m->how = b->once ? GOT_STATIC : GOT_WILD, m->throws = b->throws, m->caughtMap = b->map;
                    m->encounters = g->species[national].encounters;
                } else m->how = howCame(w, national, d->otId, d->metLevel);
            }
            w->expKnown[i] = false;
        }
        StatsMonRecord *m = &g->mons[i];
        if (d->speciesId != m->now.species && m->evolutionCount < 2) {
            __typeof__(m->evolutions[0]) *e = &m->evolutions[m->evolutionCount++];
            e->from = m->now.species, e->to = d->speciesId, e->level = d->level ? d->level : m->now.level, e->at = at;
        }
        toMon(d, &m->now);
        if (w->expKnown[i] && d->exp > w->lastExp[i]) m->exp += d->exp - w->lastExp[i];
        w->expKnown[i] = true, w->lastExp[i] = d->exp;
    }
}

static void readPartyMons(StatsGame *g, StatsWork *w, FR *fr, StatsWhen at) {
    FRMonData party[6];
    int n = 0;
    for (int i = 0; i < 6; i++) n += frPartyData(fr, i, &party[n]);
    readMons(g, w, fr, party, n, at);
    memset(w->moves, 0, sizeof w->moves);
    g->partyCount = 0;
    for (int i = 0; i < n; i++) {
        if (borrowed(w, party[i].personality, party[i].otId)) continue; /* on loan: not its own */
        for (int k = 0; k < 4; k++)
            if (party[i].moves[k] > 0 && party[i].moves[k] < 355) w->moves[party[i].moves[k] / 8] |= 1 << party[i].moves[k] % 8;
        if (!party[i].egg) toMon(&party[i], &g->party[g->partyCount++]);
    }
    if (w->scanPC || !w->partySeen) {
        static _Thread_local FRMonData stored[420];
        int count = frStoredData(fr, stored, 420);
        readMons(g, w, fr, stored, count, at);
        w->scanPC = false;
    }
    w->partySeen = true;
}

static bool planned(const DexPlan *p) {
    int total = 0;
    for (int a = 0; a < DEX_ACTIONS; a++) total += p->counts[a];
    return total > 0;
}

/* Hunting: the frames go to each species the Pokédex plan wants where the bot's hunting and how (on its way there too),
   with its odds there. The plan covers Kanto's 151; past them (and before there's a plan), any not caught yet. */
static void hunt(StatsGame *g, StatsWork *w, FR *fr, const Bot *bot, int frames) {
    int map = bot->huntMap >= 0 ? bot->huntMap : w->map, how = bot->huntHow;
    if (map != w->wantedMap || how != w->wantedHow || g->owned != w->wantedOwned || bot->dexAt != w->wantedPlan) {
        w->wantedMap = map, w->wantedHow = how, w->wantedOwned = g->owned, w->wantedPlan = bot->dexAt, w->wantedCount = 0;
        FRWild wild[32];
        int n = dexWildAt(fr, map, how, wild, 32); /* (national numbers: the table's) */
        bool plan = planned(&bot->dex);
        for (int i = 0; i < n; i++) {
            int national = wild[i].species, k = 0;
            if (national <= 0 || national > 386) continue;
            bool wanted = plan && national <= DEX_KANTO ? dexWanted(&bot->dex, national) : !(w->now.owned[(national - 1) / 8] >> (national - 1) % 8 & 1);
            while (k < w->wantedCount && w->wanted[k] != national) k++;
            if (!wanted || k == 24) continue;
            if (k == w->wantedCount) w->wanted[w->wantedCount++] = national, w->wantedOdds[k] = 0;
            w->wantedOdds[k] += wild[i].percent; /* (one species at two levels is two slots) */
        }
    }
    for (int k = 0; k < w->wantedCount; k++) {
        StatsSpecies *sp = &g->species[w->wanted[k]];
        sp->huntFrames += frames, sp->huntMap = map, sp->huntHow = how, sp->huntOdds = w->wantedOdds[k] < 100 ? w->wantedOdds[k] : 100;
    }
}

/* The Pokédex plan, each time the bot redoes it (Bot.dex, every couple of seconds): each species' entry, the deferred
   list, and which on it could be met already (passed up by the post-game rule; before the Pokédex, the list is everything). */
static void plan(StatsGame *g, StatsWork *w, FR *fr, const Bot *bot, StatsWhen at) {
    if (bot->dexAt == w->planAt) return;
    w->planAt = bot->dexAt;
    const DexPlan *p = &bot->dex;
    if (!planned(p)) return;
    memcpy(g->planCounts, p->counts, sizeof g->planCounts);
    g->planAt = at;
    bool unpassed = false;
    for (int n = 1; n <= DEX_KANTO; n++) {
        const DexEntry *e = &p->e[n];
        if (e->action == DEX_OWNED) continue;
        g->plan[n] = *e;
        if (e->action != DEX_LATER) continue;
        g->planLater[n] = *e;
        unpassed |= !g->species[n].passedUp.real;
    }
    if (!unpassed) return;
    const DexTable *t = dexTable(fr);
    uint32_t needs[32];
    bool open[32];
    int known = 0;
    for (int i = 0; i < t->count; i++) {
        const DexSource *s = &t->sources[i];
        if (!dexWild(s->how) || s->species <= 0 || s->species > DEX_KANTO || p->e[s->species].action != DEX_LATER || g->species[s->species].passedUp.real) continue;
        int k = 0;
        while (k < known && needs[k] != s->need) k++;
        if (k == known && known < 32) needs[known] = s->need, open[known++] = dexOpen(fr, s->need);
        if (k < known && open[k]) g->species[s->species].passedUp = at;
    }
}

/* The lessons the bot plays with (botRecall's, from the file; a blackout makes it stricter, for the next game). */
static void lessons(StatsGame *g, const Bot *bot) {
    if (bot->blackedOut) return;
    g->starterRun = bot->run, g->healAt = bot->healAt, g->runAt = bot->runAt;
    g->lostToCount = bot->lostCount < 8 ? bot->lostCount : 8;
    memcpy(g->lostTo, bot->lostTo, sizeof g->lostTo);
}

static void sample(StatsGame *g, StatsWork *w, FR *fr, const Bot *bot) {
    uint32_t play = frPlaySeconds(fr);
    if (play) g->play = play;
    if (w->map >= 0) g->map = w->map, g->x = w->x, g->y = w->y;
    StatsWhen at = when(g, fr);
    readPartyMons(g, w, fr, at);
    Snapshot s;
    readSnapshot(w, fr, &s);
    if (memcmp(&s, &w->pending, sizeof s)) w->pending = s, w->held = 1, w->pendingAt = at, w->pendingInBattle = w->battle.on;
    else if (w->held < HOLD && ++w->held == HOLD) {
        if (!w->primed) { /* the first: what's there was there before */
            w->primed = true;
            Snapshot none = s;
            if (w->fresh && !w->resumed) memset(none.owned, 0, sizeof none.owned), memset(none.seen, 0, sizeof none.seen);
            commit(g, w, fr, &none, &s, w->pendingAt);
        } else if (memcmp(&s, &w->now, sizeof s)) commit(g, w, fr, &w->now, &s, w->pendingAt);
        w->now = s;
    }
    if (bot->activity == BOT_HUNT && w->map >= 0) hunt(g, w, fr, bot, EVERY);
    plan(g, w, fr, bot, at);
    lessons(g, bot);
}

/* Battles */

static void battleStart(StatsGame *g, StatsWork *w, FR *fr) {
    Battle *b = &w->battle;
    memset(b, 0, sizeof *b);
    b->on = true, b->fight = b->shiny = -1, b->lowSpecies = -1, b->low = 2;
    for (int k = 0; k < 4; k++) b->slot[k] = b->hp[k] = -1;
    FRBattle bt;
    frBattle(fr, &bt);
    b->trainer = bt.trainer, b->doubles = bt.doubles, b->once = bt.once, b->safari = bt.safari;
    b->at = when(g, fr), b->map = w->map, b->moneyAtStart = frMoney(fr);
    if (b->safari && w->safariBalls) b->safariBalls = frRead(fr, w->safariBalls, 1);
    if (b->doubles) g->doubles++;
    if (b->trainer) {
        char name[32];
        b->trainerId = frOpponent(fr);
        frTrainerName(fr, b->trainerId, name);
        snprintf(b->foe, sizeof b->foe, "%s", name);
        int kind = !strncmp(name, "LEADER ", 7) ? FIGHT_GYM : !strncmp(name, "RIVAL ", 6) ? FIGHT_RIVAL : !strncmp(name, "ELITE FOUR ", 11) ? FIGHT_ELITE_FOUR
                 : !strncmp(name, "CHAMPION ", 9) ? FIGHT_CHAMPION : -1;
        uint32_t *count[4] = {&g->gym, &g->rival, &g->eliteFour, &g->champion};
        if (kind >= 0) ++*count[kind];
        if (kind >= 0 && g->fightCount < STATS_FIGHTS) {
            StatsFight *fight = &g->fights[b->fight = g->fightCount++];
            memset(fight, 0, sizeof *fight);
            fight->trainer = b->trainerId, fight->kind = kind, fight->at = b->at;
            snprintf(fight->name, sizeof fight->name, "%s", name);
        }
        return;
    }
    FRMonData d;
    if (!frEnemyData(fr, 0, &d)) return;
    b->wildSpecies = d.speciesId, b->wildLevel = d.level, b->wildNational = frNational(fr, d.speciesId);
    b->foeSpecies = d.speciesId, b->foeLevel = d.level;
    char name[13];
    frSpeciesName(fr, d.speciesId, name);
    snprintf(b->foe, sizeof b->foe, "wild %s", name);
    FRState s;
    frState(fr, &s);
    int tile = frEncounterType(fr, s.mapGroup, s.mapNum, s.x, s.y);
    b->habitat = s.surfing || tile == 2 ? FR_WATER : tile == 1 ? FR_LAND : wildOdds(fr, b->map, FR_FISHING, d.speciesId) ? FR_FISHING : FR_ROCK_SMASH;
    int item = w->itemInUse ? (int)frRead(fr, w->itemInUse, 2) : 0; /* a bite: the rod it came on (each has its own odds) */
    for (int k = 0; k < 3 && b->habitat == FR_FISHING; k++)
        if (item == w->rods[k]) b->habitat = FR_OLD_ROD + k;
    if (b->wildNational > 0 && b->wildNational <= 386) g->species[b->wildNational].encounters++;
    int t = 0;
    while (t < g->tallyCount && !(g->tally[t].map == b->map && g->tally[t].species == b->wildNational)) t++;
    if (t == g->tallyCount && t < STATS_TALLY) g->tally[g->tallyCount++] = (__typeof__(g->tally[0])){b->map, b->wildNational, 0};
    if (t < g->tallyCount) g->tally[t].count++;
    /* A wild one carries the player's ID; anything else is the data not yet set (a battle read as it resumes from a save
       counted five "shinies" at the fleet's restarts) */
    if (d.otId == w->player && frShiny(d.personality, d.otId) && g->shinyCount < STATS_SHINIES)
        g->shinies[b->shiny = g->shinyCount++] = (__typeof__(g->shinies[0])){b->wildNational, b->map, b->at, false};
}

/* Safari Balls aren't in the bag: counted as they go (a catch is noted before its battle ends). */
static void safariThrows(StatsGame *g, StatsWork *w, FR *fr, Battle *b) {
    if (!b->safari || !w->safariBalls) return;
    int left = (int)frRead(fr, w->safariBalls, 1);
    if (left < b->safariBalls) g->thrown[5] += b->safariBalls - left, b->throws += b->safariBalls - left, b->lastBall = 5;
    b->safariBalls = left;
}

static void battleEnd(StatsGame *g, StatsWork *w, FR *fr, bool whiteout) {
    Battle *b = &w->battle;
    b->on = false;
    b->outcome = whiteout ? 2 : frBattleOutcome(fr);
    g->wins += b->outcome == 1, g->losses += b->outcome == 2, g->escapes += b->outcome == 4, g->caught += b->outcome == 7;
    safariThrows(g, w, fr, b);
    if (b->outcome == 7 && b->lastBall > 0 && b->lastBall <= 12) g->caughtWith[b->lastBall]++;
    if (b->outcome == 7) w->scanPC = true; /* a full party sends it to the PC */
    if (b->shiny >= 0 && b->outcome == 7) g->shinies[b->shiny].caught = true;
    for (int i = 0; i < 6; i++)
        if (b->out >> i & 1) {
            int m = monIndex(g, b->outId[i][0], b->outId[i][1]);
            if (m >= 0) g->mons[m].battles++;
        }
    if (b->fight >= 0) {
        StatsFight *fight = &g->fights[b->fight];
        fight->result = b->outcome == 1 ? 1 : b->outcome == 2 ? 2 : 0;
        fight->turns = frBattleTurns(fr), fight->frames = (uint32_t)(g->frames - b->at.frame);
        for (int i = 0; i < b->outCount; i++) fight->sentOut[i] = b->order[i];
        if (fight->kind == FIGHT_CHAMPION && b->outcome == 1) champion(g, w, fr, when(g, fr));
    }
    if (b->trainer && b->outcome == 1) {
        uint32_t money = frMoney(fr);
        if (money > b->moneyAtStart) g->fromTrainers += money - b->moneyAtStart;
    }
    if (b->outcome == 1 && b->low <= 1) { /* a close call, if among the closest */
        StatsClose c = {b->low, b->fainted, b->trainer ? b->trainerId : 0, "", b->lowSpecies > 0 ? b->lowSpecies : b->foeSpecies,
                        b->lowSpecies > 0 ? b->lowLevel : b->foeLevel, b->map, b->at};
        snprintf(c.foe, sizeof c.foe, "%s", b->foe);
        int at = g->closeCount;
        while (at > 0 && g->close[at - 1].hp > c.hp) at--;
        if (at < STATS_CLOSE) {
            if (g->closeCount < STATS_CLOSE) g->closeCount++;
            memmove(&g->close[at + 1], &g->close[at], (g->closeCount - at - 1) * sizeof c);
            g->close[at] = c;
        }
    }
    w->last = *b, w->lastEnded = w->frame;
}

static void battleFrame(StatsGame *g, StatsWork *w, FR *fr, int screen) {
    Battle *b = &w->battle;
    if (!b->on && screen == FR_SCREEN_BATTLE) battleStart(g, w, fr);
    if (!b->on) return;
    if (screen == FR_SCREEN_FIELD || screen == FR_SCREEN_WHITEOUT) return battleEnd(g, w, fr, screen == FR_SCREEN_WHITEOUT);
    if (screen != FR_SCREEN_BATTLE) return; /* the bag or the party screen, over it */
    safariThrows(g, w, fr, b);
    bool counting = ++b->frames > 60; /* the first second is the battle setting up: its old numbers aren't hits */
    int attacker = frBattleAttacker(fr);
    for (int k = 0; k < (b->doubles ? 4 : 2); k++) {
        int slot = frBattlerSlot(fr, k), hp = frBattlerHp(fr, k);
        bool ours = k % 2 == 0;
        FRMonData d;
        if (counting && ours && slot >= 0 && slot < 6 && !(b->out >> slot & 1) && frPartyData(fr, slot, &d)) { /* gone out */
            b->out |= 1 << slot, b->outId[slot][0] = d.personality, b->outId[slot][1] = d.otId;
            if (b->outCount < 6) b->order[b->outCount++] = d.speciesId;
        }
        if (slot != b->slot[k] || !counting) { /* someone new out: their HP isn't a hit */
            b->slot[k] = slot, b->hp[k] = hp;
            continue;
        }
        int lost = b->hp[k] - hp;
        b->hp[k] = hp;
        if (lost <= 0) continue;
        if (ours) {
            StatsMonRecord *m = partyMon(g, fr, slot);
            if (m) m->damageTaken += lost, m->fainted += hp == 0;
            b->fainted += hp == 0;
            if (attacker % 2) b->foeSpecies = frBattlerSpecies(fr, attacker, &b->foeLevel);
        } else if (attacker % 2 == 0) {
            StatsMonRecord *m = partyMon(g, fr, frBattlerSlot(fr, attacker));
            if (m) m->damageDealt += lost, m->kos += hp == 0;
        }
    }
    if (counting && b->frames % 4 == 0) {
        int hp, max;
        frPartyHp(fr, &hp, &max);
        if (max && (float)hp / max < b->low) b->low = (float)hp / max, b->lowSpecies = frBattlerSpecies(fr, 1, &b->lowLevel);
    }
    bool failing = frRunFailed(fr);
    if (failing && !b->failing) g->escapeFails++;
    b->failing = failing;
}

/* The bot's stalls: when its stuck count goes up, what it said and the time since it last moved or got anywhere. */
static void stalls(StatsGame *g, StatsWork *w, FR *fr, const Bot *bot) {
    if (w->stuck >= 0 && bot->stuck > w->stuck) {
        long frames = frFrames(fr);
        bool noProgress = frames - w->progressAt > 10 * 3600;
        uint32_t lost = (uint32_t)(frames - (noProgress ? w->progressAt : w->movedAt));
        if (g->stallCount == STATS_STALLS) memmove(&g->stalls[0], &g->stalls[1], --g->stallCount * sizeof g->stalls[0]);
        __typeof__(g->stalls[0]) *s = &g->stalls[g->stallCount++];
        memset(s, 0, sizeof *s);
        s->at = when(g, fr), s->map = w->map, s->x = w->x, s->y = w->y, s->kind = noProgress, s->lost = lost;
        snprintf(s->why, sizeof s->why, "%s", bot->stuckWhy);
        g->stallTotal++, g->stallLost += lost;
        if (s->at.play > g->lastStall && s->at.play - g->lastStall > g->stallFree) g->stallFree = s->at.play - g->lastStall;
        g->lastStall = s->at.play;
    }
    w->stuck = bot->stuck, w->progressAt = bot->progressAt, w->movedAt = bot->movedAt;
}

void statsFrame(StatsRecorder *r, FR *fr, const Bot *bot) {
    StatsGame *g = &r->game;
    StatsWork *w = r->work;
    g->frames++, w->frame++;
    int x, y, map = frMapNow(fr, &x, &y), screen = frScreen(fr);
    if (map >= 0 && w->map >= 0 && map != w->map && map != w->nextMap) w->nextMap = map; /* a new map counts once it reads the same
                                                                                             twice: a frame can end as the save blocks move */
    else if (map >= 0) {
        if (map != w->map) w->map = map, w->mapIndex = mapEntry(g, map);
        w->nextMap = -1;
        w->x = x, w->y = y;
    }
    if (map >= 0 && w->mapIndex >= 0) g->maps[w->mapIndex].frames++;
    if (bot->activity >= 0 && bot->activity < STATS_ACTIVITIES) g->activity[bot->activity]++;
    if (screen == FR_SCREEN_EVOLVING) w->evolvedAt = w->frame;
    battleFrame(g, w, fr, screen);
    stalls(g, w, fr, bot);
    if (w->frame % EVERY == 0) sample(g, w, fr, bot);
    double t = clockNow();
    if (t - w->fpsAt >= 60) { /* each minute, how fast it went (a long pause starts over) */
        if (w->fpsAt && t - w->fpsAt < 90) {
            if (g->fpsCount == STATS_FPS) memmove(&g->fps[0], &g->fps[1], --g->fpsCount * sizeof g->fps[0]);
            g->fps[g->fpsCount++] = (__typeof__(g->fps[0])){g->play, (float)((g->frames - w->fpsFrames) / (t - w->fpsAt))};
        }
        w->fpsAt = t, w->fpsFrames = g->frames;
    }
}

static void startWork(StatsRecorder *r, FR *fr, bool fresh) {
    if (r->work) free(r->work->savedGame), free(r->work->savedWork);
    else r->work = malloc(sizeof *r->work);
    memset(r->work, 0, sizeof *r->work);
    r->work->fresh = fresh, r->work->stuck = -1, r->work->map = -1, r->work->mapIndex = -1, r->work->wantedMap = -1;
    r->work->wantedPlan = r->work->planAt = r->work->nextMap = -1;
    r->work->lastEnded = r->work->evolvedAt = -100000;
    resolve(r->work, fr);
}

void statsBegin(StatsRecorder *r, FR *fr, int id, int slot, int attempt, int game, int starter, uint32_t seed, bool fresh) {
    StatsGame *g = &r->game;
    memset(g, 0, sizeof *g);
    g->magic = STATS_MAGIC, g->version = STATS_VERSION, g->size = sizeof *g;
    g->id = id, g->slot = slot, g->attempt = attempt, g->game = game, g->starter = starter, g->seed = seed;
    g->startedAt = time(NULL);
    g->play = frPlaySeconds(fr);
    g->recordedSince = fresh ? 0 : g->play;
    g->lastStall = g->recordedSince;
    startWork(r, fr, fresh);
}

bool statsResume(StatsRecorder *r, FR *fr, const char *folder, int id) {
    if (!statsRead(folder, id, &r->game)) return false;
    startWork(r, fr, r->game.recordedSince == 0);
    r->work->resumed = r->work->partySeen = true; /* Pokémon it hasn't met came while it wasn't looking: new, not from before */
    return true;
}

void statsSettle(StatsRecorder *r, FR *fr) {
    StatsWork *w = r->work;
    Snapshot s;
    readSnapshot(w, fr, &s);
    if (w->primed && memcmp(&s, &w->now, sizeof s)) commit(&r->game, w, fr, &w->now, &s, when(&r->game, fr)), w->now = s;
}

void statsEnd(StatsRecorder *r, FR *fr, const Bot *bot, int end) {
    StatsGame *g = &r->game;
    StatsWork *w = r->work;
    if (g->end != STATS_PLAYING) return; /* (a Champion's stays one) */
    statsSettle(r, fr);
    StatsWhen at = when(g, fr);
    g->play = at.play, g->end = end, g->endedAt = at.real;
    g->endMap = w->map, g->endX = w->x, g->endY = w->y;
    g->endTeamCount = readParty(fr, g->endTeam);
    g->endBadges = g->badges, g->endOwned = g->owned, g->endSeen = g->seen;
    Battle *b = recentBattle(w);
    if (end == STATS_BLACKOUT && b) {
        g->endMap = b->map;
        g->endTrainer = b->trainer ? b->trainerId : 0;
        snprintf(g->endFoe, sizeof g->endFoe, "%s", b->foe);
        g->endFoeSpecies = b->foeSpecies, g->endFoeLevel = b->foeLevel;
    } else if (end == STATS_BLACKOUT)
        snprintf(g->endFoe, sizeof g->endFoe, "%s", bot->foe);
    if (end == STATS_BLACKOUT) {
        memcpy(g->endLost, bot->lostNow, sizeof g->endLost);
        snprintf(g->endLesson, sizeof g->endLesson, "%s", bot->lesson);
    }
}

void statsTradeBegin(StatsRecorder *r, FR *fr, int lend, int game, int slot) {
    StatsWork *w = r->work;
    if (!w->savedGame) w->savedGame = malloc(sizeof *w->savedGame), w->savedWork = malloc(sizeof *w->savedWork);
    *w->savedGame = r->game, *w->savedWork = *w;
    w->trading = true, w->borrowedCount = 0;
    memset(&w->trade, 0, sizeof w->trade);
    w->trade.at = when(&r->game, fr), w->trade.game = game, w->trade.slot = slot;
    FRMonData d;
    if (frPartyData(fr, lend, &d)) toMon(&d, &w->trade.lent);
    w->ownedAtTrade = r->game.owned, w->framesAtTrade = r->game.frames;
}

void statsTradeEnd(StatsRecorder *r, FR *fr, int result) {
    StatsGame *g = &r->game;
    StatsWork *w = r->work;
    if (!w->trading) return;
    StatsTrade t = w->trade;
    t.frames = (uint32_t)(g->frames - w->framesAtTrade);
    if (result != 1) { /* the game's back as it was when the trade began: so is its record */
        *g = *w->savedGame, *w = *w->savedWork; /* (not trading: that's from before) */
        if (!result) return;
        t.result = 2;
    } else {
        readPartyMons(g, w, fr, when(g, fr)); /* ours back (evolved?), theirs gone: then what the trade registered */
        statsSettle(r, fr);
        t.result = 1, t.dex = g->owned > w->ownedAtTrade ? g->owned - w->ownedAtTrade : 0;
        FRMonData d;
        for (int k = 0; k < 6 && !t.back; k++)
            if (frPartyData(fr, k, &d) && d.personality == t.lent.personality && d.otId == t.lent.otId) t.back = d.speciesId;
        w->trading = false, w->justTraded = true;
        readPartyMons(g, w, fr, when(g, fr)); /* what came and stayed is its own now */
        for (int k = 0; k < w->borrowedCount; k++) t.kept |= monIndex(g, w->borrowed[k][0], w->borrowed[k][1]) >= 0;
        w->justTraded = false, w->borrowedCount = 0;
    }
    if (g->tradeCount == STATS_TRADES) memmove(&g->trades[0], &g->trades[1], --g->tradeCount * sizeof t);
    g->trades[g->tradeCount++] = t;
}

void statsSummarize(const StatsGame *g, StatsSummary *o) {
    memset(o, 0, sizeof *o);
    o->id = g->id, o->slot = g->slot, o->attempt = g->attempt, o->game = g->game, o->starter = g->starter, o->seed = g->seed;
    o->end = g->end, o->startedAt = g->startedAt, o->endedAt = g->endedAt, o->recordedSince = g->recordedSince, o->play = g->play;
    o->frames = g->frames, o->badges = g->badges, o->owned = g->owned, o->seen = g->seen;
    for (int i = 0; i < g->milestoneCount; i++) {
        const StatsMilestone *m = &g->milestones[i];
        if (m->kind == MILESTONE_BADGE && m->n >= 1 && m->n <= 8) o->badgeAt[m->n - 1] = m->at.play;
        if (m->kind == MILESTONE_CHAMPION) o->championAt = m->at.play;
    }
    o->steps = g->counters[5], o->battles = g->counters[7], o->wildBattles = g->counters[8], o->trainerBattles = g->counters[9];
    o->captures = g->counters[11], o->centers = g->counters[15], o->ledges = g->counters[43], o->safari = g->counters[17];
    o->wins = g->wins, o->losses = g->losses, o->escapes = g->escapes, o->stalls = g->stallTotal, o->shinies = g->shinyCount;
    o->stallFree = g->play > g->lastStall && g->play - g->lastStall > g->stallFree ? g->play - g->lastStall : g->stallFree;
    bool ended = g->end == STATS_BLACKOUT || g->end == STATS_ABANDONED;
    o->map = ended ? g->endMap : g->map, o->x = ended ? g->endX : g->x, o->y = ended ? g->endY : g->y;
    o->foeTrainer = g->endTrainer, o->foeSpecies = g->endFoeSpecies, o->foeLevel = g->endFoeLevel;
    snprintf(o->foe, sizeof o->foe, "%s", g->endFoe);
    const StatsMon *team = ended ? g->endTeam : g->party;
    o->teamCount = ended ? g->endTeamCount : g->partyCount;
    for (int i = 0; i < o->teamCount && i < 6; i++) o->team[i].species = team[i].species, o->team[i].level = team[i].level;
    for (int i = 0; i < g->monCount; i++)
        if (g->mons[i].now.level > o->topLevel) o->topLevel = g->mons[i].now.level, o->topSpecies = g->mons[i].now.species;
    double luck = 0;
    for (int n = 1; n <= 386; n++) {
        const StatsSpecies *sp = &g->species[n];
        if (!sp->caught.real || sp->how != GOT_WILD || !sp->odds || !sp->encountersToCatch) continue;
        double l = 100.0 / sp->odds / sp->encountersToCatch;
        if (l > luck) luck = l, o->luckySpecies = n, o->luckyOdds = sp->odds, o->luckyEncounters = sp->encountersToCatch;
    }
    o->money = g->money;
    for (int i = 0; i < g->tradeCount; i++) o->trades += g->trades[i].result == 1;
    o->deferred = g->planCounts[DEX_LATER], o->answer = g->endLost[2];
    snprintf(o->lesson, sizeof o->lesson, "%s", g->endLesson);
}

/* Files */

static void pathOf(const char *folder, int id, char *out, size_t size) { snprintf(out, size, "%s/game-%04d.bin", folder, id); }

bool statsSave(const StatsGame *g, const char *folder) {
    char path[600], fresh[620];
    mkdir(folder, 0755);
    pathOf(folder, g->id, path, sizeof path);
    snprintf(fresh, sizeof fresh, "%s.new", path);
    uLongf size = compressBound(sizeof *g);
    uint8_t *packed = malloc(size);
    bool ok = compress2(packed, &size, (const Bytef *)g, sizeof *g, 6) == Z_OK;
    FILE *file = ok ? fopen(fresh, "wb") : NULL;
    uint32_t header[3] = {STATS_MAGIC, STATS_VERSION, sizeof *g};
    ok = file && fwrite(header, sizeof header, 1, file) == 1 && fwrite(packed, size, 1, file) == 1;
    if (file) ok = !fclose(file) && ok;
    free(packed);
    return ok && !rename(fresh, path);
}

/* The plan's entries kept in a record, as earlier builds laid them out. A record from one of those reads with them,
   converted: adding the gift's script and the fossil's item to DexEntry made every run's record unreadable, and each
   started a new one partway through ("the recorder joined"). */
typedef struct { uint8_t action, how, percent, need; int16_t map, from; char text[80]; } DexEntryA;                    /* first */
typedef struct { uint8_t action, how, percent, need; int16_t map, from; uint32_t script; char text[80]; } DexEntryB;  /* + script */
enum { ENTRIES = 2 * (DEX_KANTO + 1) }; /* plan and planLater, one after the other */
static size_t layoutSize(size_t entry) { return sizeof(StatsGame) - ENTRIES * sizeof(DexEntry) + ENTRIES * entry; }
static void convert(const uint8_t *old, size_t entry, StatsGame *out) {
    size_t at = offsetof(StatsGame, plan), tail = sizeof(StatsGame) - at - ENTRIES * sizeof(DexEntry);
    memcpy(out, old, at);
    DexEntry *e = out->plan; /* (planLater follows plan) */
    for (int i = 0; i < ENTRIES; i++) {
        const uint8_t *o = old + at + i * entry;
        memset(&e[i], 0, sizeof e[i]);
        memcpy(&e[i], o, 8); /* action, how, percent, need, map, from */
        if (entry == sizeof(DexEntryB)) memcpy(&e[i].script, o + offsetof(DexEntryB, script), 4);
        memcpy(e[i].text, o + (entry == sizeof(DexEntryB) ? offsetof(DexEntryB, text) : offsetof(DexEntryA, text)), sizeof e[i].text);
    }
    memcpy((uint8_t *)out + at + ENTRIES * sizeof(DexEntry), old + at + ENTRIES * entry, tail);
}

bool statsRead(const char *folder, int id, StatsGame *out) {
    char path[600];
    pathOf(folder, id, path, sizeof path);
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    uint32_t header[3];
    fseek(file, 0, SEEK_END);
    long length = ftell(file) - (long)sizeof header;
    fseek(file, 0, SEEK_SET);
    bool ok = length > 0 && fread(header, sizeof header, 1, file) == 1 && header[0] == STATS_MAGIC && header[1] == STATS_VERSION;
    size_t entry = !ok ? 0 : header[2] == sizeof *out ? sizeof(DexEntry) : header[2] == layoutSize(sizeof(DexEntryB)) ? sizeof(DexEntryB)
                 : header[2] == layoutSize(sizeof(DexEntryA)) ? sizeof(DexEntryA) : 0;
    ok = ok && entry;
    uint8_t *packed = ok ? malloc(length) : NULL, *old = ok && entry != sizeof(DexEntry) ? malloc(header[2]) : NULL;
    ok = ok && fread(packed, length, 1, file) == 1;
    fclose(file);
    uLongf size = ok ? header[2] : 0;
    ok = ok && uncompress(old ? old : (Bytef *)out, &size, packed, length) == Z_OK && size == header[2];
    if (ok && old) convert(old, entry, out);
    free(old);
    ok = ok && out->id == id;
    free(packed);
    return ok;
}

static int byNumber(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

int statsList(const char *folder, int **ids) {
    int n = 0, cap = 0;
    *ids = NULL;
    DIR *d = opendir(folder);
    for (struct dirent *e; d && (e = readdir(d));) {
        int id;
        char end[8];
        if (sscanf(e->d_name, "game-%d.%7s", &id, end) != 2 || strcmp(end, "bin") || id <= 0) continue;
        if (n == cap) *ids = realloc(*ids, (cap = cap ? cap * 2 : 64) * sizeof **ids);
        (*ids)[n++] = id;
    }
    if (d) closedir(d);
    if (n) qsort(*ids, n, sizeof **ids, byNumber);
    return n;
}

/* Fleet-wide */

bool statsBests(const StatsGame *g, StatsFleet *f) {
    bool changed = false;
    for (int i = 0; i < g->milestoneCount; i++) {
        const StatsMilestone *m = &g->milestones[i];
        int key = statsMilestoneKey(m->kind, m->n);
        if (key < 0 || !m->at.real || !m->at.play) continue;
        if (!f->best[key].game || m->at.play < f->best[key].play || (f->best[key].game == g->id && m->at.play != f->best[key].play))
            f->best[key].play = m->at.play, f->best[key].game = g->id, changed = true;
    }
    if (changed) f->changes++;
    return changed;
}

static void hoursMinutes(uint32_t seconds, char *out, size_t size) { snprintf(out, size, "%u:%02u", seconds / 3600, seconds / 60 % 60); }

bool statsRecords(const StatsSummary *games, int count, StatsFleet *f, char news[][96], int newsSlot[], int max, int *newsCount) {
    *newsCount = 0;
    bool changed = false;
    static const char *names[RECORD_KINDS] = {"most badges", "fastest badge", "fastest Champion", "highest level", "biggest Pokédex", "most steps",
                                              "most Center visits", "most ledges", "most Safari trips", "most blackouts", "luckiest catch",
                                              "longest stretch without a stall"};
    int blackouts[64] = {0}; /* by slot */
    for (int i = 0; i < count; i++)
        if (games[i].slot >= 0 && games[i].slot < 64) blackouts[games[i].slot] += games[i].end == STATS_BLACKOUT;
    int n = 0;
    for (int what = 0; what < RECORD_KINDS; what++)
        for (int badge = 1; badge <= (what == RECORD_FASTEST_BADGE ? 8 : 1); badge++) {
            StatsRecord best, second;
            memset(&best, 0, sizeof best); /* compared whole, padding too */
            best.what = what, best.n = what == RECORD_FASTEST_BADGE ? badge : 0, second = best;
            bool lower = what == RECORD_FASTEST_BADGE || what == RECORD_FASTEST_CHAMPION; /* fastest wins */
            for (int i = 0; i < (what == RECORD_BLACKOUTS ? 64 : count); i++) {
                int64_t value = 0;
                int species = 0;
                const StatsSummary *s = what == RECORD_BLACKOUTS ? NULL : &games[i];
                switch (what) {
                case RECORD_BADGES: value = s->badges; break;
                case RECORD_FASTEST_BADGE: value = s->badgeAt[badge - 1]; break;
                case RECORD_FASTEST_CHAMPION: value = s->championAt; break;
                case RECORD_LEVEL: value = s->topLevel, species = s->topSpecies; break;
                case RECORD_DEX: value = s->owned; break;
                case RECORD_STEPS: value = s->steps; break;
                case RECORD_CENTERS: value = s->centers; break;
                case RECORD_LEDGES: value = s->ledges; break;
                case RECORD_SAFARI: value = s->safari; break;
                case RECORD_BLACKOUTS: value = blackouts[i]; break;
                case RECORD_LUCKY: value = s->luckyOdds && s->luckyEncounters ? 10000 / s->luckyOdds / s->luckyEncounters : 0, species = s->luckySpecies; break;
                case RECORD_STALL_FREE: value = s->stallFree; break;
                }
                if (value <= 0) continue;
                int game = s ? s->id : i + 1, slot = s ? s->slot : i; /* blackouts are a slot's: its number stands for the game */
                bool better = !best.game || (lower ? value < best.value : value > best.value);
                if (better) {
                    if (best.game && best.slot != slot) second = best; /* second place from another slot */
                    best.game = game, best.slot = slot, best.value = value, best.species = species;
                } else if (best.slot != slot && (!second.game || (lower ? value < second.value : value > second.value)))
                    second.game = game, second.slot = slot, second.value = value;
            }
            best.game2 = second.game, best.slot2 = second.slot, best.value2 = second.value;
            StatsRecord *old = &f->records[n];
            bool had = n < f->recordCount;
            best.setAt = had && old->game == best.game && old->value == best.value ? old->setAt : (int64_t)time(NULL);
            if (!had || memcmp(old, &best, sizeof best)) {
                changed = true;
                /* News: taken from another game, by beating it. A count only grows, so it counts once the game holding
                   it had ended: one live game passing another isn't news. */
                const StatsSummary *holder = NULL;
                for (int i = 0; had && what != RECORD_BLACKOUTS && i < count; i++)
                    if (games[i].id == old->game) holder = &games[i];
                bool timed = what == RECORD_FASTEST_BADGE || what == RECORD_FASTEST_CHAMPION || what == RECORD_LUCKY;
                if (had && old->game && old->game != best.game && holder && (timed || holder->end != STATS_PLAYING) && *newsCount < max) {
                    char was[16] = "", now[16] = "";
                    newsSlot[*newsCount] = best.slot;
                    if (lower) hoursMinutes((uint32_t)old->value, was, sizeof was), hoursMinutes((uint32_t)best.value, now, sizeof now);
                    else snprintf(was, sizeof was, "%lld", (long long)old->value), snprintf(now, sizeof now, "%lld", (long long)best.value);
                    if (what == RECORD_FASTEST_BADGE) snprintf(news[(*newsCount)++], 96, "Record: badge %d fastest, %s (Run %02d had %s)", badge, now, old->slot + 1, was);
                    else snprintf(news[(*newsCount)++], 96, "Record: %s, %s (Run %02d had %s)", names[what], now, old->slot + 1, was);
                }
                *old = best;
            }
            n++;
        }
    f->recordCount = n;
    if (changed) f->changes++;
    return changed;
}
