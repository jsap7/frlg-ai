// living.c: see living.h.
#include "living.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LAST = 150, INF = 1 << 30 };
enum { CATCH_FRAMES = 90000, HATCH_FRAMES = 30000, SEED_FRAMES = 40000, LATE_SEED_FRAMES = 150000, ONE_OFF_FRAMES = 20000 }; /* rough costs, in
                                       frames of play: a wild encounter and its balls cost about 900 (so 90000 over the odds), an egg 30000 (a walk for
                                       it and a walk for the hatch, several at once), a seed from another run (a first form, which its game hatches for
                                       the swap) a trip to a Cable Club or two, and a later stage of a family from another run a last resort */

typedef struct { int method, param; } Evo;

/* How each species is made by evolving (by the species it becomes), from the table's sources. */
static const Evo *evolutions(const DexTable *t) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static struct { const DexTable *t; Evo evo[DEX_SPECIES]; } cache[2];
    pthread_mutex_lock(&lock);
    int k = 0;
    while (k < 2 && cache[k].t && cache[k].t != t) k++;
    if (k < 2 && !cache[k].t) {
        cache[k].t = t;
        memset(cache[k].evo, 0, sizeof cache[k].evo);
        for (int i = 0; i < t->count; i++) {
            const DexSource *e = &t->sources[i];
            if (e->how == DEX_EVOLVE && e->species > 0 && e->species < DEX_SPECIES) cache[k].evo[e->species] = (Evo){e->method, e->param};
        }
    }
    const Evo *evo = k < 2 ? cache[k].evo : cache[1].evo;
    pthread_mutex_unlock(&lock);
    return evo;
}

/* What raising or using something to evolve it costs (frames): levels, a stone (bought or found), a trade (another run's cable), friendship
   (a baby that needs it is caught grown instead), or Tyrogue's, by its stats (two tries to get the one wanted). */
static int evolveCost(const Evo *e) {
    switch (e->method) {
    case 4: return 1200 * (e->param > 6 ? e->param - 5 : 1);
    case 8: case 9: case 10: case 11: case 12: case 13: case 14: return 2 * 1200 * (e->param > 6 ? e->param - 5 : 1);
    case 7: return 15000;
    case 5: return 30000;
    default: return 400000;
    }
}

static bool hatches(const DexTable *t, int parent, int egg) { /* what a parent's eggs are: its family's first (Nidoran♀'s are either) */
    return parent > 0 && parent < DEX_SPECIES && t->breeds[parent] && parent != t->ditto && (t->egg[parent] == egg || (t->egg[parent] == 29 && egg == 32));
}

void livingHeld(FR *fr, int held[DEX_SPECIES]) {
    memset(held, 0, sizeof(int) * DEX_SPECIES);
    FRMonData d;
    for (int i = 0; i < 6; i++) {
        int s = frPartyData(fr, i, &d) && !d.egg ? frNational(fr, d.speciesId) : 0;
        if (s > 0 && s < DEX_SPECIES) held[s]++;
    }
    static _Thread_local FRStored pc[420];
    for (int i = 0, n = frStored(fr, pc, 420); i < n; i++) {
        int s = frNational(fr, pc[i].speciesId);
        if (s > 0 && s < DEX_SPECIES) held[s]++;
    }
    int ditto = dexTable(fr)->ditto;
    FRDaycare dc;
    if (frDaycare(fr, &dc))
        for (int k = 0; k < 2; k++) {
            int s = dc.species[k] ? frNational(fr, dc.species[k]) : 0;
            if (s > 0 && s < DEX_SPECIES && s != ditto) held[s]++; /* (a parent away for an egg is held; Ditto stays with her) */
        }
}

void livingPlan(const DexTable *t, const int held[DEX_SPECIES], const uint8_t wild[DEX_SPECIES], const uint8_t oneOff[DEX_SPECIES], const uint8_t ext[DEX_SPECIES],
                Living *out) {
    memset(out, 0, sizeof *out);
    const Evo *evo = evolutions(t);
    int depth[DEX_SPECIES], use[DEX_SPECIES] = {0}, acq[DEX_SPECIES];
    bool hatchable[DEX_SPECIES] = {0}; /* some family member's egg is one: a first form, or a baby (Tyrogue's from Hitmonlee) */
    for (int p = 1; p < DEX_SPECIES; p++)
        if (t->breeds[p] && p != t->ditto && t->egg[p] > 0 && t->egg[p] < DEX_SPECIES) hatchable[t->egg[p]] = true, hatchable[32] |= t->egg[p] == 29;
    for (int s = 1; s < DEX_SPECIES; s++) {
        int d = 0;
        for (int c = s; t->parent[c] && d < 5; c = t->parent[c]) d++;
        depth[s] = d;
        out->held[s] = held[s] > 32000 ? 32000 : held[s];
        out->need[s] = s <= LAST;
    }
    /* What it'd cost to get one of each, the cheapest way (a first form's egg, or any species caught, or one before it evolved) */
    for (int d = 0; d < 6; d++)
        for (int s = 1; s < DEX_SPECIES; s++) {
            if (depth[s] != d) continue;
            int best = INF;
            if (wild[s]) best = CATCH_FRAMES / wild[s];
            if (!d && hatchable[s] && s != t->ditto && HATCH_FRAMES < best) best = HATCH_FRAMES;
            if (d && t->parent[s] && acq[t->parent[s]] < INF && acq[t->parent[s]] + evolveCost(&evo[s]) < best) best = acq[t->parent[s]] + evolveCost(&evo[s]);
            int other = !d && hatchable[s] ? SEED_FRAMES : !d ? ONE_OFF_FRAMES : LATE_SEED_FRAMES; /* (a first form: a seed, which the other run hatches; one that
                                       doesn't breed (a legendary): its one-off; any later stage: a seed of it, the last resort) */
            if (other < best) best = other;
            if (oneOff[s] == 1 && ONE_OFF_FRAMES < best) best = ONE_OFF_FRAMES; /* (one open now: a gift, a battle, a trade, a fossil, a prize it can pay for) */
            acq[s] = best;
        }
    /* From the last stages back to the first: how many it should end with, and how the missing ones are got; an evolution uses up one of
       the one before it, which is then one more to get there */
    for (int d = 5; d >= 0; d--)
        for (int s = 1; s < DEX_SPECIES; s++) {
            if (depth[s] != d) continue;
            bool can = held[s] > 0 || wild[s] > 0; /* (seeds for others: spares of what it holds, or catches, or hatches from a family it holds) */
            for (int p = 1; p < DEX_SPECIES && !can && !d; p++) can = hatches(t, p, s) && held[p] > 0;
            out->ext[s] = can ? ext[s] : 0;
            out->keep[s] = out->need[s] + use[s] + out->ext[s];
            out->make[s] = out->keep[s] > out->held[s] ? out->keep[s] - out->held[s] : 0;
            if (!out->make[s]) continue;
            int best = INF, how = !d && !hatchable[s] ? LV_ONEOFF : LV_SEED, from = 0;
            if (wild[s]) best = CATCH_FRAMES / wild[s], how = LV_CATCH;
            if (!d && hatchable[s] && s != t->ditto && HATCH_FRAMES < best)
                for (int p = 1; p < DEX_SPECIES; p++)
                    if (hatches(t, p, s) && held[p] > 0) {
                        best = HATCH_FRAMES, how = LV_HATCH, from = p; /* (a parent held: the Day Care's, the party's, the PC's) */
                        break;
                    }
            if (d && t->parent[s]) {
                int q = t->parent[s], cost = acq[q] < INF ? acq[q] + evolveCost(&evo[s]) : INF;
                if (cost < best) best = cost, how = LV_EVOLVE, from = q;
            }
            int other = !d && hatchable[s] ? SEED_FRAMES : !d ? ONE_OFF_FRAMES : LATE_SEED_FRAMES;
            if (other < best) best = other, how = !d && !hatchable[s] ? LV_ONEOFF : LV_SEED, from = 0;
            if (oneOff[s] == 1 && ONE_OFF_FRAMES < best) best = ONE_OFF_FRAMES, how = LV_ONEOFF, from = 0;
            if (how == LV_ONEOFF && !oneOff[s]) how = LV_GONE; /* (nothing that doesn't breed, or that no source is left for: a legendary that's been fought; one
                                       that's waiting on something (the Cerulean Cave, the money) stays a one-off) */
            out->how[s] = how, out->from[s] = from;
            if (how == LV_EVOLVE) use[from] += out->make[s];
        }
    /* (a parent's keep depends on its children's, which come first in this order: a species at depth 0 is last) */
    for (int s = 1; s <= LAST; s++) {
        out->missing += !held[s];
        out->have += held[s] > 0;
    }
}

static _Thread_local struct { FR *fr; long at; bool on; } seen; /* livingOn's answer, kept 60 frames (livingForget drops it: a game just loaded is at frame 0, wherever it is) */

bool livingOn(FR *fr) {
    long f = frFrames(fr);
    if (seen.fr == fr && f >= seen.at && f - seen.at < 60) return seen.on;
    seen.fr = fr, seen.at = f, seen.on = false;
    const char *off = getenv("FR_LIVING");
    if (off && off[0] == '0') return false;
    if (!frFlag(fr, 0x82C)) return false;
    for (int s = 1; s <= LAST; s++)
        if (!frOwned(fr, s)) return false;
    return seen.on = true;
}

static _Thread_local struct {
    FR *fr;
    long at;
    Living plan;
} cached;

void livingStore(FR *fr, const Living *plan) {
    cached.plan = *plan, cached.fr = fr, cached.at = frFrames(fr);
}

const Living *livingNow(FR *fr) {
    long f = frFrames(fr);
    if (cached.fr != fr || f < cached.at || f - cached.at > 60) dexNow(fr); /* (the plan works it out, with the one-off ways: see dex.c; it replans as what's held
                                       changes, so a catch is seen within a second or two) */
    if (cached.fr != fr) { /* (not in the living dex: nothing was stored; a plain plan of what's held, for a caller that asks anyway) */
        int held[DEX_SPECIES];
        uint8_t wild[DEX_SPECIES], none[DEX_SPECIES] = {0};
        livingHeld(fr, held);
        dexWildOdds(fr, wild);
        livingPlan(dexTable(fr), held, wild, none, none, &cached.plan);
        cached.fr = fr, cached.at = f;
    }
    return &cached.plan;
}

void livingForget(FR *fr) {
    if (cached.fr == fr) cached.fr = NULL;
    if (seen.fr == fr) seen.fr = NULL;
}

bool livingSpare(FR *fr, int national) {
    if (national <= 0 || national >= DEX_SPECIES) return false;
    const Living *lv = livingNow(fr);
    return lv->held[national] > lv->need[national]; /* (more than the one: the evolutions' material and the seeds kept for others are spare too, as far as evolving goes) */
}

bool livingAllows(FR *fr, int from, int into) {
    (void)into;
    if (getenv("FR_KEEPALL")) return false; /* TEST: every evolution is stopped (to see B stop one) */
    return livingSpare(fr, from);
}

int livingMakes(FR *fr, int from) {
    if (!livingSpare(fr, from)) return 0;
    const Living *lv = livingNow(fr);
    for (int s = 1; s < DEX_SPECIES; s++)
        if (lv->how[s] == LV_EVOLVE && lv->from[s] == from && lv->make[s] > 0) return s;
    return 0;
}

bool livingWants(FR *fr, int from, int into) {
    if (!livingSpare(fr, from) || into <= 0 || into >= DEX_SPECIES) return false;
    const Living *lv = livingNow(fr);
    return lv->how[into] == LV_EVOLVE && lv->from[into] == from && lv->make[into] > 0;
}

int livingGive(FR *fr, int national) {
    if (national <= 0 || national >= DEX_SPECIES) return 0;
    const Living *lv = livingNow(fr);
    int spare = lv->held[national] - (lv->keep[national] - lv->ext[national]); /* (what's kept for others is what's given: the seeds) */
    return spare > 0 ? spare : 0;
}

void livingSummary(FR *fr, char *out, size_t size) {
    const Living *lv = livingNow(fr);
    int how[8] = {0};
    for (int s = 1; s <= LAST; s++)
        if (lv->make[s] > 0) how[lv->how[s]] += lv->make[s];
    snprintf(out, size, "Living dex %d/%d: %d to catch, %d to hatch, %d to evolve, %d from other runs, %d one-offs, %d gone", lv->have, LAST, how[LV_CATCH], how[LV_HATCH],
             how[LV_EVOLVE], how[LV_SEED], how[LV_ONEOFF], how[LV_GONE]);
}
