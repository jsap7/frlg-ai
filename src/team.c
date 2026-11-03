// team.c: see team.h. A fight is played out on averages: each side uses its strongest hit every turn, the faster one
// first. A foe that knows Recover (or another move that heals half) uses it when it's below half, up to three times,
// and the trainer's healing items go on their last Pokémon once it drops below a quarter. Their hits count 10% harder
// than the average roll, and the pick has to finish with a quarter of its HP: crits, misses and stat moves aren't
// played out.
#include "team.h"
#include "bot.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

enum { RECOVER_EFFECT = 32, EVASION_UP = 16, EVASION_UP_2 = 108, ACCURACY_DOWN = 23, MAX_CLIMB = 30 }; /* levels to look ahead */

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

/* Its strongest hit on average; against a foe that dodges (Double Team) or blinds (Sand-Attack), a move that can miss
   lands about a third less often over a fight: the stages pile up. */
static double strongest(FR *fr, const FRBattler *a, const FRBattler *b, bool dodgy) {
    double best = 0;
    for (int k = 0; k < 4; k++) best = fmax(best, botExpectedDamage(fr, a, b, k) * (dodgy && a->accuracy[k] ? 0.7 : 1));
    return best;
}

static bool knows(FR *fr, const FRBattler *b, int effect, int effect2) {
    for (int k = 0; k < 4; k++) {
        FRMove m;
        if (b->moves[k] && frMoveInfo(fr, b->moves[k], &m) && (m.effect == effect || m.effect == effect2)) return true;
    }
    return false;
}


/* HP left after beating them all in a row, or 0 if it doesn't. potion: HP each of their items heals. */
static double fight(FR *fr, const FRBattler *me, const FRBattler *foes, int n, const int *potions, int potionCount) {
    double hp = me->maxHp;
    int used = 0;
    for (int i = 0; i < n && hp > 0; i++) {
        const FRBattler *foe = &foes[i];
        bool dodgy = knows(fr, foe, EVASION_UP, EVASION_UP_2) || knows(fr, foe, ACCURACY_DOWN, ACCURACY_DOWN);
        double mine = strongest(fr, me, foe, dodgy), theirs = strongest(fr, foe, me, false) * 1.1, foeHp = foe->maxHp;
        int recovers = knows(fr, foe, RECOVER_EFFECT, RECOVER_EFFECT) ? 3 : 0;
        bool first = me->speed > foe->speed;
        if (mine <= 0) return 0;
        for (int turn = 0; turn < 60 && foeHp > 0 && hp > 0; turn++) {
            int heal = 0; /* what they do instead of attacking */
            if (recovers && foeHp < foe->maxHp / 2.0) heal = foe->maxHp / 2, recovers--;
            else if (i == n - 1 && used < potionCount && foeHp < foe->maxHp / 4.0) heal = potions[used++];
            if (first && (foeHp -= mine) <= 0) break;
            if (heal) foeHp = fmin(foe->maxHp, foeHp + heal);
            else hp -= theirs;
            if (!first && hp > 0) foeHp -= mine;
        }
        if (foeHp > 0) return 0;
    }
    return hp > 0 ? hp : 0;
}

static bool wins(FR *fr, int species, int level, const int moves[4], const FRBattler *foes, int n, const int *potions, int potionCount) {
    FRBattler me;
    build(fr, species, level, 15, moves, &me);
    return fight(fr, &me, foes, n, potions, potionCount) >= me.maxHp / 4.0;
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

/* The level it'd win at, climbing from where it is (see levelUp). 0 if not within MAX_CLIMB levels. */
static int winsAt(FR *fr, int species, int level, const int known[4], const FRBattler *foes, int n, const int *potions, int potionCount) {
    int moves[4];
    memcpy(moves, known, sizeof moves);
    for (int at = level; at <= level + MAX_CLIMB && at <= 100; at++) {
        if (at > level) species = levelUp(fr, species, at, moves);
        if (wins(fr, species, at, moves, foes, n, potions, potionCount)) return at;
    }
    return 0;
}

int teamCandidates(FR *fr, int trainer, int margin, bool boxes, TeamPick *out, int max) {
    FRTrainerMon team[6];
    FRBattler foes[6];
    int n = frTrainerTeam(fr, trainer, team), items[4], itemCount = frTrainerItems(fr, trainer, items), potions[4], potionCount = 0, count = 0;
    for (int i = 0; i < n; i++) build(fr, team[i].species, team[i].level, team[i].iv, team[i].moves, &foes[i]);
    for (int i = 0; i < itemCount; i++) { /* healing items, by name */
        char name[16];
        frItemName(fr, items[i], name);
        int heal = !strcmp(name, "POTION") ? 20 : !strcmp(name, "SUPER POTION") ? 50 : !strcmp(name, "HYPER POTION") ? 200
                 : !strcmp(name, "MAX POTION") || !strcmp(name, "FULL RESTORE") ? 999 : 0;
        if (heal) potions[potionCount++] = heal;
    }
    if (!n) return 0;

    FRState s;
    frState(fr, &s);
    FRStored stored[64];
    int storedCount = boxes ? frStored(fr, stored, 64) : 0, box = frBox(fr);
    for (int i = 0; i < s.partyCount + storedCount && count < max; i++) {
        bool party = i < s.partyCount;
        const FRStored *st = party ? NULL : &stored[i - s.partyCount];
        if (st && st->box != box) continue; /* only the box the PC opens on */
        int species = party ? s.party[i].speciesId : st->speciesId, level = party ? s.party[i].level : st->level;
        const int *moves = party ? s.party[i].moves : st->moves;
        int at = winsAt(fr, species, level, moves, foes, n, potions, potionCount);
        if (at == level) /* winning already: how far down it still would, so the margin counts from there */
            while (at > 1 && at > level - margin && wins(fr, species, at - 1, moves, foes, n, potions, potionCount)) at--;
        FRSpecies sp;
        frSpeciesInfo(fr, species, &sp);
        int need = !at ? 0 : at + margin > 100 ? 100 : at + margin;
        uint32_t exp = need > level ? frExperience(fr, sp.growth, need) - frExperience(fr, sp.growth, level) : 0;
        TeamPick c = {at > 0, party ? i : -1, party ? 0 : st->box, party ? 0 : st->slot, species, level, need, exp, "", 0};
        memcpy(c.name, party ? s.party[i].species : st->species, sizeof c.name);
        int k = count++; /* in order: winners by the EXP they need, then the rest */
        while (k > 0 && c.found && (!out[k - 1].found || c.exp < out[k - 1].exp)) out[k] = out[k - 1], k--;
        out[k] = c;
    }
    return count;
}

bool teamPick(FR *fr, int trainer, int margin, TeamPick *out) {
    TeamPick all[48];
    int n = teamCandidates(fr, trainer, margin, true, all, 48), leadNeed = 0;
    for (int i = 0; i < n; i++)
        if (all[i].partySlot == 0) leadNeed = all[i].need ? all[i].need - margin : 0;
    memset(out, 0, sizeof *out);
    if (n && all[0].found) *out = all[0];
    out->leadNeed = leadNeed;
    return out->found;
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
    if (taken) *taken = strongest(fr, foe, &me, false);
    return strongest(fr, &me, foe, false);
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
     quarter, a potion below a quarter or once it'd all go in), or Recover below half (three times at most), Rest too
     (then asleep for two turns);
   - put ours to sleep, confuse it or paralyze it, once each per duel, at the move's odds (unless it'd knock ours out
     instead): asleep, ours loses 2.5 turns; confused, half its turns for 2.5 and hits itself on those; paralyzed, a quarter
     of its turns and three quarters of its speed; poisoned, an eighth of its HP a turn, whoever it faces next;
   - blow up below half HP (Selfdestruct, Explosion: Defense halves for it, so twice the hit);
   - send in their next as GetMostSuitableMonToSwitchInto picks: the one ours hits hardest by type (sic), if it has a
     super-effective move on ours, else the next such; else the one with the hardest hit.
   Ours never blow up unless it'd take theirs down and go down anyway, and get no help from the bag: that's the margin. */
enum { STALL = 40 }; /* turns: neither down by then, and ours has lost */

typedef struct {
    FRBattler b[2][6]; /* [0] ours, [1] theirs */
    int n[2];
    double hit[2][6][6][4]; /* [side][attacker][defender][move], per turn */
    double self[6];         /* ours hitting itself, confused */
    int effect[2][6][4];
    double odds[2][6][6][4]; /* a status move's chance to take (0 if the type can't be hit by it) */
    int items[4], itemCount; /* theirs: HP each restores (999 all, 1999 a Full Restore) */
} Match;

typedef struct {
    double hp[2][6], sleep[6], confused[6], para[6], poison[6]; /* sleep, confusion: turns of it to come; para, poison:
                                                                   how likely it has it (ours) */
    int pp[2][6][4], recovers[6], resting[6]; /* theirs: heals so far, turns asleep after Rest */
    bool itemUsed[4];
    int out[2];        /* who's out: ours, theirs; -1 for none (theirs: the AI's pick comes next) */
    int answer[6];     /* theirs: who of ours took it down */
    double margin;     /* the least HP fraction ours had left on taking one of theirs down */
    int first;         /* ours chosen first (the lead), -1 till then */
} Field;

static double hpFrac(const Match *mt, const Field *f, int side, int i) { return fmax(0, f->hp[side][i]) / fmax(1, mt->b[side][i].maxHp); }

static bool explodes(int effect) { return effect == EFFECT_EXPLOSION; }

/* A 50-power typeless hit: Struggle, with no PP left. */
static double struggle(const Match *mt, int side, int a, int d) {
    const FRBattler *x = &mt->b[side][a], *y = &mt->b[!side][d];
    return ((2.0 * x->level / 5 + 2) * 50 * x->attack / fmax(1, y->defense) / 50 + 2) * 0.925;
}

static int bestMove(const Match *mt, const Field *f, int side, int a, int d, bool explode, double *damage) {
    int best = -1;
    *damage = 0;
    for (int k = 0; k < 4; k++) {
        if (!mt->b[side][a].moves[k] || f->pp[side][a][k] <= 0 || (explodes(mt->effect[side][a][k]) && !explode)) continue;
        if (mt->hit[side][a][d][k] > *damage) *damage = mt->hit[side][a][d][k], best = k;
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
        if ((e == EFFECT_RECOVER || e == EFFECT_SOFTBOILED) && *hp < t->maxHp / 2.0 && f->recovers[j] < 3)
            return f->pp[1][j][q]--, f->recovers[j]++, (void)(*hp = fmin(t->maxHp, *hp + t->maxHp / 2.0));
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
attack:
    if (k >= 0) f->pp[1][j][k]--;
    *mine -= damage;
}

/* Ours i's turn against theirs j. */
static void ourTurn(const Match *mt, Field *f, int i, int j) {
    double *hp = &f->hp[0][i], *theirs = &f->hp[1][j], damage, act = 1;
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

/* Ours i against theirs j till one's down; underFire: ours is switching in, and takes theirs's hit first. True if theirs
   went down. */
static bool duel(const Match *mt, Field *f, int i, int j, bool underFire) {
    bool used[4] = {0};
    f->out[0] = i, f->out[1] = j;
    if (f->first < 0) f->first = i;
    if (underFire) theirTurn(mt, f, i, j, used);
    for (int turn = 0; turn < STALL && f->hp[0][i] > 0 && f->hp[1][j] > 0; turn++) {
        bool ours = mt->b[0][i].speed * (1 - f->para[i] * 0.75) > mt->b[1][j].speed;
        for (int half = 0; half < 2 && f->hp[0][i] > 0 && f->hp[1][j] > 0; half++)
            if (ours == !half) ourTurn(mt, f, i, j);
            else theirTurn(mt, f, i, j, used);
        if (f->hp[0][i] > 0) f->hp[0][i] -= f->poison[i] * mt->b[0][i].maxHp / 8;
    }
    if (f->hp[0][i] > 0 && f->hp[1][j] > 0) f->hp[0][i] = 0; /* a stalemate counts as a loss */
    if (getenv("TEAM_DEBUG")) /* DEBUG */
        fprintf(stderr, "  duel %d (%d) vs %d (%d): hp %.0f/%d vs %.0f/%d\n", i, mt->b[0][i].species, j, mt->b[1][j].species, f->hp[0][i], mt->b[0][i].maxHp, f->hp[1][j], mt->b[1][j].maxHp);
    f->confused[i] = 0; /* (it wears off with the switch) */
    if (f->hp[1][j] <= 0) {
        f->answer[j] = i, f->out[1] = -1;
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

/* How it ended: a win is 100 and up, by who's still standing and their HP; a loss, how much of theirs went. */
static double outcome(const Match *mt, const Field *f) {
    double s = 0;
    if (!allDown(f, mt, 1)) {
        for (int j = 0; j < mt->n[1]; j++) s += 1 - hpFrac(mt, f, 1, j);
        return s;
    }
    for (int i = 0; i < mt->n[0]; i++) s += f->hp[0][i] > 0 ? 1 + hpFrac(mt, f, 0, i) : 0;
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

static void setUp(FR *fr, Match *mt, Field *f, const FRBattler *ours, int n, const FRBattler *theirs, int m, const int *items, int itemCount) {
    memset(mt, 0, sizeof *mt), memset(f, 0, sizeof *f);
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
                x->pp[k] = x->pp[k] ? x->pp[k] : 1; /* (botExpectedDamage skips a move without; the Field keeps count) */
            }
            for (int d = 0; d < mt->n[!side]; d++) {
                const FRBattler *y = &mt->b[!side][d];
                for (int k = 0; k < 4; k++) {
                    mt->hit[side][a][d][k] = botExpectedDamage(fr, x, y, k) * (side ? 1.1 : 1);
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
    for (int j = 0; j < 6; j++) out->answer[j] = f->answer[j];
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

void teamPlanAgainst(FR *fr, const FRBattler *ours, int n, const FRBattler *theirs, int m, int trainer, int out0, int out1, int mode, TeamPlan *out) {
    static _Thread_local Match mt;
    Field f;
    int items[4], itemCount = trainer > 0 ? healingItems(fr, trainer, items) : 0;
    setUp(fr, &mt, &f, ours, n, theirs, m, items, itemCount);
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

bool teamPlan(FR *fr, const FRState *s, int trainer, TeamPlan *out) {
    FRTrainerMon team[6];
    FRBattler ours[6], theirs[6];
    int n = 0, m = frTrainerTeam(fr, trainer, team), slot[6];
    for (int i = 0; i < s->partyCount; i++)
        if (s->party[i].speciesId && s->party[i].hp > 0) slot[n] = i, teamBattler(fr, &s->party[i], &ours[n++]);
    for (int j = 0; j < m; j++) build(fr, team[j].species, team[j].level, team[j].iv, team[j].moves, &theirs[j]);
    memset(out, 0, sizeof *out);
    if (!n || !m) return false;
    teamPlanAgainst(fr, ours, n, theirs, m, trainer, -1, -1, TEAM_FREE, out);
    out->lead = out->lead >= 0 ? slot[out->lead] : -1; /* back to party slots */
    double left[6] = {0};
    for (int i = 0; i < n; i++) left[slot[i]] = out->left[i];
    memcpy(out->left, left, sizeof left);
    for (int j = 0; j < 6; j++) out->answer[j] = out->answer[j] >= 0 ? slot[out->answer[j]] : -1;
    return out->ready;
}
