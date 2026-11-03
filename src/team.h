// team.h: who should fight a trainer. Every Pokémon you have, in the party or the PC's open box, is played out against
// their team level by level, to find the level each would win at; the pick is whoever needs the least EXP to get there.
#pragma once
#include "fr.h"

typedef struct {
    bool found;
    int partySlot, box, boxSlot; /* where it is: a party slot, or (partySlot -1) a box and its slot there */
    int species, level, need;    /* what it is now, and the level it'd win at (plus the margin asked for) */
    uint32_t exp;                /* the EXP it still needs to get there */
    char name[13];
    int leadNeed;                /* the party's lead, for comparison: the level it'd need, 0 if it can't win */
} TeamPick;

/* margin: levels past the one it would just win at (a lesson from a loss). */
bool teamPick(FR *fr, int trainer, int margin, TeamPick *out);
int teamCandidates(FR *fr, int trainer, int margin, bool boxes, TeamPick *out, int max); /* everyone in the party (and,
                                                    boxes, the PC's open box): those who'd win by the EXP they need (found,
                                                    need), then the rest */

/* A party Pokémon (by species, level and moves, its stats estimated) against a battler: its strongest hit per turn, on
   average, and (taken) the battler's against it. */
double teamHit(FR *fr, int species, int level, const int moves[4], const FRBattler *foe, double *taken);

/* Raising one a level at a time from `level` to `to`, as the bot would: it evolves when its level says so and takes new
   moves by teamForget. Returns the species it ends as; moves are updated. */
int teamGrow(FR *fr, int species, int level, int moves[4], int to);
void teamWildMoves(FR *fr, int species, int level, int moves[4]); /* what one met wild knows: the last four it learned */

/* Learning a fifth move: which of the four to forget for it, or -1 to pass on it. */
int teamForget(FR *fr, int species, const int moves[4], int move);
bool teamHM(int move); /* an HM move: the game won't let it be forgotten */
bool teamRaisable(FR *fr, int species); /* a species that comes from leveling up one at hand (in the party or the PC's open
                                          box), by one or two evolutions: Haunter from a Gastly. No need to find it wild. */
double teamWorth(FR *fr, int species, int move); /* a move's worth to it: power x same-type bonus x accuracy, 0 if it doesn't hit */
