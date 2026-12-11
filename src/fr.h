// fr.h: Pokémon FireRed (US 1.0) running headless in mGBA, driven from code.
// Reads the game's memory by symbol name (data/pokefirered.sym, from the pret/pokefirered decomp).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Buttons, as bits for frRun. */
enum {
    FR_A = 1 << 0, FR_B = 1 << 1, FR_SELECT = 1 << 2, FR_START = 1 << 3,
    FR_RIGHT = 1 << 4, FR_LEFT = 1 << 5, FR_UP = 1 << 6, FR_DOWN = 1 << 7,
    FR_R = 1 << 8, FR_L = 1 << 9,
};

typedef struct FR FR;

typedef struct {
    char nickname[11], species[13];
    int speciesId, level, hp, maxHp;
    int moves[4], pp[4];
    uint32_t status; /* as a battler's (frBattlerStatus): asleep in bits 0-2... */
    int attack, defense, speed, spAttack, spDefense, ability;
} FRMon;

typedef struct {
    bool overworld;    /* on the field (which includes field dialogue), not in a menu screen or battle */
    bool locked;       /* a cutscene or dialogue has the controls */
    bool battle, bag;  /* in a battle; the bag screen is open */
    bool partyMenu;    /* the party screen is open (in battle: choosing who goes out next) */
    bool evolving;     /* the evolution scene is playing */
    bool whiteout;     /* blacking out: every Pokémon fainted, back to the last Pokémon Center */
    bool surfing;      /* on the water (gPlayerAvatar.flags bit 3) */
    bool forced;       /* being carried along (spinning floor, a current): bit 6 */
    bool naming;       /* the naming keyboard is up (a nickname for a Pokémon just received) */
    int x, y;          /* tile position on the current map */
    int mapGroup, mapNum;
    char player[8];
    int badges;        /* bit i: badge i + 1 */
    int hours, minutes, seconds;
    int partyCount;
    FRMon party[6];
} FRState;

FR *frOpen(const char *rom, const char *symbols); /* NULL if either won't load */
void frClose(FR *fr);
uint32_t frSym(FR *fr, const char *name);         /* a symbol's address, 0 if unknown */
uint32_t frRead(FR *fr, uint32_t address, int bytes);
void frWrite(FR *fr, uint32_t address, uint32_t value, int bytes); /* for tests: setting up a situation by hand */
void frReset(FR *fr);                             /* power off and on */
const uint32_t *frPixels(FR *fr);                 /* the 240 x 160 screen, one R, G, B, unused byte each */
void frRun(FR *fr, uint32_t keys, int frames);    /* holds keys for that many frames */
void frTap(FR *fr, uint32_t keys);                /* a short press and release */
long frFrames(FR *fr);
void frState(FR *fr, FRState *out);
/* The current map, from memory: walls from the live map grid, plus its doors, trigger tiles and people.
   Coordinates are tiles, (0, 0) at the map's top left, the same ones FRState.x and .y use. */
enum { FR_MAX_EVENTS = 64 };
/* A movement type (an object template's) that never leaves its tile: none, looking around, facing one way or turning
   between some. Wanderers and walkers (2-6, 25 up) do. */
static inline bool frStanding(int movement) { return movement <= 1 || (movement >= 7 && movement <= 10) || (movement >= 13 && movement <= 24); }

/* Water you can't surf: fast water (the Sevii seas), waterfalls and currents (Seafoam) push you along or turn you back. */
static inline bool frRough(int behavior) { return behavior == 0x11 || behavior == 0x13 || (behavior >= 0x50 && behavior <= 0x53); }

/* Whether a step between two tiles' elevations is allowed (the game's IsElevationMismatchAt): one of them at 0 or 15,
   or the same level. Also who you can talk to: someone on a level of their own is out of reach from another. */
static inline bool frLevels(int a, int b) { return a == 0 || b == 0 || a == 15 || b == 15 || a == b; }

typedef struct {
    int group, num, width, height;
    char name[24];
    uint8_t wall[128 * 128]; /* [y * width + x]: 1 where the map grid's collision bits block walking */
    uint16_t behavior[128 * 128]; /* each tile's metatile behavior: FR_GRASS, the FR_LEDGE_* codes... */
    uint8_t water[128 * 128];     /* 1 where you'd need Surf */
    uint8_t elevation[128 * 128]; /* the grid's bits 12-15: 3 for most ground, 1 water, 4 raised platforms; 0 (stairs, slopes)
                                     and 15 join any level (see frLevels) */
    uint8_t terrain[128 * 128];   /* the metatile's terrain attribute: 2 is water you can start surfing onto */
    bool surf;                    /* (set by whoever plans on it) water counts as a way: Surf can be used, or the player's on it */
    bool climb;                   /* ...and waterfalls: Waterfall can be used */
    int warpCount, coordCount, templateCount, liveCount, signCount;
    struct { int x, y, group, num, warp; } warps[FR_MAX_EVENTS];          /* doors, stairs and mats, and where they go (warp: the
                                                                             destination's door with this index) */
    struct { int x, y; bool active; uint32_t script; } coords[FR_MAX_EVENTS]; /* tiles that start a script when stepped on
                                                                             (if active: while a story variable says so) */
    struct { int x, y, localId, flag; uint32_t script; int trainerType, movement; } templates[FR_MAX_EVENTS]; /* the map's people
                                                                                  and items as placed; hidden while their flag is
                                                                                  set; trainerType: nonzero for trainers;
                                                                                  movement: how they move (frStanding) */
    struct { int x, y, localId; } live[64];                               /* who's there now, not counting the player; the game
                                                                             only spawns people near the camera */
    struct { int x, y, kind; uint32_t script; } signs[FR_MAX_EVENTS];     /* things you face and press A at (signs, PCs); kind 1:
                                                                             only from below; 7: a hidden item */
} FRMap;
bool frMap(FR *fr, FRMap *map);
bool frSomeoneAt(FR *fr, int group, int num, int x, int y); /* someone or something live on that tile (a person, a boulder
                                                               where it's been pushed), that map being the one the player's on */
bool frMapAt(FR *fr, int group, int num, FRMap *map); /* any map as the ROM lays it out: no one live, and nothing the
                                                          game has changed since */
void frMapOnLoad(FR *fr, FRMap *map, void (^tested)(int flag)); /* ...with its ON_LOAD script's tile changes made, as they'd be
                                                                  on arriving now (Silph's card-key doors); tested: each flag
                                                                  the script looks at */
enum { FR_GRASS = 0x02, FR_LEDGE_EAST = 0x38, FR_LEDGE_WEST = 0x39, FR_LEDGE_NORTH = 0x3A, FR_LEDGE_SOUTH = 0x3B }; /* behaviors: hop a ledge only its way */
enum { FR_WATERFALL = 0x13, /* climbed with Waterfall, facing up it from the water below */
       FR_ICE = 0x23,       /* slid along till something's in the way, or off it */
       FR_THIN_ICE = 0x26, FR_CRACKED_ICE = 0x27 }; /* thin ice cracks as you step on it; cracked, it gives way (Icefall Cave) */
/* Tiles whose edge is a wall on some sides (behaviors 0x30-0x37: a cliff's rim, a fence's end): the sides, as bits by the
   bot's directions (1 south, 2 north, 4 west, 8 east). Stepping from a tile one way needs that side of it open, and the
   other side of the tile stepped onto. */
static inline int frShutSides(int behavior) {
    static const int sides[8] = {8, 4, 2, 1, 2 | 8, 2 | 4, 1 | 8, 1 | 4};
    return behavior >= 0x30 && behavior <= 0x37 ? sides[behavior - 0x30] : 0;
}
static inline bool frCanStep(int fromBehavior, int toBehavior, int way) { /* way: 0 south, 1 north, 2 west, 3 east */
    static const int back[4] = {1, 0, 3, 2};
    return !(frShutSides(fromBehavior) >> way & 1) && !(frShutSides(toBehavior) >> back[way] & 1);
}
/* Spinning floor (the Rocket Hideout, Viridian Gym): stepping on it carries you its way (as the bot's directions: 0
   south, 1 north, 2 west, 3 east), turning on the next spinning tile, until a stop tile or something in the way.
   frSpinWay: -1 for any other tile. frSpinLanding: where a ride starting on (x, y) ends; blocked says what's in the way. */
enum { FR_SPIN_STOP = 0x58 };
static inline int frSpinWay(int behavior) { return behavior == 0x54 ? 3 : behavior == 0x55 ? 2 : behavior == 0x56 ? 1 : behavior == 0x57 ? 0 : -1; }
static inline void frSpinLanding(const FRMap *m, int x, int y, bool (^blocked)(int x, int y), int *lx, int *ly) {
    static const int dx[4] = {0, 0, -1, 1}, dy[4] = {1, -1, 0, 0};
    int way = frSpinWay(m->behavior[y * m->width + x]);
    for (int steps = 0; way >= 0 && steps < 256; steps++) {
        int nx = x + dx[way], ny = y + dy[way];
        if (nx < 0 || ny < 0 || nx >= m->width || ny >= m->height || blocked(nx, ny)) break;
        x = nx, y = ny;
        int behavior = m->behavior[y * m->width + x];
        if (behavior == FR_SPIN_STOP) break;
        if (frSpinWay(behavior) >= 0) way = frSpinWay(behavior);
    }
    *lx = x, *ly = y;
}
bool frSurfable(FR *fr, int behavior); /* water you'd need Surf for */
bool frCounter(FR *fr, int behavior);  /* a shop or Pokémon Center counter, which you can talk across */
bool frIsPC(FR *fr, int behavior);     /* a Pokémon Center's PC: face it and press A */

/* The world, from the map headers in ROM: any map's doors and edge connections, so routes can span maps.
   A map's label is its header's name in the decomp, such as "ViridianCity_Mart". */
enum { FR_SOUTH = 1, FR_NORTH, FR_WEST, FR_EAST }; /* connection directions */
typedef struct {
    bool edge;      /* walk off the map's edge (dir, with the neighbor starting at offset along it) or through a door (x, y) */
    int x, y, dir, offset, group, num;
    int warp;       /* a door's arrival: the destination's door with this index */
} FRExit;
int frExits(FR *fr, int group, int num, FRExit *out, int max); /* a door with group -1 leads back where you came from */
bool frDynamicWarp(FR *fr, int *group, int *num, int *x, int *y); /* ...which is here, arriving at (x, y) */
bool frMapSize(FR *fr, int group, int num, int *width, int *height);
const char *frMapLabel(FR *fr, int group, int num);
bool frFindMap(FR *fr, const char *label, int *group, int *num);
const char *frSymName(FR *fr, uint32_t address); /* the symbol at exactly that address, or NULL */

int frItemId(FR *fr, const char *name); /* by its in-game name, e.g. "OAK'S PARCEL"; -1 if none */
bool frHasItem(FR *fr, int item);
bool frFlag(FR *fr, int flag);         /* a story flag: */
int frVar(FR *fr, int var);            /* a story variable, 0x4000 and up */
enum { FR_FLAG_GOT_POKEMON = 0x828, FR_FLAG_GOT_POKEDEX = 0x829 };
int frItemCount(FR *fr, int item);     /* how many, over every bag pocket (quantities are stored encrypted) */
int frMoney(FR *fr);
int frCoins(FR *fr);  /* the Game Corner's coins */
bool frBagCursor(FR *fr, int *pocket, int *index); /* while the bag screen is open: the pocket (0 items, 1 key items,
                                                       2 Poké Balls) and the highlighted slot in it */
int frBagSlot(FR *fr, int pocket, int item);       /* where an item sits in a pocket, or -1 */
int frItemPrice(FR *fr, int item);

/* A Poké Mart's screens, read from the game's running tasks: BUY / SELL / SEE YA (row: its cursor), the list of what's
   for sale (row: its cursor), and the quantity box (quantity: what it shows). Messages and YES / NO in between count as
   none. SELL opens the bag (frBagCursor says where): picking an item there (item: which), how many (up to most), YES / NO
   to the price (row: its cursor), then "Turned over the X", which A or B closes; FR_SHOP_SELLING is the bag between those
   (a message printing, a pocket turning), where a press could land on the list and sell something else. TMs are sold from the TM Case
   (the Key Items pocket's, opened from the sell bag): its list (frMenu: FR_MENU_TM_CASE), how many (quantity up to most), YES / NO
   (row), the "Turned over" words (A closes them), and FR_SHOP_TM_BUSY for anything between (loading, a message printing). */
enum { FR_SHOP_NONE, FR_SHOP_MENU, FR_SHOP_LIST, FR_SHOP_QUANTITY, FR_SHOP_SELL, FR_SHOP_SELL_QUANTITY, FR_SHOP_SELL_YES_NO, FR_SHOP_SOLD, FR_SHOP_SELLING,
       FR_SHOP_TM_LIST, FR_SHOP_TM_QUANTITY, FR_SHOP_TM_YES_NO, FR_SHOP_TM_SOLD, FR_SHOP_TM_BUSY };
typedef struct {
    int phase, row, quantity;
    int itemCount, items[16];
    int item, most;
    bool buying; /* the Buy screen is up (CB2_BuyMenu), whatever it shows: the list, the quantity, the YES / NO to the price, the thanks */
} FRShop;
int frShop(FR *fr, FRShop *shop); /* the phase */

/* Fishing, from the field task the rod starts: its step, -1 when not fishing. While FR_FISH_DOTS come and go, A reels in
   nothing. Then one cast in two has a bite, which goes straight on to FR_FISH_HOOKED and the battle (no timing to it,
   as traced: nothing ever got away); otherwise 14 and 15 put the rod away, A closing the message. */
enum { FR_FISH_DOTS = 4, FR_FISH_HOOKED = 9 };
int frFishing(FR *fr);
/* The Game Corner's slot machine, while it's up: what it's waiting for. FR_SLOTS_BET: a bet (DOWN puts in a coin; the third
   spins by itself), or A to spin (bet: coins in already), or B to quit; FR_SLOTS_REEL: A stops a reel (reel: which, 0-2, left
   to right); FR_SLOTS_QUIT: "Quit playing?" YES / NO (row: its cursor, 0 YES; YES hands back the bet); FR_SLOTS_HELP: the help
   screen (RIGHT opens it), which only LEFT closes; FR_SLOTS_OUT: out of coins, any key leaves. FR_SLOTS_BUSY is anything
   else: the screen fading, reels starting or stopping, a win counting out (payout: what's left of it). Each play is one of
   six machines by chance (GetRandomSlotMachineId), whichever it's sat at. R, the game's bet-three, did nothing in tests. */
enum { FR_SLOTS_NONE, FR_SLOTS_BUSY, FR_SLOTS_BET, FR_SLOTS_REEL, FR_SLOTS_QUIT, FR_SLOTS_HELP, FR_SLOTS_OUT };
typedef struct { int phase, bet, reel, row, payout; } FRSlots;
int frSlots(FR *fr, FRSlots *out);
/* The way the player faces, as the bot's directions (0 south, 1 north, 2 west, 3 east): a rod used facing land only says
   "This isn't the time to use that!" */
int frFacing(FR *fr);

/* The Pokédex, by national number (the same as the species number for the first 251). */
int frNational(FR *fr, int species);
bool frOwned(FR *fr, int national);
bool frSeen(FR *fr, int national);
void frSpeciesName(FR *fr, int species, char out[13]);
bool frMonIcon(FR *fr, int species, int frame, uint32_t out[32 * 32]); /* its party-menu icon (two frames), 32 x 32,
                                                                          R, G, B, A bytes each, clear around it */

/* Species and moves, from the ROM's tables. */
typedef struct { int hp, attack, defense, speed, spAttack, spDefense, types[2], growth, catchRate, expYield, abilities[2]; } FRSpecies;
                                                                                    /* base stats; one of the two abilities */
bool frSpeciesInfo(FR *fr, int species, FRSpecies *out);
enum { FR_WATER_ABSORB = 11, FR_VOLT_ABSORB = 10, FR_FLASH_FIRE = 18, FR_WONDER_GUARD = 25, FR_LEVITATE = 26, FR_THICK_FAT = 47 }; /* abilities */
int frWeight(FR *fr, int species); /* the Pokédex's, in tenths of a kilogram (Low Kick hits heavier ones harder) */
typedef struct { int effect, power, type, accuracy, pp; char name[13]; int priority; } FRMove; /* priority: Quick Attack, ExtremeSpeed +1 */
bool frMoveInfo(FR *fr, int move, FRMove *out);
int frLearnset(FR *fr, int species, int moves[], int levels[], int max); /* what leveling up teaches it, in order */
int frEvolution(FR *fr, int species, int *into);   /* the level it evolves at by leveling up (into what), 0 if it doesn't */
/* The evolution scene playing (Task_EvolutionScene): the species evolving and what it becomes (the game's ids), its party slot,
   and whether B can stop it (a level's can); false with none */
bool frEvolvingMon(FR *fr, int *species, int *into, int *slot, bool *canStop);
bool frGiverHidden(FR *fr, int map, uint32_t script); /* the person (or ball) of that script on that map hidden by its flag: taken, gone */
int frEvolutionLearner(FR *fr, int *move); /* the scene's learner (a party slot) and the move it's learning: -1 outside the scene */
int frEvolutionState(FR *fr); /* its state (0-22), -1 with none: B stops the evolution in state 8 only (the two sprites cycling), not after */
uint32_t frExperience(FR *fr, int growth, int level); /* the total EXP a Pokémon of that growth rate has at that level */

/* The PC's 14 boxes of 30. */
typedef struct {
    int box, slot, speciesId, level, moves[4];
    char species[13];
} FRStored;
int frStored(FR *fr, FRStored *out, int max); /* everyone stored, box by box */
int frBox(FR *fr);                            /* the box the PC opens on */
bool frStoredShiny(FR *fr, int box, int slot); /* that one in the PC is shiny (never swapped away) */
void frBoxCounts(FR *fr, int counts[14]);     /* how many places each box has taken: eggs too (frStored leaves them out) */
int frChosenBox(FR *fr);                      /* depositing: the box the chooser shows */

/* Wild encounters, from the ROM's tables: what lives where, and how often. FR_FISHING is every rod's slots at once;
   FR_OLD_ROD, FR_GOOD_ROD and FR_SUPER_ROD each rod's own (the odds a bite with it is this species). */
enum { FR_LAND, FR_WATER, FR_ROCK_SMASH, FR_FISHING, FR_OLD_ROD, FR_GOOD_ROD, FR_SUPER_ROD };
typedef struct {
    int species, minLevel, maxLevel, percent; /* the chance a given encounter there is this species */
} FRWild;
int frWild(FR *fr, int group, int num, int habitat, FRWild *out, int max); /* species merged; 0 if none */
int frWildRate(FR *fr, int group, int num, int habitat); /* the map's encounter rate there (a step meets one rate x 16 in 1600
                                                            times, about), 0 if none */

/* A single battle, from memory. Battler 0 is yours, battler 1 the opponent's. */
enum { FR_WATCHING, FR_CHOOSE_ACTION, FR_CHOOSE_MOVE, FR_LEARN_MOVE, FR_STOP_LEARNING, FR_CHOOSE_TARGET, FR_YES_NO }; /* learning: "Make
                                   it forget another move?" and "Stop learning it?"; target: which foe (doubles); YES / NO: a
                                   trainer's about to send out the next ("Will RED change POKéMON?"), or yours fainted in a wild
                                   battle ("Use next POKéMON?") */
typedef struct {
    char name[11];
    int species, level, hp, maxHp, attack, defense, speed, spAttack, spDefense, types[2];
    int stages[8];                                     /* stat stages, 6 = unchanged: HP, Atk, Def, Speed, SpAtk, SpDef, Acc, Evasion */
    int moves[4], pp[4], power[4], moveType[4], accuracy[4];
    char moveNames[4][13];
    int disabled; /* a move Disable has shut off, 0 if none */
    uint32_t status, status2; /* see frBattlerStatus; status2's bits 0-2: turns of confusion left */
    int ability;              /* FR_LEVITATE...: the ones that make a move do nothing, or less */
} FRBattler;
typedef struct {
    bool active, trainer, doubles; /* doubles: mon[0] is whichever of yours is choosing, mon[1] the first of theirs standing */
    bool ghost;                    /* Pokémon Tower's ghosts: without the Silph Scope, nothing works on them */
    bool once;                     /* a wild battle that won't come again: a legendary, Snorlax, the Power Plant's Electrode */
    bool safari;                   /* the Safari Zone's: the menu is BALL, BAIT, ROCK, RUN (in FIGHT, BAG, POKéMON, RUN's places) */
    int eating;                    /* ...turns the bait has left; */
    bool fleeing;                  /* ...and the wild one has already chosen to run once this turn's done */
    int phase;                    /* what the game is waiting for: FR_CHOOSE_ACTION (FIGHT, BAG...), FR_CHOOSE_MOVE, or nothing */
    int actionCursor, moveCursor; /* 0 1 / 2 3, left to right then top to bottom */
    int outcome;                  /* 1 won, 2 lost, 0 not over */
    int yesNoCursor, foeNext;     /* FR_YES_NO: its cursor (0 YES), and the party slot of theirs about to come out */
    int turn;                     /* turns so far (gBattleResults.battleTurnCounter, a byte) */
    FRBattler mon[2];
    int partySlot, foeSlot;       /* yours: its party slot; and the foe's in its party (while the battle's party screen is
                                     open, the game keeps the party in that screen's order instead: the one out first) */
} FRBattle;
bool frBattle(FR *fr, FRBattle *battle); /* false outside a battle, or with a menu up over one (the battlers are still read) */
int frLearner(FR *fr, int *move);        /* a level-up's new move in battle: the party slot learning it, and the move */
int frPartyCursor(FR *fr); /* while the party screen is open: the highlighted slot */
int frEncounterType(FR *fr, int group, int num, int x, int y); /* where wild Pokémon turn up, by the tile's metatile
                                                                  (as the ROM lays it out): 1 land (tall grass, a cave's
                                                                  floor), 2 water, 0 none */
bool frBattlerSeeded(FR *fr, int battler);    /* Leech Seed's on it */
uint32_t frBattlerStatus(FR *fr, int battler); /* its status: sleep turns left in bits 0-2, then poison, burn, freeze,
                                                  paralysis, bad poison (bits 3-7) */

/* The menus the bot works through, by which is up: */
enum {
    FR_MENU_NONE,
    FR_MENU_START,         /* START's menu: items are FR_START_... in order */
    FR_MENU_PARTY,         /* the party screen, choosing a Pokémon (cursor: its slot); battle: from a battle */
    FR_MENU_PARTY_ACTIONS, /* ...and what to do with it: items are FR_ACTION_... */
    FR_MENU_CHOICE,        /* a script's list of choices ("Which PC should be accessed?") */
    FR_MENU_PC,            /* the storage system's: WITHDRAW, DEPOSIT, MOVE, MOVE ITEMS, SEE YA! */
    FR_MENU_BOXES,         /* the box screen: area 0 the box (cursor: its slot, 6 across), 1 the party (cursor: its slot) */
    FR_MENU_BOX_ACTIONS,   /* a Pokémon picked there: STORE or WITHDRAW, SUMMARY, MARK, RELEASE, CANCEL */
    FR_MENU_BOX_DEPOSIT,   /* "Deposit in which BOX?" */
    FR_MENU_BOX_EXIT,      /* "Continue BOX operations?" YES / NO */
    FR_MENU_FORGET_MOVE,   /* picking a move to forget (cursor 4: the new one) */
    FR_MENU_BAG,           /* the bag (frBagCursor says where) */
    FR_MENU_ITEM_ACTIONS,  /* an item picked in it, from the field: USE first */
    FR_MENU_TM_CASE,       /* the TM Case's list (HMs first, then TMs, by number) */
    FR_MENU_TM_ACTIONS,    /* a TM or HM picked there: USE, GIVE, EXIT */
    FR_MENU_REPLACE_MOVE,  /* teaching one: "Should a move be deleted and replaced with X?" YES / NO */
    FR_MENU_OPTIONS,       /* the Options screen (START, OPTION): the cursor its row (0 TEXT SPEED, 1 BATTLE SCENE, 2 BATTLE STYLE, 3 SOUND, 4 BUTTON
                              MODE, 5 FRAME, 6 CANCEL), items[0-5] each one's setting as it stands there (text speed 0 slow, 1 mid, 2 fast;
                              battle scene 1 off; battle style 1 set; sound 1 stereo): saved when it's left */
};
enum { FR_START_POKEDEX, FR_START_POKEMON, FR_START_BAG, FR_START_PLAYER, FR_START_SAVE, FR_START_OPTION, FR_START_EXIT }; /* START menu items */
/* The game's saved options (SaveBlock2): text speed (0 slow, 1 mid, 2 fast), battle scene off, battle style set. False if they
   can't be read (the save block's pointer mid-change). */
bool frOptions(FR *fr, int *textSpeed, bool *sceneOff, bool *styleSet);
void frSetOptions(FR *fr, int textSpeed, bool sceneOff); /* for tests: written in, as bot.c's Options screen would leave them */
bool frCanLearnTM(FR *fr, int species, int tm); /* tm: 0 for TM01 ... 49 for TM50, 50 for HM01 ... */
enum { FR_ACTION_SUMMARY, FR_ACTION_SWITCH, FR_ACTION_CANCEL,     /* party actions; field moves from MENU_FIELD_MOVES (18) on, */
       FR_ACTION_FLY = 18 + 2 };                                  /* in the game's order (Flash, Cut, Fly...) */
typedef struct {
    int menu, cursor, count, items[9];
    int area;    /* the box screen's */
    bool battle;    /* the party screen (up whether or not one of these is): opened in a battle */
    bool switching; /* ...SWITCH is picked: the cursor is choosing who to swap with */
} FRMenu;
int frMenu(FR *fr, FRMenu *out); /* returns the menu */
void frMenuCursor(FR *fr, int *cursor, int *count); /* the standard menu's (sMenu): its highlighted row and how many rows, for
                                                        menus no task names (an elevator's floors) */
int frEnemyParty(FR *fr, FRMon out[6]); /* in battle: the other side's whole team; returns how many */

/* Trainers, by their id in gTrainers (a trainer's object runs a script with a trainerbattle command naming it). */
int frTrainerId(FR *fr, uint32_t script);              /* -1 if the script starts no trainer battle (its trainerbattle command) */
int frScriptTrainer(FR *fr, uint32_t script); /* the trainer a script would battle now, following its branches on the game's
                                                 flags and vars as they stand (a rival's, by your starter); -1 if none */
bool frScriptCalls(FR *fr, uint32_t script, uint32_t routine); /* ...would call that routine (an in-game trade's DoInGameTrade: not once it's done) */
bool frScriptGives(FR *fr, uint32_t script); /* ...would hand over a Pokémon now (givemon: a gift not yet taken; follows the same branches) */
int frScriptWild(FR *fr, uint32_t script, int *level); /* ...the species it would start a scripted wild battle with (Snorlax's,
                                                          once woken), 0 if none */
/* Every command a script could reach, down every branch whatever the game's flags say (not as it would run now): each
   one's address and opcode, once. For reading what a script can do (give a Pokémon, open a shop). */
void frScriptEach(FR *fr, uint32_t script, void (^visit)(uint32_t a, int op));
int frMapScripts(FR *fr, int group, int num, uint32_t *out, int max); /* a map's own scripts (its header's: on load, on
                                                                         frame...), for frScriptEach */
void frTrainerName(FR *fr, int trainer, char out[32]); /* "BUG CATCHER RICK" */
bool frTrainerBeaten(FR *fr, int trainer);
bool frTrainerDouble(FR *fr, int trainer); /* a double battle (two of theirs out at once, and two of yours) */
int frTrainerParty(FR *fr, int trainer, int species[6], int levels[6]); /* their team, as the game data has it */
typedef struct { int species, level, iv, moves[4]; } FRTrainerMon; /* iv: 0-31, for every stat */
int frTrainerTeam(FR *fr, int trainer, FRTrainerMon out[6]);   /* ...with their moves */
int frTrainerItems(FR *fr, int trainer, int items[4]);         /* the items they use in battle (Potions...) */
int frOpponent(FR *fr);                                /* in a trainer battle: whose */
int frScriptItem(FR *fr, uint32_t script);             /* an item ball's item, -1 if the script isn't one */
void frItemName(FR *fr, int item, char out[16]);
void frSeed(FR *fr, uint32_t seed);                    /* the game's random number state: runs from one save diverge */
double frTypeEffect(FR *fr, int moveType, int type1, int type2); /* 0, 0.25 ... 4 */
const char *frTypeName(FR *fr, int type);

/* A new game, from power-on with the cartridge's save wiped, to the bedroom; each runs after every press. The player is
   a boy named `name` (capitals; NULL: the game's own pick), the rival the first name the game offers. The trainer ID's
   low half is a timer read as the naming keyboard closes (SeedRngAndSetTrainerId), so `wait` frames there make another
   trainer (up to 1,024 of them). */
bool frBootNewGame(FR *fr, int maxFrames, int wait, const char *name, void (*each)(FR *, void *), void *context);
struct mCore *frCore(FR *fr);                     /* its mGBA core, for joining two with a link cable (link.h) */
void frRan(FR *fr, int frames);                   /* ...and frames it ran that way, for frFrames */
bool frSaveState(FR *fr, const char *path);
bool frLoadState(FR *fr, const char *path);
void *frStateBytes(FR *fr, size_t *size);        /* a save's bytes, kept in memory (free them); written out as they are,
                                                     they load like any save */
bool frScreenshot(FR *fr, const char *path);      /* PNG */

/* An animated GIF of the screen, one frame per frGifAdd. */
typedef struct FRGif FRGif;
FRGif *frGifOpen(const char *path, int scale);
void frGifAdd(FRGif *gif, FR *fr, double delay);
bool frGifClose(FRGif *gif);

/* For the stats recorder (stats.c): reads only, cheap enough to make every few frames. */
uint32_t frGameStat(FR *fr, int stat); /* the game's own counters, its GAME_STAT_* (0-51): 5 steps, 7 battles (8 wild, 9
                                          trainers), 10 Hall of Fame entries, 11 captures, 15 Pokémon Center visits, 43 ledges */
int frMapNow(FR *fr, int *x, int *y);  /* where the player is: group << 8 | num (-1 while the save block isn't there), and
                                          the tile (x and y may be NULL) */
enum { FR_SCREEN_OTHER, FR_SCREEN_FIELD, FR_SCREEN_BATTLE, FR_SCREEN_EVOLVING, FR_SCREEN_WHITEOUT };
int frScreen(FR *fr);                  /* which the game is on, by gMain.callback2 (the bag or party screen in a battle: other) */
int frBattleOutcome(FR *fr);           /* the last battle's: 1 won, 2 lost, 4 ran, 7 caught it... (kept till the next) */
uint32_t frPlaySeconds(FR *fr);        /* the game's clock */
uint32_t frTrainerIdNumber(FR *fr);    /* the player's (full, secret half too): a Pokémon with another came by trade */
void frDexFlags(FR *fr, uint8_t owned[49], uint8_t seen[49]); /* the Pokédex's bits, from national number 1 */
int frBagCounts(FR *fr, uint16_t counts[400]); /* each item's count over every pocket, by item id; returns the total */
int frItemPocket(FR *fr, int item);    /* 1 items, 2 key items, 3 Poké Balls, 4 TMs and HMs, 5 berries */
typedef struct {
    uint32_t personality, otId, exp;
    int speciesId, item, level, hp, maxHp, moves[4];
    int metLocation, metLevel, ball; /* where it was met (a map section), its level then (0: hatched), its ball (an item id) */
    bool egg;
    char nickname[11];
    int friendship; /* an egg's: the egg cycles left (256 steps each) till it hatches */
} FRMonData;
bool frPartyData(FR *fr, int slot, FRMonData *out); /* false if no one's there */
bool frEnemyData(FR *fr, int slot, FRMonData *out); /* the other side's, in a battle */
int frStoredData(FR *fr, FRMonData *out, int max);  /* everyone in the PC, eggs left out (level from their EXP) */
static inline bool frShiny(uint32_t personality, uint32_t otId) {
    return ((otId >> 16) ^ (otId & 0xFFFF) ^ (personality >> 16) ^ (personality & 0xFFFF)) < 8;
}
/* The Day Care (Four Island's; Route 5's keeps one of its own elsewhere): the two it's raising (species 0: an empty place),
   the steps each has walked there, its level now (a step's a point of EXP) and her fee to take it back (₽100, and ₽100 a
   level it's grown there), and whether an egg's waiting with the old man outside (FLAG_PENDING_DAYCARE_EGG). */
typedef struct { int species[2]; uint32_t personality[2], steps[2]; int level[2], fee[2]; bool egg; } FRDaycare;
bool frDaycare(FR *fr, FRDaycare *out);
/* A script on the field waiting on its YES / NO box (msgbox ..., MSGBOX_YESNO): the question's text (frSymName names it:
   "DayCare_Text_DoYouWantEgg"), 0 when no such box is up. */
uint32_t frYesNoText(FR *fr);
int frListRow(FR *fr); /* a list menu's row (the Day Care's level menu, the TM Case), -1 if none is up */
void frMapSectionName(FR *fr, int section, char out[24]); /* a met location: "ROUTE 12", "MT. MOON" */
int frMapSection(FR *fr, int group, int num);              /* the map's section (where it is on the town map), -1 if none */
int frMapType(FR *fr, int group, int num);                 /* 1 town, 2 city, 3 route, 6 ocean route (outdoors: Fly works), 8 inside */
bool frRegionCell(FR *fr, int section, int *x, int *y);    /* a section's cell on Kanto's town map (22 by 15), the first found */
bool frFlyCursor(FR *fr, int *x, int *y);                  /* the fly map's cursor, while it's up */
int frWorldMapFlag(FR *fr, int group, int num);            /* the flag a town sets on arriving (setworldmapflag): flying there
                                                              is open once it's set; -1 if it sets none */
int frBattlerHp(FR *fr, int battler);   /* in a battle: 0 and 2 yours, 1 and 3 theirs */
int frBattlerSpecies(FR *fr, int battler, int *level);
void frPartyHp(FR *fr, int *hp, int *maxHp); /* the party's, summed */
int frBattlerSlot(FR *fr, int battler); /* ...its party slot */
int frBattleAttacker(FR *fr);           /* ...the battler whose move (or its effect) is playing out */
int frBattleTurns(FR *fr);              /* ...turns so far */
bool frRunFailed(FR *fr);               /* ..."Can't escape!" is up */
