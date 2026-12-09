// team.h: the team against a trainer's. Their team is played out against the party, a duel at a time (teamPlan): who
// answers each of theirs, whether the team's ready, and if not, who should train and how far (teamTrainee). Also how the
// bot raises its Pokémon (which moves to keep, how they'd grow).
#pragma once
#include "fr.h"

typedef struct {
    bool found;
    int partySlot, box, boxSlot; /* where it is: a party slot, or (partySlot -1) a box and its slot there */
    int species, level, need;    /* what it is now, and the level it's wanted at */
    uint32_t exp;                /* the EXP it still needs to get there */
    char name[13];
    bool band;                   /* picked to keep the team together (furthest behind), not for the next fight */
} TeamPick;

/* Team against team: theirs played out against ours, a duel at a time, HP and PP carried over, theirs coming out as the
   game's AI sends them and ours as the plan answers them (see team.c). Ready: ours win, none of ours goes down, and each
   answer still has TEAM_SPARE of its HP when its foe's down (sizing up a fight to come, teamTrainee: and with luck against
   it, theirs hitting a third harder and ours a tenth softer, it still wins with no one down). */
enum { TEAM_SPARE_PERCENT = 25 };
#define TEAM_SPARE (TEAM_SPARE_PERCENT / 100.0)
#define TOUGH_SPARE 0.5 /* ...or against one that beat an earlier run (a lesson), half its HP */
typedef struct {
    bool win, ready;
    int lead;          /* who of ours to have out now (a party slot), -1 if none */
    int answer[6];     /* for each of theirs (party slot): who of ours takes it down, -1 if none does */
    double spare[6];   /* ...and the fraction of its HP it has left then */
    double left[6];    /* ours: HP left at the end, a fraction (0: down) */
    double margin;     /* the least HP (a fraction) an answer had left when its foe went down */
    int fainted;       /* ours that go down */
    double score;      /* 100 and up: a win, by who's left and their HP; under: how much of theirs went down */
} TeamPlan;
bool teamPlan(FR *fr, const FRState *s, int trainer, int cap, int lead, TeamPlan *out); /* before the fight: the party as it
                                                 stands against their team (lead: that party slot goes out first, -1 for the
                                                 plan's choice); returns ready. cap: see below */
/* Mid-fight (or for tests): both sides as battlers; out0, out1: who's out on each side (-1: none; theirs next is then the
   AI's pick). mode: TEAM_FREE, anyone of ours can come in without being hit (theirs just fainted, or ours did); TEAM_SWITCH,
   the one out stays or someone else comes in and takes their hit; TEAM_STAY, the one out stays. lead and answer are
   indexes into ours. cap: ours at that level or over count a third less for each of theirs they take down (their EXP
   would take them past it), so others take them where they can; 101 for any fight that has to be won (a gym's). bag:
   ours to heal with in this fight (HP each: 999 for all of it, 1999 a status cured too; strongest first), or none. */
enum { TEAM_FREE, TEAM_SWITCH, TEAM_STAY };
void teamPlanAgainst(FR *fr, const FRBattler *ours, int n, const FRBattler *theirs, int m, int trainer, int out0, int out1, int mode, int cap,
                     const int *bag, int bagCount, TeamPlan *out);
void teamBattler(FR *fr, const FRMon *mon, FRBattler *out); /* a party Pokémon as a battler: its own stats, HP, PP, status */

/* Who to train for a trainer's fight, and how far: of the party (as it'd stand healed), the one whose levels make the
   team plan ready for the least EXP, each raised as the bot would (teamGrow) up to `cap`: first those that can train
   themselves (teamFighting), as far as they can; only if none of them does it, those that can't (a Metapod: it leads,
   and whoever comes in for it shares the EXP, so it counts double). found: someone does it (need:
   the level; ready already: the lead, at its level); else partySlot is whoever comes closest, need as high as it goes. */
bool teamTrainee(FR *fr, const FRState *s, int trainer, int cap, int tough, TeamPick *out); /* tough: a species of theirs that beat
                                                                                         an earlier run (0: none) */
bool teamWins(FR *fr, const FRState *s, int trainer, int tough); /* the party, healed, beats them with no one down, if not with
                                                                   HP to spare (the bag's the margin) */
/* A run of fights with no Center between (the League): the least level, from the party's lowest up to `most`, that everyone
   under it raised to (as the bot would raise them) has the team plan beat each of them, healed, with no one down and each
   answer keeping `spare` of its HP (TOUGH_SPARE against tough[k], a species that beat an earlier run; 0 for none), with
   `bag` to heal with in each fight (as teamPlanAgainst's). `most` if none under it does. The team comes up together to
   it: no one carry. */
int teamFloor(FR *fr, const FRState *s, const int *trainers, const int *tough, int count, int most, double spare, const int *bag, int bagCount);
int teamAnswer(FR *fr, const FRMon *have, int count, int trainer, int foe, int cap); /* of what we have, who'd beat that one of
                                                    the trainer's (by species) one on one at the cap, best; -1 if no one */
/* What catching one would add for the fights ahead: each of `cands` (one met wild, as FRMon: species, level, moves) with the
   party, healed, everyone under `level` raised to it as the bot would (it too), against each of `trainers` (up to 4): the
   best of it in a free slot or in place of each of the party, less the party alone, summed over the trainers (gain[i]).
   The scale: a loss, 10 for each of theirs it takes down (by HP); a win, 100, +10 for HP to spare (the least an answer
   kept), -10 for each of ours down, +10 if it still wins with no one down when luck goes against it (as readiness has
   it). Returns the party's own. */
double teamCatchGain(FR *fr, const FRState *s, const FRMon *cands, int count, const int *trainers, int trainerCount, int level, double *gain);

/* The six to take on: of what we have (the party, then the PC's boxes, as FRMon: species, level, moves), those that make
   the strongest team against the trainers ahead (the next gym's leader, the rivals on the road there: up to 4) with
   everyone raised to the cap (the team plans' scores, summed), one at a time after: keep (one being raised, -1 for none),
   and someone who knows each of the field moves the way needs (hms). One of a species; the first inParty of have are the
   party's, who win a tie. keep: indexes into have that are in it whatever (keepCount of them: one being raised, the
   League's unique ones); barred: those that aren't, whatever (NULL: none). Returns how many (out: indexes into have). */
int teamChoose(FR *fr, const FRMon *have, int count, int inParty, const int *trainers, int trainerCount, int cap, const int *hms, int hmCount, const int *keep,
               int keepCount, const bool *barred, int out[6]);
/* The League's unique ones, chosen ahead (bot.c's planUnique): of what we have (as teamChoose's, the first inParty the
   party's; wild ones it could catch too), those with a family (family[i] > 0: free, no other run's), `want` of them (up to 3),
   a family once, that with the rest of the party (those stays[] keeps in, NULL for none, then its strongest) make a six that
   takes the least EXP to raise to the League's
   floor: the least level, up to `most`, at which that six beats each of `trainers` (the Elite Four and the Champion) with no
   one down, `bag` to heal with in each fight (as teamFloor's). Less each one's bonus, in thousands of EXP (more if it's planned
   already). Those to choose from: of the party's and the best of each other family alone at `level`, the 10 that do best with
   the party's strongest five. Returns how many (out: indexes into have); floor: that six's (most + 1 if it isn't ready even
   then). */
int teamUnique(FR *fr, const FRMon *have, int count, int inParty, const int *family, const double *bonus, const bool *stays, const int *trainers,
               int trainerCount, int level, int most, const int *bag, int bagCount, int want, int out[6], int *floor);

/* The EXP a party Pokémon (trainee: its slot) would get a frame, on average, leading in grass with those wild ones (FRWild,
   their odds) and that encounter rate, as the bot trains: it knocks out what it can in 3 turns without going down first,
   else whoever on the bench under the cap does it fastest comes in and they split the EXP (no one at the cap: it'd take
   them past it); steps between battles, turns, and trips to a Pokémon Center for the HP it all costs. 0 if there's nothing
   in it for it. */
double teamTrainRate(FR *fr, const FRState *s, int trainee, const FRWild *wild, int n, int rate, int cap);

/* A party Pokémon (by species, level and moves, its stats estimated) against a battler: its strongest hit per turn, on
   average, and (taken) the battler's against it. */
double teamHit(FR *fr, int species, int level, const int moves[4], const FRBattler *foe, double *taken);
int teamFighting(FR *fr, int species, int level, const int moves[4], int to); /* how far toward `to` it can train itself:
                          the highest level by which it still knocks things out on its own at each level, level - 1 if not now */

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
