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

/* Team against team: theirs played out against ours, a duel at a time, HP and PP carried over, theirs coming out as the
   game's AI sends them and ours as the plan answers them (see team.c). Ready: ours win, none of ours goes down, and each
   answer still has TEAM_SPARE of its HP when its foe's down. */
enum { TEAM_SPARE_PERCENT = 25 };
#define TEAM_SPARE (TEAM_SPARE_PERCENT / 100.0)
typedef struct {
    bool win, ready;
    int lead;          /* who of ours to have out now (a party slot), -1 if none */
    int answer[6];     /* for each of theirs (party slot): who of ours takes it down, -1 if none does */
    double left[6];    /* ours: HP left at the end, a fraction (0: down) */
    double margin;     /* the least HP (a fraction) an answer had left when its foe went down */
    int fainted;       /* ours that go down */
    double score;      /* 100 and up: a win, by who's left and their HP; under: how much of theirs went down */
} TeamPlan;
bool teamPlan(FR *fr, const FRState *s, int trainer, TeamPlan *out); /* before the fight: the party as it stands against
                                                                        their team; returns ready */
/* Mid-fight (or for tests): both sides as battlers; out0, out1: who's out on each side (-1: none; theirs next is then the
   AI's pick). mode: TEAM_FREE, anyone of ours can come in without being hit (theirs just fainted, or ours did); TEAM_SWITCH,
   the one out stays or someone else comes in and takes their hit; TEAM_STAY, the one out stays. lead and answer are
   indexes into ours. */
enum { TEAM_FREE, TEAM_SWITCH, TEAM_STAY };
void teamPlanAgainst(FR *fr, const FRBattler *ours, int n, const FRBattler *theirs, int m, int trainer, int out0, int out1, int mode, TeamPlan *out);
void teamBattler(FR *fr, const FRMon *mon, FRBattler *out); /* a party Pokémon as a battler: its own stats, HP, PP, status */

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
