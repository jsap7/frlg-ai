// team.c: see team.h. A fight is played out on averages: each side uses its strongest hit every turn, the faster one
// first. A foe that knows Recover (or another move that heals half) uses it when it's below half, up to three times,
// and the trainer's healing items go on their last Pokémon once it drops below a quarter. Their hits count 10% harder
// than the average roll, and the pick has to finish with a quarter of its HP: crits, misses and stat moves aren't
// played out.
#include "team.h"
#include "bot.h"
#include <math.h>
#include <string.h>

enum { RECOVER_EFFECT = 32, EVASION_UP = 16, EVASION_UP_2 = 108, ACCURACY_DOWN = 23, MAX_CLIMB = 30 }; /* levels to look ahead */

/* A battler as the game would build it: IVs as given, no EVs, no stat changes. */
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
    for (int s = 0; s < 8; s++) out->stages[s] = 6;
    for (int k = 0; k < 4; k++) {
        FRMove m;
        if (!moves[k] || !frMoveInfo(fr, moves[k], &m)) continue;
        out->moves[k] = moves[k], out->pp[k] = m.pp ? m.pp : 1;
        out->power[k] = m.power > 1 ? m.power : 0; /* power 1: fixed or level-based damage, not modeled */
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

/* A move's worth, for keeping four: power x the same-type bonus x accuracy; moves that don't hit (or hit for a fixed
   amount) count 0. */
static double worth(FR *fr, int move, const FRSpecies *sp) {
    FRMove m;
    if (!frMoveInfo(fr, move, &m) || m.power <= 1) return 0;
    return m.power * (m.type == sp->types[0] || m.type == sp->types[1] ? 1.5 : 1) * (m.accuracy ? m.accuracy : 100) / 100.0;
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
