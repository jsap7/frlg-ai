// dex.h: the Pokédex plan. A whole-game table of where each species comes from, read from the ROM: every encounter
// table (grass and caves, surfing, the three rods, Rock Smash), the gifts and one-off battles in the maps' scripts,
// in-game trades and what they want, fossils, the Game Corner's prizes, evolutions of every kind and breeding families,
// each source with what opens it. From the table and the game as it stands, a plan per species: catch it now, hunt it,
// or leave it for later and say how it'll be got.
//
// The rule (the user's): catch now what's over 10% somewhere open, or what a trade or the team needs. One at 10% or
// lower waits if it can be got later some other way (a better place further on, a gift, raising one, breeding at Four
// Island, a trade from another run); one whose family has no way in but rare encounters is hunted, where the odds are best
// (now, if what's open is within 2/3 of the best there is). That's after the Hall of Fame: before it nothing's caught for the
// Pokédex, only what the team wants (`team`: bot.c's storyCatch, an HM's learner); the rest shows as later.
#pragma once
#include "fr.h"
#include <stddef.h>

enum { DEX_KANTO = 151, DEX_SPECIES = 252 }; /* the plan covers Kanto's; the table, the first two generations (babies hatch
                                               from Kanto's: Pichu from Pikachu) */

/* How a species is got. The first six are wild encounters. */
enum {
    DEX_GRASS, DEX_SURF, DEX_OLD_ROD, DEX_GOOD_ROD, DEX_SUPER_ROD, DEX_ROCK_SMASH,
    DEX_STARTER,  /* Oak's lab: one of three */
    DEX_GIFT,     /* someone hands it over (Eevee, Lapras, the Dojo's, the Magikarp salesman) */
    DEX_STATIC,   /* a one-off battle (Snorlax, the birds) */
    DEX_TRADE,    /* an in-game trade, for `from` */
    DEX_FOSSIL,   /* revived on Cinnabar from the item `param` */
    DEX_PRIZE,    /* the Game Corner's, for `param` coins */
    DEX_EVOLVE,   /* from `from`: `method` and `param` as the game has them (level, item...) */
    DEX_BREED,    /* hatched at Four Island's Day Care from `from` (with a Ditto), then raised */
    DEX_RUN,      /* traded from another run of this game (one of a choice it didn't make: a starter, a fossil) */
    DEX_VERSION,  /* traded from a run of the other game */
    DEX_HOWS
};
static inline bool dexWild(int how) { return how <= DEX_ROCK_SMASH; }

/* What opens a source, as bits, in story order: a source opens once it has all of its bits, so when it opens is its last.
   Badges, field moves the bot can use, key items, the Hall of Fame. */
enum {
    DEX_NEED_POKEDEX, DEX_NEED_BOULDER, DEX_NEED_CASCADE, DEX_NEED_CUT, DEX_NEED_OLD_ROD, DEX_NEED_THUNDER, DEX_NEED_BICYCLE,
    DEX_NEED_RAINBOW, DEX_NEED_COINS, DEX_NEED_SCOPE, DEX_NEED_FLUTE, DEX_NEED_GOOD_ROD, DEX_NEED_SUPER_ROD, DEX_NEED_SOUL,
    DEX_NEED_SURF, DEX_NEED_STRENGTH, DEX_NEED_TEA, DEX_NEED_MARSH, DEX_NEED_VOLCANO, DEX_NEED_TRI_PASS, DEX_NEED_ROCK_SMASH,
    DEX_NEED_EARTH, DEX_NEED_CHAMPION, DEX_NEED_RAINBOW_PASS, DEX_NEED_CAVE, DEX_NEEDS
};

typedef struct {
    uint8_t how, method;  /* DEX_GRASS...; for DEX_EVOLVE the game's method (4 level, 7 item, 5 trade, 1 friendship...) */
    uint8_t choice;       /* one of a set the game lets you take only one of: 1 the starters, 2 Mt. Moon's fossils, 3 the Dojo's */
    uint8_t percent;      /* wild: the chance an encounter there (a bite, for a rod) is this one */
    uint8_t minLevel, maxLevel;
    int16_t species, from, param; /* from: evolve, the species before; trade, the one they want; param: evolve's level or
                                     item, a fossil's item, a prize's coins */
    int16_t map;          /* group << 8 | num, -1 for none */
    uint32_t need;        /* 1 << DEX_NEED_... */
    uint32_t script;      /* a gift, a trade, a fossil: the script of whoever does it, on `map` (to talk to) */
} DexSource;

typedef struct {
    char game[12];        /* "FireRed" */
    int count;
    DexSource sources[4096];
    int16_t parent[DEX_SPECIES]; /* what each evolves from (0: nothing) */
    int16_t levelAt[DEX_SPECIES];/* ...at what level, if it's by leveling up (0: some other way) */
    int16_t egg[DEX_SPECIES];    /* what its eggs hatch as: its family's first */
    bool breeds[DEX_SPECIES];    /* can leave an egg at the Day Care (not in the Undiscovered group: legendaries, babies,
                                    Nidorina and Nidoqueen) */
    int16_t ditto;               /* Ditto's species: the partner for breeding */
    uint16_t wildFirst[43 << 8], wildCount[43 << 8]; /* each map's wild ones, a run of sources */
} DexTable;

const DexTable *dexTable(FR *fr); /* this game's, built the first time it's asked for (thread-safe) */
const DexTable *dexOther(FR *fr); /* the other game's (FireRed's for LeafGreen), from its ROM in this folder; NULL without */

/* The plan for one species. */
enum { DEX_OWNED, DEX_CATCH, DEX_HUNT, DEX_NEED, DEX_GET, DEX_LATER, DEX_NONE, DEX_ACTIONS };
/* CATCH: over 10% somewhere open; HUNT: rare, but its family's only way in, and the best odds are open now; NEED: rare,
   but a trade (or the team) needs one now; GET: open now another way (a gift, a trade, raising or evolving one); LATER:
   when `need` opens; NONE: no way in this game or by trade (Mew). */
typedef struct {
    uint8_t action, how, percent;
    uint8_t need;      /* LATER: the step it waits for, DEX_NEED_...; DEX_NEEDS when it's open now */
    int16_t map, from; /* where (wild, gift...), and from what (evolve, breed, trade) */
    uint32_t script;   /* GET by a gift, a trade or a fossil: whom to talk to there */
    int16_t param;     /* ...a fossil's item, a prize's coins */
    char text[80];     /* "Route 24 · grass 15%", "later: breed from Nidoking at Four Island (Rainbow Pass)" */
} DexEntry;

typedef struct {
    int counts[DEX_ACTIONS];   /* how many species are in each */
    DexEntry e[DEX_KANTO + 1]; /* by national number, 1-151 */
} DexPlan;

/* The plan as the game stands (`team`: species the team wants, by national number, or NULL). */
void dexPlan(FR *fr, const bool *team, DexPlan *out);
/* This run's current plan, kept per thread and redone as the game moves on (catches, badges, items) or every few seconds. */
const DexPlan *dexNow(FR *fr);
void dexTeam(const bool *team); /* what the team wants (`team` as for dexPlan), for this thread's plans from here on */
void dexFleet(const bool *owned); /* what the fleet's runs have between them (by national number): not hunted before the
                                     Hall of Fame (it comes by trade after), for this thread's plans from here on */
bool dexFleetHas(int national);   /* ...one of them */
int dexFleetCopies(int national); /* how many the other runs hold between them (0 while the fleet's cards aren't all in: see dexFleetKnown) */
bool dexFleetKnown(void);         /* every run's card is in: what the fleet holds is known */
bool dexHave(FR *fr, int national); /* a Pokémon of the species in hand: the living dex's (see living.h), else the Pokédex's caught */
/* ...and by national number: held, how many the other runs have that they could lend now (in the party, not eggs; or the PC,
   after the Hall of Fame; this run's own are counted as they stand); lack, a run past its Hall of Fame hasn't got it in its
   Pokédex (1: one of this game, 2: of the other); breeding, another run's breeding it (Bot.breedFor), first. For this
   thread's plans and dexBreed. */
void dexFleetHeld(const uint8_t *held, const uint8_t *lack, const bool *breeding);
void dexAside(const bool *aside); /* species set aside a while (by national number: bot.c's catchTry, tried long enough without a
                                     catch): not wanted till they're let go (the plan has them later), for this thread's plans */
void dexSlot(int slot); /* this thread's run's place in the fleet (0 for run 1; -1, as it starts, for none: a tool's game on its
                           own), for the sets a game lets a run take only one of (dexChoice) */
/* Of such a set (DexSource.choice: 2 Mt. Moon's fossils, 3 the Dojo's two), the one this run takes: by its slot, the set's
   species in turn by national number (runs 1, 3, 5 Omanyte's Helix Fossil and Hitmonlee, runs 2, 4, 6 Kabuto's Dome Fossil
   and Hitmonchan), so each game's runs have both to lend after the Hall of Fame (all six took the Dome, the nearer, and no
   game could have Omanyte); but the one the fleet lacks if it has the slot's. Its national number; 0 once the set's taken
   from, or to go by neither (no slot, and the fleet has none or both). */
int dexChoice(FR *fr, int choice);
/* After the Hall of Fame: a Kanto first form to hatch at Four Island's Day Care, 0 for none. One the fleet's short of: none
   held to lend (every one evolved: the starters' first forms, Omanyte, Dratini) while some run lacks it (this one, or one a
   loan from this one then fills), or too few for the evolutions of it the fleet still has to make, one each (an Eevee for
   Vaporeon, another for Flareon: see dexMustMake; and one to raise into each that levels up from it, where no run can spare
   one of the forms between: a second Bulbasaur for Ivysaur, the first kept for the runs that lack Bulbasaur). From a parent of its family this run holds (party, PC, or the Day Care
   itself) and a Ditto. A loan from a run that holds one beats breeding, and so does catching one this run lacks in the wild
   here (over 10%). parent: the parent's species (national); ditto: this run holds a Ditto (if not, the plan hunts one). After the
   Hall of Fame the plan wants two Dittos for each run, whatever there is to breed: one stays with the Day Care lady for every egg
   (never lent, and not counted on the fleet's cards: fleetCopies), the other's kept in the party or PC, where it counts. */
int dexBreed(FR *fr, int *parent, bool *ditto);
/* One the fleet has to make (by evolving one, or hatching one): no run holds one to lend, and this run lacks it, or a run past
   its Hall of Fame does. A stone goes on an Eevee for one of these first (Vaporeon, Flareon). */
bool dexMustMake(FR *fr, int national);
int dexMakes(FR *fr, int first); /* ...one of those a stone makes of the first form (Vaporeon for Eevee), 0 for none */
/* Keep it as it is (not evolved: no stone used on it, its evolution stopped, not raised, not lent where trading evolves it): a run
   (this one, or one past its Hall of Fame) lacks it, and the fleet holds no more than the one, to lend */
bool dexKeepOne(FR *fr, int national);
/* After the Hall of Fame, with the fleet's cards known: what this run makes for the fleet now, 0 for none. A Kanto species no run
   holds to lend while a run lacks it (a Champion, or this one), that this run can make here and now (how): DEX_PROVIDE_RAISE, a
   form before it this run holds and can spare (`from`: not the one kept for whoever lacks that), raised by leveling up (bot.c's
   raise); DEX_PROVIDE_CATCH, caught in the wild here (a spare, if its Pokédex has it); DEX_PROVIDE_CATCH_RAISE, the one before
   (`from`) caught here and raised. The plan wants what's to be caught for it. One at a time, and one run on each (the cards'
   claims: dexFleetProviding); the run holding the form before, or lacking it and after it already, takes it up first, then one
   with the fewest jobs of its own; given up after 90 game minutes with nothing to show, and left to the others a while. (Breeding
   makes the first forms raised: see dexBreed.) */
enum { DEX_PROVIDE_NONE, DEX_PROVIDE_RAISE, DEX_PROVIDE_CATCH, DEX_PROVIDE_CATCH_RAISE };
int dexProvide(FR *fr, int *from, int *how);
/* The living dex (living.h): how many other runs want a seed of each species (by national number, 0 for none), as their plans say, so this
   one makes spares of the ones it can, for the swaps that bring them. For this thread's plans. */
void dexFleetDemand(const uint8_t *demand);
void dexFleetProviding(const bool *providing); /* by national number: another run's making it (Bot.provideFor), its claim first */
int dexFamily(FR *fr, int national); /* the first of its evolution family (Charmander for Charizard) */
void dexForget(FR *fr); /* a new game: plan afresh */
static inline bool dexWanted(const DexPlan *p, int national) { /* to be caught now, by looking for it */
    return national > 0 && national <= DEX_KANTO && (p->e[national].action == DEX_CATCH || p->e[national].action == DEX_HUNT || p->e[national].action == DEX_NEED);
}
/* The wild ones wanted now at a map by a way of meeting them (DEX_GRASS, DEX_SURF, a rod...), as their summed odds,
   and their names. */
int dexWantedThere(FR *fr, int map, int how, char *names, size_t size);
/* The wild ones a map has by a way of meeting them that's open now (a rod held, Surf), wanted or not. */
int dexWildAt(FR *fr, int map, int how, FRWild *out, int max);
int dexOpenWild(FR *fr, int species, int *level); /* the best odds of meeting one somewhere open now (0: nowhere), and its
                                                    top level there */
void dexWildOdds(FR *fr, uint8_t odds[DEX_SPECIES]); /* ...for every species at once (percent, 0 for none) */
bool dexOpen(FR *fr, uint32_t need); /* everything that opens a source is open now */
/* A one-off battle's Pokémon (the person with that script on that map) no longer there, as seen from `here` (the player's
   map): fought or caught, or woken (Snorlax: gone whatever comes of it). The plan passes over one that's gone for another of
   its kind still waiting (Route 16's Snorlax). */
bool dexStaticGone(FR *fr, int map, uint32_t script, int here);
bool dexStaticLeft(FR *fr, int national, int here); /* a one-off battle of that species still on its map (the other Snorlax, the
                                                       other Electrode): one gone of two isn't the species gone */
const char *dexHowName(int how);     /* "grass", "Old Rod"... */
const char *dexNeedName(int need);   /* "the Poké Flute"... */
const char *dexActionName(int action); /* "caught", "catch", "hunt"... */
