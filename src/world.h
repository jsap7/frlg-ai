// world.h: Kanto as the bot can walk it. Each map is split into areas: the tiles you can walk between without
// leaving the map. Walls, water, ledges and the trees, rocks and boulders that take an HM split a map (Route 2 is
// three pieces until you can Cut), and areas link up through doors, map edges and ledges (which go one way). Routes
// are planned area to area, so a map's far side doesn't count as reachable just because the map is.
#pragma once
#include "fr.h"
#include <stddef.h>

typedef struct {
    int map, area;   /* where it ends up: map as group << 8 | num */
    int doors;       /* doors and map edges crossed on the way; 0 when it's all on this map */
    FRExit hop;      /* the first of them */
    int hopArea;     /* the area that one lands in */
    int hopMap;      /* ...on that map (for an elevator's door, the floor picked: see worldElevator) */
    char plan[160];  /* the maps on the way, for showing: "Route 2 → Viridian City → Viridian City · Mart" */
} WorldRoute;

enum { WORLD_SAFARI_FEE = 500 }; /* a Safari Zone trip: without it, its desk is a wall (all of the Safari Zone out of reach) */

/* The nearest place `accept` likes, crossing at most maxDepth doors and edges from where the player stands. */
bool worldRoute(FR *fr, int map, int x, int y, int maxDepth, bool (^accept)(int map, int area), WorldRoute *out);
void worldBlock(FR *fr, int map, int area, const FRExit *exit, long until); /* leave that way out of this run's routes until
                                                                               that frame, after finding it shut (a guard, a scene) */
void worldReach(FR *fr, int map, int x, int y, int maxDepth, void (^visit)(int map, int area, int depth)); /* every area within
                                                                                                         reach, nearest first */
void worldForget(FR *fr); /* a new game: nothing's shut */
int worldArea(FR *fr, int map, int x, int y, bool orBeside); /* the area a tile is in (or, orBeside, one next to it, for a
                                                                door in a wall); 0 for none */
int worldGrass(FR *fr, int map, int area);    /* tiles wild Pokémon turn up on (tall grass, a cave's floor) in an area;
                                                 area 0: in the whole map */
bool worldWildTile(FR *fr, int map, int x, int y); /* that tile's one of them */
int worldWet(FR *fr, int map, int area);      /* water wild Pokémon turn up on, surfing, in an area (one of water: Surf's) */
bool worldWetTile(FR *fr, int map, int x, int y); /* that tile's one of them */
int worldShore(FR *fr, int map, int area);    /* tiles in an area to fish from: beside water a rod reaches */
bool worldObstacle(FR *fr, uint32_t script); /* an object that takes an HM (a Cut tree, a Rock Smash rock, a boulder) or the
                                                story to clear (a sleeping Snorlax) */
bool worldCanCut(FR *fr);                     /* the badge for Cut, and someone who knows it */
bool worldCanSurf(FR *fr);                    /* ...and for Surf */
bool worldCanSmash(FR *fr);                   /* the badge for Rock Smash, and someone who knows it */
bool worldCanClimb(FR *fr);                   /* ...for Waterfall: up a waterfall, from the water at its foot */
bool worldCuttable(FR *fr, uint32_t script);  /* a Cut tree, and Cut to clear it: not in the way */
void worldPretty(const char *label, char *out, size_t size); /* "PalletTown_ProfessorOaksLab" as "Pallet Town · Professor Oaks Lab" */
bool worldElevator(FR *fr, int map); /* a map whose door goes to the floor picked on its panel (the Rocket Hideout's lift) */
int worldFloors(FR *fr, int elevator, int *maps, int max); /* the floors it goes to, as its panel lists them (by map number) */
