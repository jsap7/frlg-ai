// fleet.h: runs played side by side, each its own emulator, bot and thread, here or on another Mac. The window only
// reads a run's snapshot, copied out after each stretch of play, so drawing never races an emulator. A run that blacks
// out starts a new game: from power-on as a trainer of its own, its slot's starter and a fresh random seed, plus the
// lessons learned so far.
#pragma once
#include "bot.h"
#include "frontier.h"
#include "stats.h"

enum { FLEET_MAX = 16, FLEET_FEED = 48 };

/* The games a run can play: FireRed and LeafGreen, each with the header code and revision of the ROM its symbols fit,
   and the folder its saves live in (its bedroom.state, if a new game can't be booted). */
typedef struct {
    const char *name, *code, *symbols, *states;
    int revision;
} FleetGame;
static const FleetGame GAMES[2] = {
    {"FireRed", "BPRE", "data/pokefirered.sym", "states", 0},
    {"LeafGreen", "BPGE", "data/pokeleafgreen_rev1.sym", "states/leafgreen", 1},
};

/* What a run's slot has done over all its games and sessions (kept beside its save): totals, and this game's badges. */
typedef struct {
    int games, blackouts;                                         /* games started in this slot, and how many blacked out */
    int battles, trainerBattles, wins, caught, evolutions, stuck; /* in every game, every session */
    int bestBadges, bestDex;                                      /* the most any of its games got */
    int badgeAt[8];                                               /* this game: its play time (seconds) at each badge, 0 if not yet */
    char lastBlackout[72];                                        /* the last one: against whom, and where */
} RunStats;

typedef struct { /* what the window shows of one run; the map and the screen go last, so the rest can travel on its own */
    int index, game, attempt, starter;
    uint32_t seed;
    long frames;
    bool ended;          /* done or blacked out; a blacked-out run starts over a moment later */
    Bot bot;
    FRState state;
    FRBattle battle;
    bool haveMap;
    FRMon enemy[6];      /* a trainer battle's other side */
    int enemyCount;
    char foe[32];
    bool owned[387], seen[387];
    int ownedCount, seenCount, money, balls, heals; /* heals: healing items in the bag */
    int living;          /* the living dex (living.h): of Kanto's 150, how many it holds in its party or PC; -1 while it isn't on (before the Hall of Fame
                            and the Pokédex's 150) */
    RunStats stats;
    StatsSummary record; /* this game's record in short (stats.h); the whole of it: fleetGame */
    Frontier frontier;
    FRMap map;
    uint32_t pixels[240 * 160];
} RunView;

enum { EVENT_CAUGHT, EVENT_BADGE, EVENT_BLACKOUT, EVENT_EVOLVE, EVENT_NEWGAME, EVENT_LESSON, EVENT_STUCK, EVENT_RECORD, EVENT_TRADE };
typedef struct {
    int run, kind, species; /* species: for a catch or an evolution, to show its icon */
    double at;              /* when (seconds since 1970), so it means the same across restarts */
    char text[72];
} FleetEvent;

typedef struct Fleet Fleet;
/* Runs come in threes, FireRed's then LeafGreen's (roms: the ROM file for each; without LeafGreen's, all FireRed), one
   of each starter: Bulbasaur, Squirtle, Charmander. Each saves itself to `saves` (a folder) every minute and when the
   fleet stops, and starts from that save next time; one without a save starts a new game.
   from: start every run's first game there instead. */
Fleet *fleetOpen(int count, const char *roms[2], const char *from, const char *lessons, const char *saves);
void fleetStop(Fleet *f); /* every run saves and stops */
/* A fleet playing on another Mac (./fr serve there), reached by ssh to `host` and its socket; NULL if it can't be. The
   functions below work the same on either. */
Fleet *fleetConnect(const char *host, const char *socket);
const char *fleetHost(Fleet *f);                         /* the Mac it plays on */
int fleetLessons(Fleet *f, char *out, int size);       /* the lessons file's text */
bool fleetConnected(Fleet *f);
int fleetCount(Fleet *f);
void fleetSpeed(Fleet *f, int speed); /* 1, 2 or 4 times the game's speed; 0: as fast as it goes (kept in the saves folder) */
int fleetSpeedSaved(const char *saves, int otherwise); /* the speed last set, kept there; otherwise that */
int fleetSpeedNow(Fleet *f, bool *paused);
void fleetPause(Fleet *f, bool paused);
void fleetNewGame(Fleet *f, int run);
void fleetFocus(Fleet *f, int run); /* the run the window has open (-1: none), whose map and frontier get read */
void fleetView(Fleet *f, int run, RunView *out);
long fleetScreen(Fleet *f, int run, uint32_t pixels[240 * 160], long after); /* the run's latest frame (copied only if it
                                                                                   isn't `after`), and which frame it is */
int fleetFeed(Fleet *f, FleetEvent *out, int max); /* newest first */
double fleetClock(Fleet *f);                       /* seconds since it started */
/* Stats (stats.h): a run's current game, any game by its id, every game kept in short (live ones too, by id; malloc'd,
   free it), and the fleet's records. A remote fleet is asked (at most once a second each) and what last came back is
   returned: false, or 0, till the first answer, so ask again on the next redraw. */
bool fleetGame(Fleet *f, int run, StatsGame *out);
bool fleetGameById(Fleet *f, int id, StatsGame *out);
int fleetArchive(Fleet *f, StatsSummary **out);
bool fleetRecords(Fleet *f, StatsFleet *out);
/* The feed is kept beside the saves (feed.bin), each slot's RunStats in run-NN.stats and every game's record in
   stats/game-NNNN.bin, so they outlast a restart. */
/* How many of each Kanto species a game holds to lend, as its card counts them: the party's (not eggs) and, after the Hall of
   Fame, the PC's and the Day Care's two (a parent away for a hatch; not its Ditto, which stays with her and is never lent). A species that trading evolves
   (Kadabra, Machoke, Graveler, Haunter) counts only as a loan could take it: a living run's spare into one it's still to get (livingWants), a copy holding an
   Everstone, any copy of a run that isn't living yet, and never a Day Care parent: the living runs keep their only one, which a loan would evolve, so counting it
   had a run that lacked one wait for a loan that no run would make. */
void fleetCopies(FR *fr, uint8_t copies[DEX_KANTO + 1]);
/* For tests: what the fleet's cards would tell this game (dexFleet, dexFleetHeld) as run `self` (0 for run 1), from a folder of
   the fleet's saves (run-NN.state, with its run-NN.txt), this game as it stands in fr in place of its own. How many were read. */
int fleetShareFrom(FR *fr, const char *folder, int self);
/* Trades: two free runs near a Cable Club trade by link cable, for a party member that trading evolves (Kadabra,
   Machoke, Graveler, Haunter) or what a Pokédex plan says to get by trade (another game's own, the other starters): each
   lends a Pokémon from its party and gets it back, evolved if trading evolves it, and each Pokédex gets the other's. One
   at a time; the two bots walk to a Pokémon Center's 2F and wait there (5 game minutes to get there, 3 to wait), then
   the leader's thread runs both games linked (trade.h) while the other's waits. Before linking both are saved
   (trade-NN.state); any failure loads them back. */
