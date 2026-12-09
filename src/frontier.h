// frontier.h: everything a run can reach right now that's still to do: Pokémon to catch (in the grass, on the water, from
// the shore) that the Pokédex plan wants now, trainers to beat and item balls to pick up, within a few doors and map edges
// of where it stands.
#pragma once
#include "fr.h"

enum { FRONTIER_CATCH, FRONTIER_TRAINER, FRONTIER_ITEM };
enum { FRONTIER_MAX = 96 };

typedef struct {
    int kind;
    bool done;
    int map, x, y;    /* where: the map (group << 8 | num) and, for trainers and items, the tile */
    int species, odds; /* catch: which (its national number), and its best odds per encounter where it turns up */
    uint32_t script;   /* trainers and items: the object's script, which finds it on its map */
    int trainer;       /* a trainer's id */
    char name[32];
    int flag;          /* trainers and items: the flag that hides the object (0 if none): set, it's gone for good */
} FrontierItem;

typedef struct {
    int count, done, kinds[3], kindsDone[3];
    FrontierItem items[FRONTIER_MAX];
} Frontier;

void frontierScan(FR *fr, int map, int x, int y, int depth, Frontier *out);
/* What an earlier scan (from elsewhere) found still to do that this one doesn't reach, added back: once seen, a trainer
   or an item stays a goal until it's done, so plans don't flip as the scan's horizon moves with the player; or until its
   object's hidden for good (its flag set: the Rocket Warehouse's grunts, once its second admin's beaten). */
void frontierKeep(FR *fr, const Frontier *before, Frontier *now);
