// frontier.c: see frontier.h. world.c says which areas are in reach; each map's encounter table and placed objects say
// what's in them. Gym leaders aren't listed: beating one is the story step the frontier leads up to.
#include "frontier.h"
#include "dex.h"
#include "world.h"
#include <stdio.h>
#include <string.h>

/* By kind, what's left first. */
static void sortItems(Frontier *out) {
    for (int i = 1; i < out->count; i++)
        for (int j = i; j > 0; j--) {
            FrontierItem *a = &out->items[j - 1], *b = &out->items[j];
            if (a->kind < b->kind || (a->kind == b->kind && a->done <= b->done)) break;
            FrontierItem t = *a;
            *a = *b, *b = t;
        }
}

static void add(Frontier *f, FrontierItem item) {
    if (f->count >= FRONTIER_MAX) { /* full (from a hub like Saffron, of what's done): what's still to do goes in over the
                                       last of those, or a kept trainer one door further off drops out and plans flip */
        int last = f->count - 1;
        while (last >= 0 && !f->items[last].done) last--;
        if (item.done || last < 0) return;
        FrontierItem *old = &f->items[last];
        f->kinds[old->kind]--, f->done--, f->kindsDone[old->kind]--;
        *old = f->items[--f->count];
    }
    f->items[f->count++] = item;
    f->kinds[item.kind]++;
    if (item.done) f->done++, f->kindsDone[item.kind]++;
}

void frontierScan(FR *fr, int map, int x, int y, int depth, Frontier *out) {
    memset(out, 0, sizeof *out);
    static _Thread_local int reached[512][2]; /* thread-local: each run plays on its own thread */
    __block int n = 0;
    worldReach(fr, map, x, y, depth, ^(int m, int a, int d) {
        if (n < 512) reached[n][0] = m, reached[n][1] = a, n++;
    });

    /* Pokémon in each area in reach, at their best odds: in its grass (or a cave's floor), on its water (with Surf), from
       its shore (with a rod). Still to do while the Pokédex plan wants them now (dex.h): a rare one that can be got later
       some other way isn't. */
    const DexPlan *plan = dexNow(fr);
    for (int i = 0; i < n; i++) {
        int m = reached[i][0], a = reached[i][1];
        for (int how = DEX_GRASS; how <= DEX_SUPER_ROD; how++) {
            if (!(how == DEX_GRASS ? worldGrass(fr, m, a) : how == DEX_SURF ? worldWet(fr, m, a) : worldShore(fr, m, a))) continue;
            FRWild wild[16];
            int k = dexWildAt(fr, m, how, wild, 16);
            for (int j = 0; j < k; j++) {
                int seen = -1;
                for (int c = 0; c < out->count; c++)
                    if (out->items[c].kind == FRONTIER_CATCH && out->items[c].species == wild[j].species) seen = c;
                if (seen >= 0) {
                    if (wild[j].percent > out->items[seen].odds) out->items[seen].odds = wild[j].percent, out->items[seen].map = m;
                    continue;
                }
                FrontierItem item = {FRONTIER_CATCH, frOwned(fr, wild[j].species) || !dexWanted(plan, wild[j].species), m, 0, 0, wild[j].species,
                                     wild[j].percent};
                frSpeciesName(fr, wild[j].species, item.name);
                add(out, item);
            }
        }
    }

    /* Trainers and item balls placed where it can walk. */
    static _Thread_local FRMap placed;
    for (int i = 0; i < n; i++) {
        int m = reached[i][0], first = 1;
        for (int j = 0; j < i; j++) first &= reached[j][0] != m;
        if (!first || !frMapAt(fr, m >> 8, m & 255, &placed)) continue;
        for (int t = 0; t < placed.templateCount; t++) {
            int area = worldArea(fr, m, placed.templates[t].x, placed.templates[t].y, true), inReach = 0;
            for (int j = 0; j < n; j++) inReach |= reached[j][0] == m && reached[j][1] == area;
            if (!area || !inReach) continue;
            bool hidden = placed.templates[t].flag && frFlag(fr, placed.templates[t].flag);
            FrontierItem item = {0, false, m, placed.templates[t].x, placed.templates[t].y};
            int trainer = frTrainerId(fr, placed.templates[t].script), ball = frScriptItem(fr, placed.templates[t].script);
            const char *sym = frSymName(fr, placed.templates[t].script);
            item.script = placed.templates[t].script, item.trainer = trainer, item.flag = placed.templates[t].flag;
            if (trainer > 0) {
                frTrainerName(fr, trainer, item.name);
                if (!strncmp(item.name, "LEADER", 6)) continue;
                item.kind = FRONTIER_TRAINER, item.done = frTrainerBeaten(fr, trainer);
                if (hidden && !item.done) continue;
            } else if (ball > 0) {
                item.kind = FRONTIER_ITEM, item.done = hidden;
                frItemName(fr, ball, item.name);
            } else if (sym && !strncmp(sym, "MtMoon_", 7) && strstr(sym, "Fossil")) {
                /* Mt. Moon's fossils: take one (the Super Nerd takes the other), and the way on opens; the one this run's slot
                   takes (dexChoice: every run took the Dome, the nearer, and no run had Omanyte), the other left be */
                int mine = dexChoice(fr, 2);
                item.kind = FRONTIER_ITEM, item.done = hidden || (mine && mine != (strstr(sym, "Dome") ? 140 : 138));
                snprintf(item.name, sizeof item.name, "%s", strstr(sym, "Dome") ? "DOME FOSSIL" : "HELIX FOSSIL");
            } else if (sym && strstr(sym, "_FossilScie")) { /* (symbol names stop at 63 characters: ..._FossilScientist) */
                /* Cinnabar's lab revives a fossil held (the first of these: his menu's first choice). He takes it and
                   sets 0x406A to 1, the lab entrance sets it to 2 on the way back in, and then he hands the Pokémon over
                   (0x4069 says which fossil it was). In between, and with no fossil, there's nothing to do here: it's listed
                   done (left out, frontierKeep would bring the last one back as still to do). */
                static const char *fossils[] = {"HELIX FOSSIL", "DOME FOSSIL", "OLD AMBER"};
                int stage = frVar(fr, 0x406A), last = frVar(fr, 0x4069) - 1, which = stage == 2 ? last : -1;
                for (int k = 0; k < 3 && stage == 0 && which < 0; k++)
                    if (frHasItem(fr, frItemId(fr, fossils[k]))) which = k;
                item.done = which < 0;
                if (item.done) which = last;
                if (which < 0 || which > 2) continue;
                item.kind = FRONTIER_ITEM;
                snprintf(item.name, sizeof item.name, "%s", fossils[which]);
            } else
                continue;
            add(out, item);
        }
    }

    sortItems(out);
}

static bool same(const FrontierItem *a, const FrontierItem *b) {
    return a->kind == b->kind && a->map == b->map && (a->kind == FRONTIER_CATCH ? a->species == b->species : a->script == b->script);
}

void frontierKeep(FR *fr, const Frontier *before, Frontier *now) {
    for (int i = 0; i < before->count; i++) {
        FrontierItem it = before->items[i];
        bool seen = false;
        for (int j = 0; j < now->count && !seen; j++) seen = same(&it, &now->items[j]);
        if (seen || it.done) continue;
        if (it.kind == FRONTIER_TRAINER && frTrainerBeaten(fr, it.trainer)) continue;
        if (it.kind != FRONTIER_CATCH && it.flag && frFlag(fr, it.flag)) continue; /* (hidden for good since: run 3 stood at the Rocket
                                       Warehouse's door wanting a grunt its second admin's defeat had sent away, 0x88) */
        if (it.kind == FRONTIER_CATCH && (frOwned(fr, it.species) || !dexWanted(dexNow(fr), it.species))) continue;
        add(now, it);
    }
    sortItems(now);
}
