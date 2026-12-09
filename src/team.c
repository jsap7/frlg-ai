// team.c: see team.h. Fights are played out on averages, team against team (teamPlan, below): crits, misses and stat
// moves aren't played out, so their hits count 10% harder than the average roll and a plan is only ready with HP to spare.
#include "team.h"
#include "bot.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

enum { MAX_CLIMB = 30 }; /* levels a trainee's tried at, at most (teamTrainee) */

/* A battler as the game would build it: IVs as given, no EVs, no stat changes. Of its species' two abilities, one that
   shrugs off a type (Levitate, Flash Fire...) if it might have it. */
static bool immune(int ability) {
    return ability == FR_LEVITATE || ability == FR_FLASH_FIRE || ability == FR_WATER_ABSORB || ability == FR_VOLT_ABSORB || ability == FR_THICK_FAT;
}

static void build(FR *fr, int species, int level, int iv, const int moves[4], FRBattler *out) {
    FRSpecies sp;
    memset(out, 0, sizeof *out);
    frSpeciesInfo(fr, species, &sp);
    out->species = species, out->level = level;
    int (^stat)(int) = ^int(int base) { return (2 * base + iv) * level / 100 + 5; };
    out->maxHp = out->hp = (2 * sp.hp + iv) * level / 100 + level + 10;
    out->attack = stat(sp.attack), out->defense = stat(sp.defense), out->speed = stat(sp.speed);
    out->spAttack = stat(sp.spAttack), out->spDefense = stat(sp.spDefense);
    out->types[0] = sp.types[0], out->types[1] = sp.types[1];
    out->ability = immune(sp.abilities[1]) ? sp.abilities[1] : sp.abilities[0];
    for (int s = 0; s < 8; s++) out->stages[s] = 6;
    for (int k = 0; k < 4; k++) {
        FRMove m;
        if (!moves[k] || !frMoveInfo(fr, moves[k], &m)) continue;
        out->moves[k] = moves[k], out->pp[k] = m.pp ? m.pp : 1;
        out->power[k] = m.power; /* 1: a set amount, or by level, weight... (see botExpectedDamage) */
        out->moveType[k] = m.type, out->accuracy[k] = m.accuracy;
        memcpy(out->moveNames[k], m.name, sizeof out->moveNames[k]);
    }
}

/* Its strongest hit, on average. */
static double strongest(FR *fr, const FRBattler *a, const FRBattler *b) {
    double best = 0;
    for (int k = 0; k < 4; k++) best = fmax(best, botExpectedDamage(fr, a, b, k));
    return best;
}

/* A move's worth, for keeping four: power x the same-type bonus x accuracy, as a turn's worth (botExpectedDamage's
   reckoning). One that hits for a set amount counts as a middling move (Night Shade's level is about a 65); moves that
   don't hit, or only work asleep, count 0, and Selfdestruct too: the bot doesn't throw one away. */
static double worth(FR *fr, int move, const FRSpecies *sp) {
    FRMove m;
    if (!frMoveInfo(fr, move, &m)) return 0;
    double power = m.power > 1 ? m.power : 0, per = 1;
    switch (m.effect) {
    case EFFECT_LEVEL_DAMAGE: power = 65; break;
    case EFFECT_PSYWAVE: power = 55; break;
    case EFFECT_SUPER_FANG: power = 50; break;
    case EFFECT_DRAGON_RAGE: power = 45; break;
    case EFFECT_SONICBOOM: power = 25; break;
    case EFFECT_LOW_KICK: power = 60; break;
    case EFFECT_MAGNITUDE: power = 71; break;
    case EFFECT_RETURN: power = 50; break;
    case EFFECT_MULTI_HIT: per = 3; break;
    case EFFECT_DOUBLE_HIT: case EFFECT_TWINEEDLE: per = 2; break;
    case EFFECT_RAZOR_WIND: case EFFECT_SKY_ATTACK: case EFFECT_SKULL_BASH: case EFFECT_SOLAR_BEAM: case EFFECT_SEMI_INVULNERABLE:
    case EFFECT_RECHARGE: case EFFECT_FUTURE_SIGHT: per = 0.5; break;
    case EFFECT_FOCUS_PUNCH: per = 0.3; break;
    case EFFECT_SNORE: case EFFECT_DREAM_EATER: case EFFECT_SPIT_UP: case EFFECT_EXPLOSION: case EFFECT_OHKO: return 0;
    }
    bool typeless = power > 1 && m.power <= 1 && m.effect != EFFECT_LOW_KICK && m.effect != EFFECT_MAGNITUDE && m.effect != EFFECT_RETURN;
    return power * per * (!typeless && (m.type == sp->types[0] || m.type == sp->types[1]) ? 1.5 : 1) * (m.accuracy ? m.accuracy : 100) / 100.0;
}

/* HM moves: the game won't let them be forgotten ("HM moves can't be forgotten now"), and they're needed in the field. */
bool teamHM(int move) {
    static const int moves[] = {15, 19, 57, 70, 127, 148, 249, 291}; /* Cut, Fly, Surf, Strength, Waterfall, Flash, Rock Smash, Dive */
    for (int i = 0; i < 8; i++)
        if (move == moves[i]) return true;
    return false;
}

/* A move that doesn't hit goes first; then one of the new move's own type, if it's weaker; then the weakest, if the
   new one's stronger. Never an HM move. */
int teamForget(FR *fr, int species, const int moves[4], int move) {
    FRSpecies sp;
    FRMove learn, m;
    frSpeciesInfo(fr, species, &sp);
    double gain = worth(fr, move, &sp);
    if (!frMoveInfo(fr, move, &learn) || gain <= 0) return -1;
    int weakest = -1;
    for (int k = 0; k < 4; k++)
        if (moves[k] == move) return -1;
    for (int k = 0; k < 4; k++)
        if (!teamHM(moves[k]) && !worth(fr, moves[k], &sp)) return k;
    for (int k = 0; k < 4; k++)
        if (!teamHM(moves[k]) && frMoveInfo(fr, moves[k], &m) && m.type == learn.type) return worth(fr, moves[k], &sp) < gain ? k : -1;
    for (int k = 0; k < 4; k++)
        if (!teamHM(moves[k]) && (weakest < 0 || worth(fr, moves[k], &sp) < worth(fr, moves[weakest], &sp))) weakest = k;
    return weakest >= 0 && worth(fr, moves[weakest], &sp) < gain ? weakest : -1;
}

/* Reaching level `at`: it evolves if its level says so, then learns what that level teaches (a free slot, else in place
   of what teamForget picks). Returns the species it is now. */
static int levelUp(FR *fr, int species, int at, int moves[4]) {
    int into, evolves = frEvolution(fr, species, &into);
    if (evolves && at >= evolves) species = into;
    int learn[64], levels[64], total = frLearnset(fr, species, learn, levels, 64);
    for (int i = 0; i < total; i++) {
        bool has = false;
        int free = -1;
        for (int k = 0; k < 4; k++) has |= moves[k] == learn[i], free = free < 0 && !moves[k] ? k : free;
        if (levels[i] != at || has) continue;
        if (free >= 0) moves[free] = learn[i];
        else {
            int forget = teamForget(fr, species, moves, learn[i]);
            if (forget >= 0) moves[forget] = learn[i];
        }
    }
    return species;
}

int teamGrow(FR *fr, int species, int level, int moves[4], int to) {
    for (int at = level + 1; at <= to && at <= 100; at++) species = levelUp(fr, species, at, moves);
    return species;
}

void teamWildMoves(FR *fr, int species, int level, int moves[4]) {
    int learn[64], levels[64], total = frLearnset(fr, species, learn, levels, 64), known = 0;
    memset(moves, 0, 4 * sizeof *moves);
    for (int i = 0; i < total && levels[i] <= level; i++) {
        bool has = false;
        for (int k = 0; k < known; k++) has |= moves[k] == learn[i];
        if (has) continue;
        if (known == 4) memmove(moves, moves + 1, 3 * sizeof *moves), known = 3;
        moves[known++] = learn[i];
    }
}

/* What evolves into what by leveling (built once), and which species are at hand: in the party or the box the PC opens
   on (looked at once a game second). */
static _Thread_local FR *raiseFor;
static _Thread_local int previous[412];
static _Thread_local long raiseAt;
static _Thread_local uint8_t atHand[412];

bool teamRaisable(FR *fr, int species) {
    if (raiseFor != fr) {
        memset(previous, 0, sizeof previous);
        for (int s = 1; s < 412; s++) {
            int into;
            if (frEvolution(fr, s, &into) && into > 0 && into < 412) previous[into] = s;
        }
        raiseFor = fr, raiseAt = -1000;
    }
    if (frFrames(fr) - raiseAt > 60 || frFrames(fr) < raiseAt) {
        FRState s;
        static _Thread_local FRStored stored[420];
        frState(fr, &s);
        int count = frStored(fr, stored, 420), box = frBox(fr);
        memset(atHand, 0, sizeof atHand);
        for (int i = 0; i < s.partyCount; i++)
            if (s.party[i].speciesId > 0 && s.party[i].speciesId < 412) atHand[s.party[i].speciesId] = 1;
        for (int i = 0; i < count; i++)
            if (stored[i].box == box && stored[i].speciesId > 0 && stored[i].speciesId < 412) atHand[stored[i].speciesId] = 1;
        raiseAt = frFrames(fr);
    }
    for (int p = species > 0 && species < 412 ? previous[species] : 0, depth = 0; p && depth < 3; p = previous[p], depth++)
        if (atHand[p]) return true;
    return false;
}

double teamHit(FR *fr, int species, int level, const int moves[4], const FRBattler *foe, double *taken) {
    FRBattler me;
    build(fr, species, level, 15, moves, &me);
    if (taken) *taken = strongest(fr, foe, &me);
    return strongest(fr, &me, foe);
}

/* How far it can knock things out itself, raised as the bot would from `level` toward `to`: the highest level by which
   its strongest hit still takes a foe of its level (50 in every base stat, of a type nothing's strong or weak against)
   down in FIGHT_TURNS turns at most, at each level on the way. A Kakuna or Metapod with only Harden can't at all, nor a
   Lv 15 Magikarp with Tackle; a Weedle only till it's a Kakuna. level - 1 if it can't now. */
enum { FIGHT_TURNS = 6 };
int teamFighting(FR *fr, int species, int level, const int moves[4], int to) {
    int grown[4];
    memcpy(grown, moves, sizeof grown);
    for (int at = level; at <= to; at++) {
        if (at > level) species = levelUp(fr, species, at, grown);
        FRBattler me, foe = {.level = at, .types = {TYPE_MYSTERY, TYPE_MYSTERY}};
        build(fr, species, at, 15, grown, &me);
        foe.maxHp = foe.hp = 115 * at / 100 + at + 10;
        foe.attack = foe.defense = foe.speed = foe.spAttack = foe.spDefense = 115 * at / 100 + 5;
        for (int k = 0; k < 8; k++) foe.stages[k] = 6;
        if (strongest(fr, &me, &foe) * FIGHT_TURNS < foe.hp) return at - 1;
    }
    return to;
}

double teamWorth(FR *fr, int species, int move) {
    FRSpecies sp;
    frSpeciesInfo(fr, species, &sp);
    return worth(fr, move, &sp);
}

/* Team against team (teamPlan), played out on averages a duel at a time: one of ours against one of theirs until one goes
   down, then whoever's next. Each side uses its strongest hit with PP left (theirs 10% harder: crits and high rolls), the
   faster first (a tie: theirs). Theirs also, as the game's trainer AI does:
   - heal (their items by its rules: the first any time, the rest once few of theirs are left; a Full Restore below a
     quarter, a potion below a quarter or once it'd all go in), or Recover below half (every other turn on average, as long
     as its PP lasts), Rest too (three times at most; then asleep for two turns);
   - put ours to sleep, confuse it or paralyze it, once each per duel, at the move's odds (unless it'd knock ours out
     instead): asleep, ours loses 2.5 turns; confused, half its turns for 2.5 and hits itself on those; paralyzed, a quarter
     of its turns and three quarters of its speed; poisoned, an eighth of its HP a turn, whoever it faces next;
   - blow up below half HP (Selfdestruct, Explosion: Defense halves for it, so twice the hit);
   - in a long duel (ours needs 3 turns or more to knock it out), a stat move first, two at most: up its own (Harden,
     Double Team, Swords Dance...) or down ours (Growl, Leer, Sand-Attack), two stages either way at most; ours' wear off
     as it switches out. The AI doesn't always, so such a turn costs ours half the hit it would have taken. Misty's Staryu Hardened against Paras's Scratch (15 HP a hit, then 11, 9, 7) while the plan had
     Paras wearing it down, and Starmie beat what was left (2 timings of 24); a hit that may confuse (Water Pulse) does
     so at its odds;
   - send in their next as GetMostSuitableMonToSwitchInto picks: the one ours hits hardest by type (sic), if it has a
     super-effective move on ours, else the next such; else the one with the hardest hit.
   A move that goes first (Quick Attack, ExtremeSpeed) and would knock the other out goes first, whatever the speeds (the
   Champion's Arcanine finished a faster Alakazam with ExtremeSpeed, switched in for a sure Psybeam that never came).
   Ours never blow up unless it'd take theirs down and go down anyway. The bag (only in battle: sizing a team up, it's the
   margin) heals the one out once it's about to go down, if an item buys it a turn, or wakes it with a Full Restore. */
enum { STALL = 40 }; /* turns: neither down by then, and ours has lost */
/* Theirs hit 10% harder than the average roll, ours as the average; sizing a team up for a fight to come (readyAt), the plan
   must also hold when luck goes against it (ROUGH_THEIRS, ROUGH_OURS: a critical hit or two of theirs, low rolls of ours). */
#define ROUGH_THEIRS 1.3
#define ROUGH_OURS 0.9
static _Thread_local double rollTheirs = 1.1, rollOurs = 1;

typedef struct {
    FRBattler b[2][6]; /* [0] ours, [1] theirs */
    int n[2];
    double hit[2][6][6][4]; /* [side][attacker][defender][move], per turn */
    double self[6];         /* ours hitting itself, confused */
    int effect[2][6][4], priority[2][6][4];
    bool physical[2][6][4];  /* a move that hits by Attack and Defense (by its type, as in Gen 3), else the special stats */
    double confuse[6][4];    /* theirs: the chance a hit of theirs confuses too (Water Pulse's 20%) */
    double odds[2][6][6][4]; /* a status move's chance to take (0 if the type can't be hit by it) */
    int items[4], itemCount; /* theirs: HP each restores (999 all, 1999 a Full Restore) */
    int cap;                 /* ours at this level or over shouldn't take theirs down if another can: past the cap */
    int bag[16], bagCount;   /* ours: healing items, HP each (999 all, 1999 a status cured too), strongest first */
} Match;

typedef struct {
    double hp[2][6], sleep[6], confused[6], para[6], poison[6]; /* sleep, confusion: turns of it to come; para, poison:
                                                                   how likely it has it (ours) */
    int pp[2][6][4], recovers[6], resting[6]; /* theirs: heals so far, turns asleep after Rest */
    bool itemUsed[4], bagUsed[16];
    int out[2];        /* who's out: ours, theirs; -1 for none (theirs: the AI's pick comes next) */
    int answer[6];     /* theirs: who of ours took it down */
    double spare[6];   /* ...with what fraction of its HP left */
    double margin;     /* the least HP fraction ours had left on taking one of theirs down */
    int first;         /* ours chosen first (the lead), -1 till then */
    int8_t stage[2][6][6]; /* stat stages from here, by stat moves (theirs: Harden, Double Team, Growl...): attack, defense,
                              special attack, special defense, accuracy, evasion */
    int boosts[6];     /* theirs: stat moves used so far (two at most) */
} Field;
enum { ST_ATK, ST_DEF, ST_SPA, ST_SPD, ST_ACC, ST_EVA };

static double hpFrac(const Match *mt, const Field *f, int side, int i) { return fmax(0, f->hp[side][i]) / fmax(1, mt->b[side][i].maxHp); }

static bool explodes(int effect) { return effect == EFFECT_EXPLOSION; }

/* A 50-power typeless hit: Struggle, with no PP left. */
static double struggle(const Match *mt, int side, int a, int d) {
    const FRBattler *x = &mt->b[side][a], *y = &mt->b[!side][d];
    return ((2.0 * x->level / 5 + 2) * 50 * x->attack / fmax(1, y->defense) / 50 + 2) * 0.925;
}

/* What the stat stages from here do to a hit: attack against defense (or the special ones), accuracy against evasion. */
static double staged(const Match *mt, const Field *f, int side, int a, int d, int k) {
    bool phys = mt->physical[side][a][k];
    int s1 = f->stage[side][a][phys ? ST_ATK : ST_SPA] - f->stage[!side][d][phys ? ST_DEF : ST_SPD], s2 = f->stage[side][a][ST_ACC] - f->stage[!side][d][ST_EVA];
    double power = s1 >= 0 ? (2 + s1) / 2.0 : 2.0 / (2 - s1), aim = s2 >= 0 ? 1 : 3.0 / (3 - s2);
    return power * aim;
}

static int bestMove(const Match *mt, const Field *f, int side, int a, int d, bool explode, double *damage) {
    int best = -1;
    *damage = 0;
    for (int k = 0; k < 4; k++) {
        if (!mt->b[side][a].moves[k] || f->pp[side][a][k] <= 0 || (explodes(mt->effect[side][a][k]) && !explode)) continue;
        double hit = mt->hit[side][a][d][k] * staged(mt, f, side, a, d, k);
        if (hit > *damage) *damage = hit, best = k;
    }
    if (best < 0) *damage = struggle(mt, side, a, d) * (side ? 1.1 : 1);
    return best;
}

/* Theirs j's turn against ours i: an item, a heal, a status move, or its best hit. */
static void theirTurn(const Match *mt, Field *f, int i, int j, bool *used) {
    const FRBattler *t = &mt->b[1][j];
    double *hp = &f->hp[1][j], *mine = &f->hp[0][i], damage;
    if (f->resting[j] > 0) return (void)f->resting[j]--;
    int k = bestMove(mt, f, 1, j, i, false, &damage), alive = 0;
    for (int x = 0; x < mt->n[1]; x++) alive += f->hp[1][x] > 0;
    if (damage >= *mine) goto attack; /* it can knock ours out: it does */
    for (int u = 0; u < mt->itemCount; u++) {
        int heal = mt->items[u];
        if (f->itemUsed[u] || (u && alive > 4 - u + 1)) continue;
        if (*hp < t->maxHp / 4.0 || (heal < 999 && t->maxHp - *hp > heal)) {
            f->itemUsed[u] = true, *hp = fmin(t->maxHp, *hp + heal);
            return;
        }
    }
    for (int q = 0; q < 4; q++) {
        int e = mt->effect[1][j][q];
        if (!t->moves[q] || f->pp[1][j][q] <= 0) continue;
        if ((e == EFFECT_RECOVER || e == EFFECT_SOFTBOILED) && *hp < t->maxHp / 2.0) { /* half the time, as long as its PP lasts */
            f->pp[1][j][q]--, f->recovers[j]++, *hp = fmin(t->maxHp, *hp + t->maxHp / 4.0), *mine -= damage / 2;
            return;
        }
        if (e == EFFECT_REST && *hp < t->maxHp / 2.0 && f->recovers[j] < 3) /* then asleep 2 turns */
            return f->pp[1][j][q]--, f->recovers[j]++, f->resting[j] = 2, (void)(*hp = t->maxHp);
        if (explodes(e) && *hp < t->maxHp / 2.0) { /* both go down, or ours takes the lot */
            *mine -= mt->hit[1][j][i][q] * 2, *hp = 0, f->pp[1][j][q]--;
            return;
        }
        double odds = mt->odds[1][j][i][q];
        if (odds <= 0) continue;
        if ((e == EFFECT_SLEEP || e == EFFECT_YAWN) && !used[0] && f->sleep[i] <= 0) return used[0] = true, f->pp[1][j][q]--, (void)(f->sleep[i] = odds * 2.5);
        if ((e == EFFECT_CONFUSE || e == EFFECT_SWAGGER) && !used[1] && f->confused[i] <= 0) return used[1] = true, f->pp[1][j][q]--, (void)(f->confused[i] = odds * 2.5);
        if (e == EFFECT_PARALYZE && !used[2] && f->para[i] < odds) return used[2] = true, f->pp[1][j][q]--, (void)(f->para[i] = odds);
        if ((e == EFFECT_TOXIC || e == EFFECT_POISON) && !used[3] && f->poison[i] < odds) return used[3] = true, f->pp[1][j][q]--, (void)(f->poison[i] = odds);
    }
    double ours;
    bestMove(mt, f, 0, i, j, false, &ours);
    if (f->boosts[j] < 2 && (ours <= 0 || *hp / ours >= 3)) /* a long duel ahead: a stat move first (see statMove) */
        for (int q = 0; q < 4; q++) {
            int e = mt->effect[1][j][q], self = -1, self2 = -1, foe = -1, by = 1;
            if (!t->moves[q] || f->pp[1][j][q] <= 0) continue;
            switch (e) {
            case 10: self = ST_ATK; break;                        /* Meditate, Sharpen */
            case 50: self = ST_ATK, by = 2; break;                /* Swords Dance */
            case 11: case 156: self = ST_DEF; break;              /* Harden, Withdraw, Defense Curl */
            case 51: self = ST_DEF, by = 2; break;                /* Barrier, Acid Armor, Iron Defense */
            case 13: self = ST_SPA; break;                        /* Growth */
            case 14: self = ST_SPD; break;
            case 54: self = ST_SPD, by = 2; break;                /* Amnesia */
            case 16: case 108: self = ST_EVA; break;              /* Double Team, Minimize */
            case 206: self = ST_DEF, self2 = ST_SPD; break;       /* Cosmic Power */
            case 208: self = ST_ATK, self2 = ST_DEF; break;       /* Bulk Up */
            case 211: self = ST_SPA, self2 = ST_SPD; break;       /* Calm Mind */
            case 18: foe = ST_ATK; break;                         /* Growl */
            case 58: foe = ST_ATK, by = 2; break;                 /* Charm */
            case 19: foe = ST_DEF; break;                         /* Tail Whip, Leer */
            case 59: foe = ST_DEF, by = 2; break;                 /* Screech */
            case 23: foe = ST_ACC; break;                         /* Sand-Attack, Smokescreen, Flash */
            }
            if (self >= 0 && f->stage[1][j][self] < 2) {
                f->stage[1][j][self] = (int8_t)(f->stage[1][j][self] + by > 2 ? 2 : f->stage[1][j][self] + by);
                if (self2 >= 0 && f->stage[1][j][self2] < 2) f->stage[1][j][self2]++;
                return f->boosts[j]++, f->pp[1][j][q]--, (void)(*mine -= damage / 2); /* (as likely to have hit instead: half a hit) */
            }
            if (foe >= 0 && f->stage[0][i][foe] > -2 && (foe != ST_ACC || mt->odds[1][j][i][q] > 0)) {
                f->stage[0][i][foe] = (int8_t)(f->stage[0][i][foe] - by < -2 ? -2 : f->stage[0][i][foe] - by);
                return f->boosts[j]++, f->pp[1][j][q]--, (void)(*mine -= damage / 2);
            }
        }
attack:
    if (k >= 0) f->pp[1][j][k]--;
    *mine -= damage;
    if (k >= 0 && mt->confuse[j][k] > 0 && f->confused[i] <= 0 && *mine > 0) f->confused[i] = mt->confuse[j][k] * 2.5; /* (as a status move's, on
                                                                                                   average) */
}

/* Ours i's turn against theirs j. */
static void ourTurn(const Match *mt, Field *f, int i, int j) {
    double *hp = &f->hp[0][i], *theirs = &f->hp[1][j], damage, act = 1, next;
    bestMove(mt, f, 1, j, i, false, &next);
    for (int u = mt->bagCount - 1; u >= 0; u--) { /* the smallest that buys a turn (or a Full Restore, asleep) */
        int heal = mt->bag[u];
        bool asleep = f->sleep[i] >= 1 && heal >= 1999, low = *hp <= next * 1.5 && heal > next;
        if (f->bagUsed[u] || !(asleep || low) || (u > 0 && !f->bagUsed[u - 1] && mt->bag[u - 1] == heal)) continue;
        f->bagUsed[u] = true, *hp = fmin(mt->b[0][i].maxHp, *hp + heal);
        if (heal >= 1999) f->sleep[i] = f->confused[i] = 0;
        return;
    }
    if (f->sleep[i] >= 1) return (void)(f->sleep[i] -= 1);
    if (f->sleep[i] > 0) act -= f->sleep[i], f->sleep[i] = 0;
    if (f->confused[i] > 0) {
        double c = fmin(1, f->confused[i]);
        f->confused[i] -= c, act *= 1 - c / 2, *hp -= c / 2 * mt->self[i];
    }
    act *= 1 - f->para[i] / 4;
    int k = bestMove(mt, f, 0, i, j, false, &damage), boom = -1;
    double blast;
    for (int q = 0; q < 4; q++) /* going down anyway, and it'd take theirs with it: Selfdestruct */
        if (explodes(mt->effect[0][i][q]) && f->pp[0][i][q] > 0 && (blast = mt->hit[0][i][j][q] * 2) >= *theirs && damage < *theirs) {
            double next;
            bestMove(mt, f, 1, j, i, false, &next);
            if (next >= *hp) boom = q;
        }
    if (boom >= 0) return f->pp[0][i][boom]--, *theirs = 0, (void)(*hp = 0);
    if (k >= 0) f->pp[0][i][k]--;
    *theirs -= damage * act;
    int e = k >= 0 ? mt->effect[0][i][k] : 0;
    if (e == EFFECT_ABSORB) *hp = fmin(mt->b[0][i].maxHp, *hp + damage * act / 2);
    if (e == EFFECT_RECOIL || e == EFFECT_DOUBLE_EDGE || k < 0) *hp -= damage * act / (e == EFFECT_DOUBLE_EDGE ? 3 : 4);
}

/* A move of that side's that goes first and knocks the other out now: the first such, -1 if none. */
static int finisher(const Match *mt, const Field *f, int side, int a, int d) {
    for (int k = 0; k < 4; k++)
        if (mt->priority[side][a][k] > 0 && f->pp[side][a][k] > 0 && mt->hit[side][a][d][k] >= f->hp[!side][d]) return k;
    return -1;
}

/* Ours i against theirs j till one's down; underFire: ours is switching in, and takes theirs's hit first. True if theirs
   went down. */
static bool duel(const Match *mt, Field *f, int i, int j, bool underFire) {
    bool used[4] = {0};
    f->out[0] = i, f->out[1] = j;
    if (f->first < 0) f->first = i;
    if (underFire) theirTurn(mt, f, i, j, used);
    for (int turn = 0; turn < STALL && f->hp[0][i] > 0 && f->hp[1][j] > 0; turn++) {
        bool ours = mt->b[0][i].speed * (1 - f->para[i] * 0.75) > mt->b[1][j].speed;
        bool quick0 = finisher(mt, f, 0, i, j) >= 0, quick1 = finisher(mt, f, 1, j, i) >= 0;
        if (quick0 != quick1) ours = quick0; /* (its best hit knocks out too, so that's what it's played as) */
        for (int half = 0; half < 2 && f->hp[0][i] > 0 && f->hp[1][j] > 0; half++)
            if (ours == !half) ourTurn(mt, f, i, j);
            else theirTurn(mt, f, i, j, used);
        if (f->hp[0][i] > 0) f->hp[0][i] -= f->poison[i] * mt->b[0][i].maxHp / 8;
    }
    if (f->hp[0][i] > 0 && f->hp[1][j] > 0) f->hp[0][i] = 0; /* a stalemate counts as a loss */
    if (getenv("TEAM_DEBUG")) /* DEBUG */
        fprintf(stderr, "  duel %d (%d) vs %d (%d): hp %.0f/%d vs %.0f/%d\n", i, mt->b[0][i].species, j, mt->b[1][j].species, f->hp[0][i], mt->b[0][i].maxHp, f->hp[1][j], mt->b[1][j].maxHp);
    f->confused[i] = 0; /* (it wears off with the switch, and so do its stat stages) */
    memset(f->stage[0][i], 0, sizeof f->stage[0][i]);
    if (f->hp[1][j] <= 0) {
        f->answer[j] = i, f->out[1] = -1, f->spare[j] = hpFrac(mt, f, 0, i);
        if (f->hp[0][i] > 0) f->margin = fmin(f->margin, hpFrac(mt, f, 0, i));
    }
    if (f->hp[0][i] <= 0) f->out[0] = -1;
    return f->hp[1][j] <= 0;
}

/* Theirs to come next against ours i, as the AI picks (see above); -1 if they're all down. */
static int aiNext(FR *fr, const Match *mt, const Field *f, int i) {
    bool skip[6] = {0};
    for (;;) {
        int best = -1, most = 0;
        for (int j = 0; j < mt->n[1]; j++) {
            if (skip[j] || f->hp[1][j] <= 0) continue;
            const FRBattler *t = &mt->b[1][j], *o = &mt->b[0][i < 0 ? 0 : i];
            int dmg = (int)lround(10 * frTypeEffect(fr, o->types[0], t->types[0], t->types[1]) * frTypeEffect(fr, o->types[1], t->types[0], t->types[1]));
            if (dmg > most) most = dmg, best = j;
        }
        if (best < 0 || i < 0) break;
        for (int q = 0; q < 4; q++)
            if (mt->b[1][best].moves[q] && frTypeEffect(fr, mt->b[1][best].moveType[q], mt->b[0][i].types[0], mt->b[0][i].types[1]) > 1) return best;
        skip[best] = true;
    }
    int best = -1;
    double most = -1, damage;
    for (int j = 0; j < mt->n[1]; j++) {
        if (f->hp[1][j] <= 0) continue;
        bestMove(mt, f, 1, j, i < 0 ? 0 : i, true, &damage);
        if (damage > most) most = damage, best = j;
    }
    return best;
}

static bool allDown(const Field *f, const Match *mt, int side) {
    for (int i = 0; i < mt->n[side]; i++)
        if (f->hp[side][i] > 0) return false;
    return true;
}

/* How it ended: a win is 100 and up, by who's still standing and their HP, less a third for each of theirs one at the cap
   took down; a loss, how much of theirs went. */
static double outcome(const Match *mt, const Field *f) {
    double s = 0;
    if (!allDown(f, mt, 1)) {
        for (int j = 0; j < mt->n[1]; j++) s += 1 - hpFrac(mt, f, 1, j);
        return s;
    }
    for (int i = 0; i < mt->n[0]; i++) s += f->hp[0][i] > 0 ? 1 + hpFrac(mt, f, 0, i) : 0;
    for (int j = 0; j < mt->n[1]; j++) s -= f->answer[j] >= 0 && mt->b[0][f->answer[j]].level >= mt->cap ? 0.33 : 0;
    return 100 + s;
}

/* Who of ours to face theirs j, by the duel alone: the one that takes it down with the most HP left, or failing that
   takes the most off it. */
static int greedy(const Match *mt, const Field *f, int j) {
    int best = -1;
    double most = -1e9;
    for (int i = 0; i < mt->n[0]; i++) {
        if (f->hp[0][i] <= 0) continue;
        Field g = *f;
        double before = g.hp[1][j], s = duel(mt, &g, i, j, false) ? 2 + hpFrac(mt, &g, 0, i) : (before - fmax(0, g.hp[1][j])) / fmax(1, mt->b[1][j].maxHp) - 1;
        if (s > most) most = s, best = i;
    }
    return best;
}

/* The rest of the fight, from f: theirs next by the AI, ours by greedy, or (look) by trying each and playing the rest out
   greedily. */
static void playOut(FR *fr, const Match *mt, Field *f, bool look) {
    while (!allDown(f, mt, 0) && !allDown(f, mt, 1)) {
        int j = f->out[1] >= 0 ? f->out[1] : aiNext(fr, mt, f, f->out[0]), pick = -1;
        if (j < 0) break;
        if (!look) pick = greedy(mt, f, j);
        else {
            double most = -1e9;
            for (int i = 0; i < mt->n[0]; i++) {
                if (f->hp[0][i] <= 0) continue;
                Field g = *f;
                duel(mt, &g, i, j, false);
                playOut(fr, mt, &g, false);
                if (outcome(mt, &g) > most) most = outcome(mt, &g), pick = i;
            }
        }
        if (pick < 0) break;
        duel(mt, f, pick, j, false);
    }
}

static void setUp(FR *fr, Match *mt, Field *f, const FRBattler *ours, int n, const FRBattler *theirs, int m, const int *items, int itemCount, int cap,
                  const int *bag, int bagCount) {
    memset(mt, 0, sizeof *mt), memset(f, 0, sizeof *f);
    mt->cap = cap, mt->bagCount = bagCount < 16 ? bagCount : 16;
    for (int u = 0; u < mt->bagCount; u++) mt->bag[u] = bag[u];
    mt->n[0] = n < 6 ? n : 6, mt->n[1] = m < 6 ? m : 6, mt->itemCount = itemCount < 4 ? itemCount : 4;
    for (int u = 0; u < mt->itemCount; u++) mt->items[u] = items[u];
    for (int i = 0; i < mt->n[0]; i++) mt->b[0][i] = ours[i];
    for (int j = 0; j < mt->n[1]; j++) mt->b[1][j] = theirs[j];
    for (int side = 0; side < 2; side++)
        for (int a = 0; a < mt->n[side]; a++) {
            FRBattler *x = &mt->b[side][a];
            f->hp[side][a] = x->hp;
            for (int k = 0; k < 4; k++) {
                FRMove mv;
                f->pp[side][a][k] = x->pp[k];
                mt->effect[side][a][k] = x->moves[k] && frMoveInfo(fr, x->moves[k], &mv) ? mv.effect : 0;
                mt->priority[side][a][k] = x->moves[k] ? mv.priority : 0;
                int type = x->moves[k] ? mv.type : 0; /* (Normal, Fighting, Flying, Poison, Ground, Rock, Bug, Ghost, Steel) */
                mt->physical[side][a][k] = type < 9;
                if (side && x->moves[k] && mv.effect == 76) /* a hit that may confuse */
                    mt->confuse[a][k] = x->moves[k] == 352 || x->moves[k] == 146 ? 0.2 : x->moves[k] == 223 ? 1 : 0.1; /* (Water Pulse,
                                                                                   Dizzy Punch; Dynamic Punch; Confusion, Psybeam...) */
                x->pp[k] = x->pp[k] ? x->pp[k] : 1; /* (botExpectedDamage skips a move without; the Field keeps count) */
            }
            for (int d = 0; d < mt->n[!side]; d++) {
                const FRBattler *y = &mt->b[!side][d];
                for (int k = 0; k < 4; k++) {
                    mt->hit[side][a][d][k] = botExpectedDamage(fr, x, y, k) * (side ? rollTheirs : rollOurs);
                    double type = x->moves[k] ? frTypeEffect(fr, x->moveType[k], y->types[0], y->types[1]) : 0;
                    mt->odds[side][a][d][k] = type > 0 && !x->power[k] ? (x->accuracy[k] ? x->accuracy[k] / 100.0 : 1) : 0;
                }
            }
        }
    for (int i = 0; i < mt->n[0]; i++) {
        const FRBattler *x = &mt->b[0][i];
        mt->self[i] = ((2.0 * x->level / 5 + 2) * 40 * x->attack / fmax(1, x->defense) / 50 + 2) * 0.925;
        f->sleep[i] = (x->status & 7) ? (x->status & 7) - 1 : 0, f->para[i] = x->status & 0x40 ? 1 : 0, f->poison[i] = x->status & 0x88 ? 1 : 0;
    }
    f->margin = 1, f->first = -1;
    for (int j = 0; j < 6; j++) f->answer[j] = -1;
}

static void result(const Match *mt, const Field *f, TeamPlan *out) {
    out->score = outcome(mt, f), out->win = allDown(f, mt, 1);
    out->fainted = 0;
    for (int i = 0; i < 6; i++) out->left[i] = i < mt->n[0] ? hpFrac(mt, f, 0, i) : 0;
    for (int i = 0; i < mt->n[0]; i++) out->fainted += f->hp[0][i] <= 0 && mt->b[0][i].hp > 0;
    for (int j = 0; j < 6; j++) out->answer[j] = f->answer[j], out->spare[j] = f->spare[j];
    out->margin = f->margin;
    out->ready = out->win && !out->fainted && out->margin >= TEAM_SPARE;
}

/* A party Pokémon as a battler: its own stats, HP, PP and status. */
void teamBattler(FR *fr, const FRMon *mon, FRBattler *out) {
    build(fr, mon->speciesId, mon->level, 15, mon->moves, out);
    if (mon->attack) out->attack = mon->attack, out->defense = mon->defense, out->speed = mon->speed, out->spAttack = mon->spAttack, out->spDefense = mon->spDefense;
    if (mon->maxHp) out->maxHp = mon->maxHp;
    out->hp = mon->hp, out->status = mon->status;
    if (mon->ability) out->ability = mon->ability;
    for (int k = 0; k < 4; k++) out->pp[k] = mon->moves[k] ? mon->pp[k] : 0;
}

/* Their healing items, as HP each restores. */
static int healingItems(FR *fr, int trainer, int out[4]) {
    int items[4], n = frTrainerItems(fr, trainer, items), count = 0;
    for (int i = 0; i < n; i++) {
        char name[16];
        frItemName(fr, items[i], name);
        int heal = !strcmp(name, "POTION") ? 20 : !strcmp(name, "SUPER POTION") ? 50 : !strcmp(name, "HYPER POTION") ? 200
                 : !strcmp(name, "MAX POTION") ? 999 : !strcmp(name, "FULL RESTORE") ? 1999 : 0;
        if (heal) out[count++] = heal;
    }
    return count;
}

void teamPlanAgainst(FR *fr, const FRBattler *ours, int n, const FRBattler *theirs, int m, int trainer, int out0, int out1, int mode, int cap,
                     const int *bag, int bagCount, TeamPlan *out) {
    static _Thread_local Match mt;
    Field f;
    int items[4], itemCount = trainer > 0 ? healingItems(fr, trainer, items) : 0;
    setUp(fr, &mt, &f, ours, n, theirs, m, items, itemCount, cap, bag, bagCount);
    memset(out, 0, sizeof *out);
    out->lead = -1;
    if (out1 < 0 && out0 < 0) out1 = 0; /* the start: their first comes out */
    double best = -1e9;
    if (out0 < 0 || f.hp[0][out0] <= 0) mode = TEAM_FREE;
    for (int i = -1; i < mt.n[0]; i++) { /* each of ours to have out now (-1: the one out stays) */
        if (i >= 0 && (f.hp[0][i] <= 0 || mode == TEAM_STAY || (mode == TEAM_SWITCH && i == out0))) continue;
        if (i < 0 && mode == TEAM_FREE) continue;
        Field g = f;
        g.out[0] = i < 0 ? out0 : i;
        int j = out1 >= 0 && g.hp[1][out1] > 0 ? out1 : aiNext(fr, &mt, &g, g.out[0]);
        if (j < 0) break;
        duel(&mt, &g, g.out[0], j, mode == TEAM_SWITCH && i >= 0);
        playOut(fr, &mt, &g, true);
        if (outcome(&mt, &g) > best + 1e-9) best = outcome(&mt, &g), result(&mt, &g, out), out->lead = i < 0 ? out0 : i;
    }
}

bool teamPlan(FR *fr, const FRState *s, int trainer, int cap, int lead, TeamPlan *out) {
    FRTrainerMon team[6];
    FRBattler ours[6], theirs[6];
    int n = 0, m = frTrainerTeam(fr, trainer, team), slot[6], first = -1;
    for (int i = 0; i < s->partyCount; i++)
        if (s->party[i].speciesId && s->party[i].hp > 0) first = i == lead ? n : first, slot[n] = i, teamBattler(fr, &s->party[i], &ours[n++]);
    for (int j = 0; j < m; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[j]);
    memset(out, 0, sizeof *out);
    if (!n || !m) return false;
    teamPlanAgainst(fr, ours, n, theirs, m, trainer, first, first < 0 ? -1 : 0, first < 0 ? TEAM_FREE : TEAM_STAY, cap, NULL, 0, out);
    out->lead = out->lead >= 0 ? slot[out->lead] : -1; /* back to party slots */
    double left[6] = {0};
    for (int i = 0; i < n; i++) left[slot[i]] = out->left[i];
    memcpy(out->left, left, sizeof left);
    for (int j = 0; j < 6; j++) out->answer[j] = out->answer[j] >= 0 ? slot[out->answer[j]] : -1;
    return out->ready;
}

/* The party as it'd stand healed (a Pokémon Center first: every fight's sized up that way), one of them (`grow`) raised to
   `level` as the bot would raise it, its stats from its own scaled by the level; grow -1: everyone under `level` raised to
   it (0: no one). */
static void healedParty(FR *fr, const FRState *s, int grow, int level, FRBattler *out, int *slots, int *n) {
    *n = 0;
    for (int i = 0; i < s->partyCount; i++) {
        FRMon mon = s->party[i];
        if (!mon.speciesId) continue;
        mon.hp = mon.maxHp, mon.status = 0;
        for (int k = 0; k < 4; k++) {
            FRMove m;
            mon.pp[k] = mon.moves[k] && frMoveInfo(fr, mon.moves[k], &m) ? m.pp : 0;
        }
        teamBattler(fr, &mon, &out[*n]);
        if ((i == grow || grow < 0) && level > mon.level) {
            int moves[4];
            FRBattler was, now;
            memcpy(moves, mon.moves, sizeof moves);
            int species = teamGrow(fr, mon.speciesId, mon.level, moves, level);
            build(fr, mon.speciesId, mon.level, 15, mon.moves, &was);
            build(fr, species, level, 15, moves, &now);
            int *stat[6] = {&now.maxHp, &now.attack, &now.defense, &now.speed, &now.spAttack, &now.spDefense};
            const int *had[6] = {&was.maxHp, &was.attack, &was.defense, &was.speed, &was.spAttack, &was.spDefense};
            const int *own[6] = {&out[*n].maxHp, &out[*n].attack, &out[*n].defense, &out[*n].speed, &out[*n].spAttack, &out[*n].spDefense};
            for (int k = 0; k < 6; k++) *stat[k] = (int)lround((double)*stat[k] * *own[k] / (*had[k] ? *had[k] : 1));
            now.hp = now.maxHp, now.ability = out[*n].ability;
            out[*n] = now;
        }
        slots[(*n)++] = i;
    }
}

/* Ready for them (teamTrainee): the plan wins with no one down and HP to spare (TEAM_SPARE, TOUGH_SPARE against one that beat
   an earlier run), and still wins with no one down when luck goes against it (ROUGH_THEIRS). It was the plan on averages
   alone: run 6 went into Misty with Pikachu 20, Paras 21 and Charmeleon 25 (cap 23), "ready" with 58% to spare, and lost at
   2 timings of 24. */
static bool readyAt(FR *fr, const FRState *s, int trainer, const FRBattler *theirs, int m, int grow, int level, int tough, TeamPlan *plan) {
    FRBattler ours[6];
    TeamPlan rough;
    int slots[6], n;
    bool held = true;
    healedParty(fr, s, grow, level, ours, slots, &n);
    teamPlanAgainst(fr, ours, n, theirs, m, trainer, -1, -1, TEAM_FREE, 101, NULL, 0, plan);
    for (int j = 0; j < m; j++) held &= theirs[j].species != tough || plan->spare[j] >= TOUGH_SPARE;
    if (!plan->ready || !held) return false;
    rollTheirs = ROUGH_THEIRS, rollOurs = ROUGH_OURS;
    teamPlanAgainst(fr, ours, n, theirs, m, trainer, -1, -1, TEAM_FREE, 101, NULL, 0, &rough);
    rollTheirs = 1.1, rollOurs = 1;
    return rough.win && !rough.fainted;
}

int teamFloor(FR *fr, const FRState *s, const int *trainers, const int *tough, int count, int most, double spare, const int *bag, int bagCount) {
    static _Thread_local FRBattler theirs[8][6];
    int m[8], low = 101;
    count = count < 8 ? count : 8;
    for (int k = 0; k < count; k++) {
        FRTrainerMon team[6];
        m[k] = trainers[k] > 0 ? frTrainerTeam(fr, trainers[k], team) : 0;
        for (int j = 0; j < m[k]; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[k][j]);
    }
    for (int i = 0; i < s->partyCount; i++)
        if (s->party[i].speciesId && s->party[i].level < low) low = s->party[i].level;
    for (int level = low; level < most; level++) {
        FRBattler ours[6];
        int slots[6], n;
        bool ok = true;
        healedParty(fr, s, -1, level, ours, slots, &n);
        for (int k = 0; k < count && ok; k++) {
            TeamPlan plan;
            if (!m[k] || !n) continue;
            teamPlanAgainst(fr, ours, n, theirs[k], m[k], trainers[k], -1, -1, TEAM_FREE, 101, bag, bagCount, &plan);
            ok = plan.win && !plan.fainted && plan.margin >= spare;
            for (int j = 0; j < m[k] && ok; j++) ok = theirs[k][j].species != tough[k] || plan.spare[j] >= TOUGH_SPARE;
        }
        if (ok) return level;
    }
    return most;
}

bool teamWins(FR *fr, const FRState *s, int trainer, int tough) {
    FRTrainerMon team[6];
    FRBattler theirs[6], ours[6];
    TeamPlan plan;
    int slots[6], n, m = frTrainerTeam(fr, trainer, team);
    for (int j = 0; j < m; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[j]);
    healedParty(fr, s, -1, 0, ours, slots, &n);
    if (!m || !n) return false;
    teamPlanAgainst(fr, ours, n, theirs, m, trainer, -1, -1, TEAM_FREE, 101, NULL, 0, &plan);
    bool held = true;
    for (int j = 0; j < m; j++) held &= theirs[j].species != tough || plan.spare[j] >= TOUGH_SPARE;
    return plan.win && !plan.fainted && held;
}

bool teamTrainee(FR *fr, const FRState *s, int trainer, int cap, int tough, TeamPick *out) {
    FRTrainerMon team[6];
    FRBattler theirs[6];
    TeamPlan plan;
    int m = frTrainerTeam(fr, trainer, team);
    for (int j = 0; j < m; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[j]);
    memset(out, 0, sizeof *out);
    out->partySlot = -1;
    if (!m || !s->partyCount) return false;
    /* No one trains past their strongest + 6: past that, one carry's being made (run 2's Alakazam, 68 and on for 97 to be
       "ready" for Lorelei alone, with the rest at 33-37). The closest of the others trains instead, the team comes up
       together, and once they're all there it goes in: a loss is a lesson. */
    int top = 0;
    for (int j = 0; j < m; j++) top = team[j].level > top ? team[j].level : top;
    if (cap > top + 6) cap = top + 6;
    if (readyAt(fr, s, trainer, theirs, m, -1, 0, tough, &plan)) /* ready as it stands */
        return *out = (TeamPick){true, 0, 0, 0, s->party[0].speciesId, s->party[0].level, s->party[0].level, 0, ""}, memcpy(out->name, s->party[0].species, sizeof out->name), true;
    double best = -1;
    for (int pass = 0; pass < 2 && !out->found; pass++) /* those that train themselves, as far as they can; if none gets it
                                                           there, those that lead and switch out for a share (a Metapod) */
        for (int i = 0; i < s->partyCount; i++) { /* the least level that does it, by halves (more levels only help) */
            const FRMon *mon = &s->party[i];
            int lo = mon->level, hi = mon->level + MAX_CLIMB < cap ? mon->level + MAX_CLIMB : cap;
            if (!mon->speciesId || hi <= lo) continue;
            int fights = teamFighting(fr, mon->speciesId, lo, mon->moves, hi);
            if (pass ? fights >= hi : (hi = fights) <= lo) continue;
            bool any = readyAt(fr, s, trainer, theirs, m, i, hi, tough, &plan);
            if (!any && !out->found && (best < 0 || plan.score > best)) { /* no one does it yet: the one that comes closest */
                best = plan.score;
                *out = (TeamPick){false, i, 0, 0, mon->speciesId, mon->level, hi, 0, ""};
                memcpy(out->name, mon->species, sizeof out->name);
            }
            if (!any) continue;
            while (hi - lo > 1) {
                int mid = (lo + hi) / 2;
                if (readyAt(fr, s, trainer, theirs, m, i, mid, tough, &plan)) hi = mid;
                else lo = mid;
            }
            FRSpecies sp;
            frSpeciesInfo(fr, mon->speciesId, &sp);
            uint32_t exp = frExperience(fr, sp.growth, hi) - frExperience(fr, sp.growth, mon->level);
            if (pass) exp *= 2; /* (half of each battle's) */
            if (out->found && exp >= out->exp) continue;
            *out = (TeamPick){true, i, 0, 0, mon->speciesId, mon->level, hi, exp, ""};
            memcpy(out->name, mon->species, sizeof out->name);
        }
    if (!out->found) out->exp = 0;
    return out->found;
}

/* Choosing six (teamChoose): each one we have raised to the cap as the bot would, fresh. */
static void atCap(FR *fr, int species, int level, const int known[4], int cap, FRBattler *out) {
    int moves[4];
    memcpy(moves, known, sizeof moves);
    if (cap > level) species = teamGrow(fr, species, level, moves, cap);
    build(fr, species, cap > level ? cap : level, 15, moves, out);
}

static bool knowsMove(const int moves[4], int move) {
    for (int k = 0; k < 4; k++)
        if (moves[k] == move) return true;
    return false;
}

/* Against each of the trainers, everyone raised to the cap: the team plan's score, summed. */
static double against(FR *fr, const FRBattler *six, int n, const int *trainers, int count, FRBattler theirs[][6], const int *m) {
    TeamPlan plan;
    double s = 0;
    for (int t = 0; t < count; t++) {
        teamPlanAgainst(fr, six, n, theirs[t], m[t], trainers[t], -1, -1, TEAM_FREE, 101, NULL, 0, &plan);
        s += plan.score;
    }
    return s;
}

int teamChoose(FR *fr, const FRMon *have, int count, int inParty, const int *trainers, int trainerCount, int cap, const int *hms, int hmCount, const int *keep,
               int keepCount, const bool *barred, int out[6]) {
    static _Thread_local FRBattler grown[420];
    static _Thread_local double alone[420];
    FRBattler theirs[4][6], six[6];
    int m[4], chosen = 0, top[16], tops = 0;
    bool taken[420] = {0};
    count = count < 420 ? count : 420, trainerCount = trainerCount < 4 ? trainerCount : 4;
    for (int t = 0; t < trainerCount; t++) {
        FRTrainerMon team[6];
        m[t] = frTrainerTeam(fr, trainers[t], team);
        for (int j = 0; j < m[t]; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[t][j]);
    }
    for (int i = 0; i < count; i++) { /* each alone against them; one of a species, its best */
        atCap(fr, have[i].speciesId, have[i].level, have[i].moves, cap, &grown[i]);
        alone[i] = against(fr, &grown[i], 1, trainers, trainerCount, theirs, m) + have[i].level / 1000.0 + (i < inParty) / 100.0; /* (a tie:
                                                                                                         whoever's in the party) */
        for (int k = 0; k < i; k++)
            if (!taken[k] && grown[k].species == grown[i].species) taken[alone[k] >= alone[i] ? i : k] = true;
    }
    for (int i = 0; barred && i < count; i++) taken[i] |= barred[i];
    for (int k = 0; k < keepCount && chosen < 6; k++)
        if (keep[k] >= 0 && keep[k] < count) out[chosen] = keep[k], six[chosen++] = grown[keep[k]], taken[keep[k]] = true;
    for (int h = 0; h < hmCount; h++) { /* a field move the way needs: whoever knows it and does best alone */
        int best = -1;
        for (int c = 0; c < chosen; c++) best = knowsMove(have[out[c]].moves, hms[h]) ? -2 : best;
        for (int i = 0; i < count && best != -2; i++)
            if (!taken[i] && knowsMove(have[i].moves, hms[h]) && (best < 0 || alone[i] > alone[best])) best = i;
        if (best >= 0 && chosen < 6) out[chosen] = best, six[chosen++] = grown[best], taken[best] = true;
    }
    for (int i = 0; i < count; i++) { /* the 16 best alone, to choose the rest from */
        if (taken[i]) continue;
        int at = tops < 16 ? tops++ : 16;
        while (at > 0 && alone[top[at - 1]] < alone[i]) {
            if (at < 16) top[at] = top[at - 1];
            at--;
        }
        if (at < 16) top[at] = i;
    }
    while (chosen < 6) { /* then whoever adds the most to the plans against them */
        int best = -1;
        double most = -1e9;
        for (int t = 0; t < tops; t++) {
            int i = top[t];
            if (taken[i]) continue;
            six[chosen] = grown[i];
            double s = against(fr, six, chosen + 1, trainers, trainerCount, theirs, m) + alone[i] / 1000.0;
            if (s > most) most = s, best = i;
        }
        if (best < 0) break;
        out[chosen] = best, six[chosen++] = grown[best], taken[best] = true;
    }
    return chosen;
}

/* A six (as FRMon: a party's, with its stats; or only species, level and moves, from the PC or the wild), healed, everyone
   under `level` raised to it as the bot would (as healedParty's). */
static void raisedSix(FR *fr, const FRMon *six, int n, int level, FRBattler *out) {
    for (int i = 0; i < n; i++) {
        FRMon mon = six[i];
        int moves[4], at = level > mon.level ? level : mon.level;
        memcpy(moves, mon.moves, sizeof moves);
        if (!mon.maxHp || !mon.attack) { /* (no stats of its own: as the game would make one) */
            int species = teamGrow(fr, mon.speciesId, mon.level, moves, at);
            build(fr, species, at, 15, moves, &out[i]);
            continue;
        }
        FRState one = {.partyCount = 1};
        int slot, count;
        one.party[0] = mon;
        healedParty(fr, &one, 0, level, &out[i], &slot, &count);
    }
}

/* Whether a six (raised to `level`) beats each of them, healed, with no one down, `bag` to heal with in each fight. */
static bool sixPasses(FR *fr, const FRMon *six, int n, int level, const int *trainers, int count, FRBattler theirs[][6], const int *m, const int *bag,
                      int bagCount) {
    FRBattler ours[6];
    raisedSix(fr, six, n, level, ours);
    for (int t = 0; t < count; t++) {
        TeamPlan plan;
        if (!m[t]) continue;
        teamPlanAgainst(fr, ours, n, theirs[t], m[t], trainers[t], -1, -1, TEAM_FREE, 101, bag, bagCount, &plan);
        if (!plan.win || plan.fainted) return false;
    }
    return true;
}

/* teamUnique's: what it's choosing from and against. */
typedef struct {
    const FRMon *have;
    const int *family;
    const double *bonus;
    const bool *stays;
    int inParty, count, most, bagCount;
    const int *trainers, *m, *bag;
    FRBattler (*theirs)[6];
} Unique;

/* A set of the free ones (up to 3, indexes into have) with the rest of the party (those it stays[] keeps in, then its
   strongest) to make six: minus the EXP (thousands) it'd take to raise them all to that six's League floor, plus their
   bonuses; a six not ready even at `most` counts by the fights it loses then. floor: that six's (most + 1: none). */
static double uniqueSet(FR *fr, const Unique *u, const int *set, int want, int *floor) {
    FRMon six[6];
    int n = 0;
    double worth = 0;
    bool in[6] = {0};
    for (int k = 0; k < want; k++) {
        six[n++] = u->have[set[k]], worth += u->bonus[set[k]];
        if (set[k] < u->inParty) in[set[k]] = true;
    }
    for (int i = 0; i < u->inParty && n < 6; i++)
        if (!in[i] && u->stays && u->stays[i] && u->have[i].speciesId) six[n++] = u->have[i], in[i] = true;
    while (n < 6) {
        int top = -1;
        for (int i = 0; i < u->inParty; i++)
            if (!in[i] && u->have[i].speciesId && (top < 0 || u->have[i].level > u->have[top].level)) top = i;
        if (top < 0) break;
        six[n++] = u->have[top], in[top] = true;
    }
    int lo = 0, hi = u->most, most = u->most, count = u->count; /* the floor, by halves: from the lowest's level (more levels only help) */
    for (int k = 0; k < n; k++) lo = !k || six[k].level < lo ? six[k].level : lo;
    lo = lo < most ? lo : most;
    if (sixPasses(fr, six, n, lo, u->trainers, count, u->theirs, u->m, u->bag, u->bagCount)) hi = lo;
    else if (!sixPasses(fr, six, n, most, u->trainers, count, u->theirs, u->m, u->bag, u->bagCount)) hi = most + 1;
    else
        while (hi - lo > 1) {
            int mid = (lo + hi) / 2;
            if (sixPasses(fr, six, n, mid, u->trainers, count, u->theirs, u->m, u->bag, u->bagCount)) hi = mid;
            else lo = mid;
        }
    double exp = 0;
    for (int k = 0; k < n; k++) { /* (one that can't knock things out itself yet gets half of each battle: a Magikarp) */
        FRSpecies sp;
        int to = hi < most ? hi : most;
        frSpeciesInfo(fr, six[k].speciesId, &sp);
        if (to > six[k].level)
            exp += (frExperience(fr, sp.growth, to) - frExperience(fr, sp.growth, six[k].level)) *
                   (teamFighting(fr, six[k].speciesId, six[k].level, six[k].moves, six[k].level) < six[k].level ? 2 : 1);
    }
    if (hi > most) { /* not ready at `most`: by the fights lost then, then the EXP */
        FRBattler ours[6];
        raisedSix(fr, six, n, most, ours);
        for (int t = 0; t < count; t++) {
            TeamPlan plan;
            teamPlanAgainst(fr, ours, n, u->theirs[t], u->m[t], u->trainers[t], -1, -1, TEAM_FREE, 101, u->bag, u->bagCount, &plan);
            exp += plan.win && !plan.fainted ? 0 : plan.win ? 2e5 : 1e6 - plan.score * 1e4;
        }
    }
    if (getenv("UNIQUE_DEBUG")) { /* DEBUG */
        fprintf(stderr, "  set");
        for (int k = 0; k < n; k++) fprintf(stderr, " %d/%d", six[k].speciesId, six[k].level);
        fprintf(stderr, ": floor %d, %.0fk EXP, bonus %.1f -> %.1f\n", hi, exp / 1000, worth, -exp / 1000 + worth);
    }
    if (floor) *floor = hi;
    return -exp / 1000 + worth;
}

int teamUnique(FR *fr, const FRMon *have, int count, int inParty, const int *family, const double *bonus, const bool *stays, const int *trainers,
               int trainerCount, int level, int most, const int *bag, int bagCount, int want, int out[6], int *floor) {
    static _Thread_local FRBattler grown[900];
    static _Thread_local double alone[900];
    static _Thread_local FRBattler theirs[8][6];
    int m[8], first[24], firsts = 0, pool[10], pools = 0, chosen = 0;
    double one[24];
    count = count < 900 ? count : 900, trainerCount = trainerCount < 8 ? trainerCount : 8, want = want < 3 ? want : 3, inParty = inParty < 6 ? inParty : 6;
    if (floor) *floor = most;
    if (want <= 0) return 0;
    for (int t = 0; t < trainerCount; t++) {
        FRTrainerMon team[6];
        m[t] = frTrainerTeam(fr, trainers[t], team);
        for (int j = 0; j < m[t]; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[t][j]);
    }
    Unique u = {have, family, bonus, stays, inParty, trainerCount, most, bagCount, trainers, m, bag, theirs};
    for (int i = 0; i < count; i++)
        if (family[i] > 0) atCap(fr, have[i].speciesId, have[i].level, have[i].moves, level, &grown[i]), alone[i] = against(fr, &grown[i], 1, trainers, trainerCount, theirs, m);
    /* the free ones to look at: the party's, and the best of each other family alone at `level` (with its bonus), 24 in all */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < count; i++) {
            if (family[i] <= 0 || (pass == 0) != (i < inParty)) continue;
            int at = -1;
            for (int p = 0; p < firsts; p++) at = family[first[p]] == family[i] ? p : at;
            if (at >= 0) {
                if (first[at] >= inParty && alone[i] + bonus[i] > alone[first[at]] + bonus[first[at]]) first[at] = i;
                continue;
            }
            if (firsts < 24) first[firsts++] = i;
            else {
                int worst = -1;
                for (int p = 0; p < firsts; p++)
                    if (first[p] >= inParty && (worst < 0 || alone[first[p]] + bonus[first[p]] < alone[first[worst]] + bonus[first[worst]])) worst = p;
                if (worst >= 0 && alone[i] + bonus[i] > alone[first[worst]] + bonus[first[worst]]) first[worst] = i;
            }
        }
    /* ...each with the party's strongest five: the 10 that do best that way to choose from */
    for (int p = 0; p < firsts; p++) {
        one[p] = uniqueSet(fr, &u, &first[p], 1, NULL);
        int at = pools < 10 ? pools++ : 10;
        while (at > 0 && one[pool[at - 1]] < one[p]) {
            if (at < 10) pool[at] = pool[at - 1];
            at--;
        }
        if (at < 10) pool[at] = p;
    }
    for (int p = 0; p < pools; p++) pool[p] = first[pool[p]];
    /* then each set of `want` of those (a family once): the best (uniqueSet) */
    double best = -1e18;
    int pick[3] = {-1, -1, -1};
    for (int a = 0; a < pools; a++)
        for (int b = want > 1 ? a + 1 : pools - 1; b < pools; b++)
            for (int c = want > 2 ? b + 1 : pools - 1; c < pools; c++) {
                int set[3] = {pool[a], want > 1 ? pool[b] : -1, want > 2 ? pool[c] : -1}, at;
                if ((set[1] >= 0 && family[set[1]] == family[set[0]]) || (set[2] >= 0 && (family[set[2]] == family[set[0]] || family[set[2]] == family[set[1]])))
                    continue;
                double score = uniqueSet(fr, &u, set, want, &at);
                if (score > best) best = score, pick[0] = set[0], pick[1] = set[1], pick[2] = set[2], floor ? *floor = at : 0;
            }
    for (int k = 0; k < want; k++)
        if (pick[k] >= 0) out[chosen++] = pick[k];
    return chosen;
}

/* Training (teamTrainRate): the frames a wild battle takes besides its turns (it coming out, the EXP, a level), one turn
   (both sides' moves), a step, and a trip to a Pokémon Center and back; and how much of the trainee's HP (or the party's)
   goes between trips. */
enum { TRAIN_BATTLE = 600, TRAIN_TURN = 330, TRAIN_STEP = 16, TRAIN_HEAL = 2400 };
#define TRAIN_SPENT 0.5

double teamTrainRate(FR *fr, const FRState *s, int trainee, const FRWild *wild, int n, int rate, int cap) {
    FRBattler me, bench[6], them;
    int benches = 0;
    bool under[6] = {0}; /* (on the bench, under the cap: who can share the EXP) */
    double partyHp = 0;
    if (trainee < 0 || trainee >= s->partyCount || !s->party[trainee].speciesId || rate <= 0) return 0;
    for (int i = 0; i < s->partyCount; i++) { /* everyone healed, their PP back */
        FRMon mon = s->party[i];
        if (!mon.speciesId) continue;
        mon.hp = mon.maxHp, mon.status = 0;
        for (int k = 0; k < 4; k++) {
            FRMove m;
            mon.pp[k] = mon.moves[k] && frMoveInfo(fr, mon.moves[k], &m) ? m.pp : 0;
        }
        teamBattler(fr, &mon, i == trainee ? &me : &bench[benches]);
        partyHp += mon.maxHp;
        if (i != trainee) under[benches++] = mon.level < cap;
    }
    double exp = 0, frames = 0, spent = 0, of = 0;
    for (int w = 0; w < n; w++) {
        FRSpecies sp;
        int moves[4], level = (wild[w].minLevel + wild[w].maxLevel) / 2;
        if (!frSpeciesInfo(fr, wild[w].species, &sp)) continue;
        teamWildMoves(fr, wild[w].species, level, moves);
        build(fr, wild[w].species, level, 15, moves, &them);
        double hit = strongest(fr, &me, &them), taken = strongest(fr, &them, &me) * 1.1, turns = hit > 0 ? ceil(them.hp / hit) : 99;
        double e = sp.expYield * level / 7.0, t, h;
        double hits = me.speed > them.speed ? turns - 1 : turns;
        if (turns <= 3 && taken * hits < me.maxHp) { /* it knocks it out itself (see battle's "outmatched"), taking its hits */
            t = TRAIN_TURN * turns, h = taken * hits / fmax(1, me.maxHp);
        } else { /* outmatched: whoever on the bench does it fastest comes in (taking the hit as they do), and they share the EXP */
            int best = -1;
            double fewest = 1e9, hurt = 0;
            for (int k = 0; k < benches; k++) {
                double bh = strongest(fr, &bench[k], &them), bt = bh > 0 ? ceil(them.hp / bh) : 99, btaken = strongest(fr, &them, &bench[k]) * 1.1;
                if (!under[k] || bt > 3 || btaken * (bt + 1) >= bench[k].maxHp || bt >= fewest) continue;
                best = k, fewest = bt, hurt = btaken * (bt + 1);
            }
            if (best < 0) e = 0, t = TRAIN_TURN * 4, h = 0.25; /* (nothing to gain there: a run, or a fight that only costs) */
            else e /= 2, t = TRAIN_TURN * (1 + fewest), h = hurt / fmax(1, partyHp);
        }
        exp += wild[w].percent * e, frames += wild[w].percent * (TRAIN_BATTLE + t), spent += wild[w].percent * h, of += wild[w].percent;
    }
    if (of <= 0 || exp <= 0) return 0;
    exp /= of, frames /= of, spent /= of;
    frames += 1600.0 / (16 * rate) * TRAIN_STEP + spent / TRAIN_SPENT * TRAIN_HEAL;
    return exp / frames;
}

int teamAnswer(FR *fr, const FRMon *have, int count, int trainer, int foe, int cap) {
    FRTrainerMon team[6];
    FRBattler theirs, ours;
    TeamPlan plan;
    int m = frTrainerTeam(fr, trainer, team), j = -1, best = -1;
    double most = 100; /* (a win, or no answer) */
    for (int k = 0; k < m; k++) j = team[k].species == foe ? k : j;
    if (j < 0) return -1;
    build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs);
    for (int i = 0; i < count; i++) {
        atCap(fr, have[i].speciesId, have[i].level, have[i].moves, cap, &ours);
        teamPlanAgainst(fr, &ours, 1, &theirs, 1, trainer, -1, -1, TEAM_FREE, 101, NULL, 0, &plan);
        if (plan.score > most) most = plan.score, best = i;
    }
    return best;
}

/* A team plan's strength on one scale (teamCatchGain): a loss, 10 for each of theirs it takes down (by HP); a win, 100,
   and 10 more for HP to spare (the least an answer kept), 10 less for each of ours down, and 10 more if it still wins
   with no one down when luck goes against it (as readyAt has it: the near-certain win a fight that can't be lost wants). */
static double strength(FR *fr, const FRBattler *ours, int n, const FRBattler *theirs, int m, int trainer) {
    TeamPlan plan, rough;
    teamPlanAgainst(fr, ours, n, theirs, m, trainer, -1, -1, TEAM_FREE, 101, NULL, 0, &plan);
    if (!plan.win) return 10 * plan.score;
    double s = 100 + 10 * fmin(1, plan.margin) - 10 * plan.fainted;
    rollTheirs = ROUGH_THEIRS, rollOurs = ROUGH_OURS;
    teamPlanAgainst(fr, ours, n, theirs, m, trainer, -1, -1, TEAM_FREE, 101, NULL, 0, &rough);
    rollTheirs = 1.1, rollOurs = 1;
    return s + (rough.win && !rough.fainted ? 10 : 0);
}

double teamCatchGain(FR *fr, const FRState *s, const FRMon *cands, int count, const int *trainers, int trainerCount, int level, double *gain) {
    FRBattler theirs[4][6], party[6], six[6];
    int m[4], slots[6], n;
    trainerCount = trainerCount < 4 ? trainerCount : 4;
    for (int t = 0; t < trainerCount; t++) {
        FRTrainerMon team[6];
        m[t] = trainers[t] > 0 ? frTrainerTeam(fr, trainers[t], team) : 0;
        for (int j = 0; j < m[t]; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[t][j]);
    }
    healedParty(fr, s, -1, level, party, slots, &n);
    double base = 0;
    for (int t = 0; t < trainerCount; t++)
        if (m[t] && n) base += strength(fr, party, n, theirs[t], m[t], trainers[t]);
    for (int c = 0; c < count; c++) {
        FRBattler one;
        int moves[4], at = level > cands[c].level ? level : cands[c].level;
        memcpy(moves, cands[c].moves, sizeof moves);
        build(fr, teamGrow(fr, cands[c].speciesId, cands[c].level, moves, at), at, 15, moves, &one);
        double best = -1e9;
        for (int out = n < 6 ? -1 : 0; out < n; out++) { /* in a free slot (-1), or for each of the party */
            memcpy(six, party, sizeof six);
            int k = out >= 0 ? n : n + 1;
            six[out >= 0 ? out : n] = one;
            double sum = 0;
            for (int t = 0; t < trainerCount; t++)
                if (m[t]) sum += strength(fr, six, k, theirs[t], m[t], trainers[t]);
            best = fmax(best, sum);
        }
        gain[c] = best - base;
    }
    return base;
}
