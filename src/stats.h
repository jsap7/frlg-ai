// stats.h: the stats recorder (docs/REDESIGN.md, "Stats data"). Each run has one, fed after every frame it plays. It
// reads the game's memory and the bot's own fields and never writes either, so the bot plays exactly as it would
// without it. What it keeps is a StatsGame per game: milestones, battles, the Pokédex, money and items, time on each map
// and at each activity, and every Pokémon's own record. Each game is a file of its own beside the fleet's saves
// (stats/game-NNNN.bin), so a finished game outlasts its slot starting over: that folder is the archive.
#pragma once
#include "bot.h"
#include <stdint.h>

enum { STATS_VERSION = 4 }; /* the files' layout: a record of another version is skipped, not misread */

/* How a game ended (end). A Champion's game plays on into the post-game and its record keeps going. */
enum { STATS_PLAYING, STATS_BLACKOUT, STATS_CHAMPION, STATS_ABANDONED /* a new game was asked for */ };
/* Milestones, by kind and number: */
enum { MILESTONE_BADGE, MILESTONE_STORY, MILESTONE_HM, MILESTONE_ELITE_FOUR, MILESTONE_CHAMPION, MILESTONE_HALL_OF_FAME };
enum { MILESTONE_KEYS = 85 }; /* every milestone a game can have: statsMilestoneKey */
/* The fights with a report card: */
enum { FIGHT_GYM, FIGHT_RIVAL, FIGHT_ELITE_FOUR, FIGHT_CHAMPION };
/* How a species was first got, or a Pokémon joined: */
enum { GOT_WILD, GOT_STATIC, GOT_GIFT, GOT_TRADE, GOT_FOSSIL, GOT_EVOLVED, GOT_BRED, GOT_PRIZE };
/* What was spent on something other than an item (StatsGame.bought's item): */
enum { SPENT_OTHER = 0, SPENT_SAFARI = 0xFFFF };

enum {
    STATS_MILESTONES = 96, STATS_FIGHTS = 40, STATS_CLOSE = 10, STATS_SERIES = 256, STATS_SHINIES = 16, STATS_TALLY = 640,
    STATS_BOUGHT = 48, STATS_FOUND = 192, STATS_USED = 48, STATS_MAPS = 320, STATS_STALLS = 64, STATS_FPS = 120, STATS_MONS = 300,
    STATS_ACTIVITIES = 16, STATS_COUNTERS = 52, STATS_TRADES = 32,
};

typedef struct { /* when something happened */
    uint32_t play;  /* play seconds, by the game's own clock */
    int64_t real;   /* unix seconds; 0: it hasn't, or it did before the recorder saw the game ("not kept") */
    uint64_t frame; /* frames into the game, as the recorder counts them (from when it first saw the game) */
} StatsWhen;

typedef struct { /* a Pokémon as it stood at some moment */
    uint32_t personality, otId; /* who it is: the same through evolutions, boxes and trades */
    uint16_t species, level, hp, maxHp, item, moves[4];
    char nickname[12];
} StatsMon;

typedef struct {
    uint8_t kind, n; /* MILESTONE_BADGE 1-8, _STORY the bot's story step (botStoryName), _HM 1-7, _ELITE_FOUR 1-4 */
    char name[46];   /* "Boulder Badge", "Pewter Gym · Brock", "HM01 Cut", "Lorelei", "Champion", "Hall of Fame" */
    StatsWhen at;
} StatsMilestone;

typedef struct { /* the party at a badge */
    StatsWhen at;
    int count;
    StatsMon party[6];
} StatsTeam;

typedef struct { /* a gym leader, a rival battle, one of the Elite Four or the Champion */
    int trainer;          /* its id in gTrainers (frTrainerName) */
    char name[32];        /* "LEADER BROCK", "RIVAL TERRY" */
    uint8_t kind, result; /* FIGHT_GYM...; 1 won, 2 lost, 0 still going */
    uint16_t turns;
    uint16_t sentOut[6];  /* the species that went out, in order */
    StatsWhen at;         /* its start */
    uint32_t frames;      /* how long it took */
} StatsFight;

typedef struct { /* a won battle that came close */
    float hp;                /* the party's lowest summed HP during it, over its summed max HP */
    uint8_t fainted;         /* of the party, in it */
    int trainer;             /* 0: a wild one */
    char foe[32];            /* "LEADER SABRINA", "wild PRIMEAPE" */
    uint16_t species, level; /* theirs out when the party was lowest */
    uint16_t map;            /* group << 8 | num, as everywhere here (frMapLabel, worldPretty) */
    StatsWhen at;
} StatsClose;

typedef struct { /* a link-cable trade with another run (fleet.c's: a loan, there and back) */
    StatsWhen at;            /* when the cable went in */
    int game, slot;          /* the other side: its game's id and its slot */
    uint8_t result;          /* 1 done; 2 failed (both games put back as they were, and this record with them) */
    bool kept;               /* what came stayed: a trade for good, and in mons[] (else a loan: never one of its own) */
    uint16_t back;           /* the species ours came back as (evolved, by a trade evolution); 0: it didn't come back */
    uint16_t dex;            /* species new to the Pokédex from it (theirs, and ours evolved) */
    StatsMon lent, got;      /* ours that went, as it went; theirs that came (got.species 0: none seen) */
    uint32_t frames;         /* linked */
} StatsTrade;

typedef struct { /* one species in one game, by national number */
    StatsWhen seen, caught;          /* first seen, first owned (real 0: not yet, or before the recorder) */
    uint16_t seenMap, caughtMap;
    uint8_t how;                     /* GOT_... */
    uint8_t level, ball, throws;     /* the first one's level, its ball (an item id) and balls thrown in its battle */
    uint8_t odds, habitat;           /* a wild catch: the listed chance (%) of meeting it there that way (FR_LAND, FR_WATER,
                                        FR_ROCK_SMASH, or the rod that hooked it, FR_OLD_ROD...: a bite's odds on that rod) */
    uint32_t encounters;             /* wild battles with it, all game */
    uint32_t encountersToCatch;      /* ...up to and including the one it was first caught in (1: the first) */
    uint32_t huntFrames;             /* frames hunting (BOT_HUNT) for it: where the bot hunted (Bot.huntMap) the way it did
                                        (huntHow), while the Pokédex plan wanted it (dexWanted; past 151, while not caught) */
    uint16_t huntMap;                /* ...the last place it was hunted, */
    uint8_t huntHow, huntOdds;       /* ...how (DEX_GRASS, DEX_SURF, a rod: dex.h's, not FR_LAND...) and its odds there (%) */
    StatsWhen passedUp;              /* first left for later by the post-game rule: on the plan's deferred list (DEX_LATER)
                                        though it could be met already, at 10% or lower (not just for want of a way yet);
                                        real 0: never */
} StatsSpecies;

typedef struct { /* one Pokémon's own record, from when the recorder first saw it */
    StatsMon now;                    /* as it was last seen, in the party or the PC */
    uint8_t metLocation, metLevel;   /* the game's own: where it was met (a map section, frMapSectionName) and its level */
    uint8_t ball, how;               /* the ball it's in (an item id), GOT_... */
    bool before;                     /* already there when the recorder started: when, throws and encounters aren't kept */
    uint8_t throws;
    uint16_t caughtMap;
    StatsWhen caught;                /* when it joined */
    uint32_t encounters;             /* wild battles with its species up to its catch */
    struct { uint16_t from, to; uint8_t level; StatsWhen at; } evolutions[2];
    int evolutionCount;
    uint32_t battles, kos, fainted;  /* battles it went out in, foes it knocked out, times it fainted */
    uint32_t damageDealt, damageTaken, exp; /* HP it took off foes and lost (as the one out), EXP gained */
} StatsMonRecord;

typedef struct { /* everything about one game: its file, and what the viewer fetches (fleetGame, fleetGameById) */
    uint32_t magic, version, size; /* the file's: STATS_MAGIC, STATS_VERSION, sizeof(StatsGame) */
    int id;                        /* fleet-wide, from 1 */
    int slot, attempt, game, starter; /* slot 0 is Run 01; attempt from 1; GAMES[game]; BOT_BULBASAUR... */
    uint32_t seed;
    int end;                       /* STATS_PLAYING... */
    int64_t startedAt, endedAt;    /* unix seconds; endedAt 0 while playing (and a Champion's stays playing after) */
    uint32_t recordedSince;        /* play seconds when the recorder first saw it: 0 if it saw it start */
    uint32_t play;                 /* play seconds now, or at the end */
    uint64_t frames;               /* frames the recorder has seen it play */
    uint32_t counters[STATS_COUNTERS]; /* the game's own (frGameStat): steps, battles, captures, Center visits, ledges... */
    uint8_t badges;                /* held now (or at the end) */
    uint16_t map;                  /* where it is now: group << 8 | num */
    int16_t x, y;
    StatsMon party[6];             /* the party now */
    int partyCount;

    /* How it ended (a blackout or the Champion; abandoned: where it was) */
    uint16_t endMap;
    int16_t endX, endY;
    int endTrainer;                /* their id, 0 for a wild Pokémon */
    char endFoe[48];               /* "RIVAL TERRY", "wild ZUBAT" */
    uint16_t endFoeSpecies, endFoeLevel; /* theirs that landed the last hit */
    StatsMon endTeam[6];
    int endTeamCount;
    uint8_t endBadges;
    uint16_t endOwned, endSeen;
    StatsMon hallOfFame[6];        /* the party that beat the Champion */
    int hallOfFameCount;
    int endLost[3];                /* a blackout to a trainer, as the bot's lesson has it (Bot.lostNow): who, theirs that did
                                      it (a species), and what of ours would have answered it (a species; 0: nothing it had) */
    char endLesson[96];            /* ...the lesson, in words (Bot.lesson): "Lost to RIVAL's CHARMANDER Lv 9: SQUIRTLE would
                                      have answered it", or after wild ones "Next run heals at 50% HP" */

    /* The lessons it played with (botRecall: earlier games' blackouts, from the lessons file) */
    int starterRun;                /* Bot.run: its game with this starter, by the file's count (from 1) */
    uint8_t healAt, runAt;         /* the HP (%) it went to heal at, and ran from wild battles at */
    int lostTo[8][3];              /* Bot.lostTo: trainers who beat an earlier game, as endLost */
    int lostToCount;

    /* Milestones, in the order they came */
    StatsMilestone milestones[STATS_MILESTONES];
    int milestoneCount;
    StatsTeam badgeTeams[8];       /* the party as each badge came (at.real 0: not kept) */

    /* Battles: the game counts battles (counters 7-9) and captures (11); the recorder the rest */
    uint32_t wins, losses, escapes, escapeFails, caught;
    uint32_t gym, rival, eliteFour, champion, doubles;
    StatsClose close[STATS_CLOSE]; /* the closest won battles, lowest HP first */
    int closeCount;
    StatsFight fights[STATS_FIGHTS];
    int fightCount;
    StatsTrade trades[STATS_TRADES]; /* link trades, the latest kept */
    int tradeCount;

    /* The Pokédex */
    uint16_t owned, seen;
    struct { uint32_t play; uint16_t owned, seen; } dex[STATS_SERIES]; /* on each change (thinned to every other when full) */
    int dexCount;
    StatsSpecies species[387];
    /* The Pokédex plan (track D's, dex.h, as Bot.dex has it): each Kanto species' latest entry from before it was owned
       (action DEX_OWNED and no text: owned before any plan saw it), so a caught one keeps how it was meant to be got; and
       its latest while on the deferred list (DEX_LATER; DEX_OWNED: never). By national number, 1-151. */
    DexEntry plan[DEX_KANTO + 1], planLater[DEX_KANTO + 1];
    int planCounts[DEX_ACTIONS];   /* the plan's counts as it last stood (planCounts[DEX_LATER]: the deferred list) */
    StatsWhen planAt;              /* when that was */
    struct { uint16_t species, map; StatsWhen at; bool caught; } shinies[STATS_SHINIES]; /* species: national, as tally's */
    int shinyCount;
    struct { uint16_t map, species; uint32_t count; } tally[STATS_TALLY]; /* wild battles by map and species */
    int tallyCount;

    /* Money and items */
    uint32_t money, fromTrainers;  /* fromTrainers: prize money from won trainer battles */
    struct { uint32_t play, money; } wallet[STATS_SERIES]; /* on each change (thinned like dex) */
    int walletCount;
    struct { uint16_t item; uint32_t count, spent; } bought[STATS_BOUGHT]; /* item SPENT_SAFARI: the Safari Zone's fee */
    int boughtCount;
    struct { uint16_t item, map, count; uint32_t play; } found[STATS_FOUND]; /* item balls, hidden items and gifts */
    int foundCount;
    struct { uint16_t item; uint32_t battle, field; } used[STATS_USED];
    int usedCount;
    uint32_t thrown[13], caughtWith[13]; /* by ball (item 1 Master Ball ... 12 Premier Ball) */

    /* Time */
    struct { uint16_t map; uint32_t frames; } maps[STATS_MAPS];
    int mapCount;
    uint32_t activity[STATS_ACTIVITIES]; /* frames at each Bot.activity (BOT_STORY...) */
    struct { StatsWhen at; uint16_t map; int16_t x, y; uint8_t kind; char why[96]; uint32_t lost; } stalls[STATS_STALLS];
    int stallCount;                /* kept: the latest; kind 0 "still for 2 minutes", 1 "no progress"; lost: frames */
    uint32_t stallTotal, stallLost; /* every stall, and every frame they cost */
    uint32_t stallFree, lastStall; /* the longest stretch of play seconds without one (to the last), and the last's */
    struct { uint32_t play; float fps; } fps[STATS_FPS]; /* emulated frames a second, each minute (the latest kept) */
    int fpsCount;

    /* Every Pokémon it has had */
    StatsMonRecord mons[STATS_MONS];
    int monCount;
} StatsGame;

typedef struct { /* a game in short: each run's snapshot (RunView.record) and the archive's list (fleetArchive) */
    int id, slot, attempt, game, starter;
    uint32_t seed;
    int end;
    int64_t startedAt, endedAt;
    uint32_t recordedSince, play;
    uint64_t frames;
    uint8_t badges;
    uint16_t owned, seen;
    uint32_t badgeAt[8], championAt; /* play seconds at each badge and at the Champion; 0: not yet, or not kept */
    uint32_t steps, battles, wildBattles, trainerBattles, captures, centers, ledges, safari; /* the game's counters */
    uint32_t wins, losses, escapes, stalls, stallFree;
    uint16_t map;                  /* where it is, or ended */
    int16_t x, y;
    int foeTrainer;
    char foe[48];                  /* a blackout's: who */
    uint16_t foeSpecies, foeLevel;
    struct { uint16_t species, level; } team[6]; /* the party now, or at the end */
    int teamCount;
    uint16_t topSpecies, topLevel; /* its highest-level Pokémon */
    uint16_t luckySpecies;         /* its luckiest catch (a national number): the most expected encounters (100 / odds) per
                                      one it took */
    uint8_t luckyOdds;
    uint32_t luckyEncounters;
    uint32_t money;
    uint16_t trades;               /* link trades done */
    uint16_t shinies;              /* shinies met */
    uint16_t deferred;             /* on the Pokédex plan's deferred list now */
    uint16_t answer;               /* a blackout's: what would have answered them (endLost[2]), and the lesson */
    char lesson[96];
} StatsSummary;

/* Fleet-wide records, over every game kept (fleetRecords). A record changing hands goes to the feed. */
enum {
    RECORD_BADGES, RECORD_FASTEST_BADGE /* n: 1-8 */, RECORD_FASTEST_CHAMPION, RECORD_LEVEL, RECORD_DEX, RECORD_STEPS, RECORD_CENTERS,
    RECORD_LEDGES, RECORD_SAFARI, RECORD_BLACKOUTS /* a slot's */, RECORD_LUCKY, RECORD_STALL_FREE, RECORD_KINDS
};
typedef struct {
    int what, n;
    int game, slot;     /* the game that holds it (its id; 0: no one yet) and its slot */
    int64_t value;      /* badges, play seconds, a level, a count; RECORD_LUCKY: expected encounters per one taken, x100 */
    int species;        /* RECORD_LEVEL, RECORD_LUCKY: whose */
    int64_t setAt;      /* unix seconds */
    int game2, slot2;   /* second place, from another game (another slot for RECORD_BLACKOUTS) */
    int64_t value2;
} StatsRecord;
typedef struct {
    int changes;        /* goes up whenever anything here changes */
    int recordCount;
    StatsRecord records[20];
    struct { uint32_t play; int game; } best[MILESTONE_KEYS]; /* the fastest play time to each milestone, and whose */
} StatsFleet;

int statsMilestoneKey(int kind, int n); /* 0 .. MILESTONE_KEYS - 1, -1 if there's no such */

/* A run's recorder: the game being recorded, and what it needs to notice changes. */
typedef struct StatsWork StatsWork; /* its working state (stats.c) */
typedef struct {
    StatsGame game;
    StatsWork *work;
} StatsRecorder;

/* A new record for the game a run has loaded: fresh if it has just started (else recordedSince is its play time now). */
void statsBegin(StatsRecorder *r, FR *fr, int id, int slot, int attempt, int game, int starter, uint32_t seed, bool fresh);
bool statsResume(StatsRecorder *r, FR *fr, const char *folder, int id); /* the game's record from its file */
void statsFrame(StatsRecorder *r, FR *fr, const Bot *bot);                /* after every frame played */
void statsEnd(StatsRecorder *r, FR *fr, const Bot *bot, int end);        /* STATS_BLACKOUT or STATS_ABANDONED */
void statsSettle(StatsRecorder *r, FR *fr); /* what's changed counts at once, not once it's held: the game has stopped */
/* A link trade (fleet.c): begun as the cable goes in, its game just saved (lending the party's slot `lend`, to the other
   side's game `game` in slot `slot`), and ended with result 1 done, 2 failed (the game loaded back from that save: so is
   this record) or 0 (it never linked: forgotten). In between, a Pokémon that wasn't its own is borrowed: kept out of
   its Pokémon, its party and everything made from them (its top level...), and only in the trade's record. */
void statsTradeBegin(StatsRecorder *r, FR *fr, int lend, int game, int slot);
void statsTradeEnd(StatsRecorder *r, FR *fr, int result);
void statsSummarize(const StatsGame *g, StatsSummary *out);

/* The folder of game files (each zlib'd): */
bool statsSave(const StatsGame *g, const char *folder);
bool statsRead(const char *folder, int id, StatsGame *out);
int statsList(const char *folder, int **ids); /* every game's id there, lowest first (malloc'd; free it) */

/* Fleet-wide: a game's milestones into the bests (true if any improved), and the records over these games, with
   blackouts counted by slot (true if they changed). A record taken from another game is news: what to say about it
   goes into news, and the slot that took it into newsSlot, up to max of them; *newsCount says how many. */
bool statsBests(const StatsGame *g, StatsFleet *f);
bool statsRecords(const StatsSummary *games, int count, StatsFleet *f, char news[][96], int newsSlot[], int max, int *newsCount);
