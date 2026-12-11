// living.h: the living dex. After its Hall of Fame and the Pokédex's Kanto 150, a game keeps one Pokémon of every Kanto species
// (Mew's an event's) in its party or PC: caught, hatched at the Day Care, raised and evolved, each stage its own Pokémon, one
// of each. The Pokédex goal could be met by a loan that went back; this can't, so each game makes its own, and only what it
// can't (the other version's, the other starters, a trade that evolves) comes from another run, one for one, kept.
//
// The plan is a count of specimens per species: how many a game should end with (one, and one more for each evolution made from
// it, which uses one up), how many it holds, and how the rest are got, the cheapest way (the odds of a wild one open now, an
// egg of its family, raising or evolving the one before, a seed from another run, a one-off). It's worked out from what's held
// and what's open, every few seconds: nothing in it is remembered, so a restart picks up where the game is.
#pragma once
#include "dex.h"

enum { LV_NONE, LV_CATCH, LV_HATCH, LV_EVOLVE, LV_SEED, LV_ONEOFF, LV_GONE }; /* how a species' missing specimens are got (LV_GONE: no way left in this
                                                                               game: a legendary knocked out, a gift given to someone else) */

typedef struct {
    int16_t held[DEX_SPECIES];  /* held now: the party's (not eggs), the PC's, and a Day Care parent that's away for an egg (not its Ditto) */
    int16_t need[DEX_SPECIES];  /* 1 for each of Kanto's 150 */
    int16_t keep[DEX_SPECIES];  /* to end with: the one, one for each specimen the plan evolves into a child, and ext: the ones for other runs */
    uint8_t ext[DEX_SPECIES];   /* kept for other runs that want a seed of it (dexFleetDemand): what a swap gives, once made */
    int16_t make[DEX_SPECIES];  /* still to get: keep over held */
    int16_t from[DEX_SPECIES];  /* LV_EVOLVE: the species evolved from; LV_HATCH: a family member held to breed from */
    uint8_t how[DEX_SPECIES];   /* LV_...: how the make are got (0 where none are to get) */
    int missing, have;          /* of the 150: none held, and one or more held */
} Living;

bool livingOn(FR *fr); /* after the Hall of Fame, the Kanto 150 in the Pokédex, and not turned off (FR_LIVING=0) */
void livingHeld(FR *fr, int held[DEX_SPECIES]); /* by national number: what a game holds, as Living.held */
/* The plan for what's held (national numbers), the best odds each species has in the wild open now (percent, 0 for none) and the one-off
   ways to one (a gift not yet given, a battle not yet fought, an in-game trade not yet done, a fossil, a prize): 1 open now, 2 waiting on
   something to open, 0 none. */
void livingPlan(const DexTable *t, const int held[DEX_SPECIES], const uint8_t wild[DEX_SPECIES], const uint8_t oneOff[DEX_SPECIES], const uint8_t ext[DEX_SPECIES],
                Living *out);
void livingStore(FR *fr, const Living *plan); /* the plan dex.c has just worked out (it has the one-off ways), as this run's now */
const Living *livingNow(FR *fr);              /* this run's, kept per thread: dexNow's, redone as what's held changes or every few seconds */
/* A specimen of `from` may evolve into `into` now: it'd leave `from` with another to spare, and `into` still to get (or not needed:
   a Gen 2 baby's material). The game's evolution scene asks (B stops a level's), the raise and stone jobs ask first. */
bool livingAllows(FR *fr, int from, int into);
bool livingSpare(FR *fr, int national); /* holds one more than it needs (and the plan's evolutions and the other runs' seeds): it can be used up or given */
bool livingWants(FR *fr, int from, int into); /* the plan evolves a spare `from` into `into`, one it's still to get (a trade's Kadabra, an Alakazam to make) */
int livingGive(FR *fr, int national); /* how many of a species it could give away now: held over what it needs, its evolutions use and the seeds kept for others */
/* What a spare of `from` should be made into now (the plan's LV_EVOLVE for a child of it, one still to get), 0 for none. */
int livingMakes(FR *fr, int from);
void livingForget(FR *fr);
/* A line for a log or a viewer: how many of the 150 are held, and what the plan's after (catch, hatch, evolve, seed). */
void livingSummary(FR *fr, char *out, size_t size);
