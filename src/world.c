// world.c: see world.h. A map is read from ROM the first time a route reaches it, split into areas by flood fill,
// and kept. Its links to other maps are worked out the first time a route passes through it. Each run keeps its own
// world: the guards that turn you back until you have a badge (Pewter's gym guide, the League gates) are walls for a
// run without it, so a run's areas are worked out again whenever its badges or story move on.
#include "world.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LEDGE = -1, MAX_NODES = 1 << 16 };
static const int DX[4] = {0, 0, -1, 1}, DY[4] = {1, -1, 0, 0};

typedef struct { int area, exit, map, toArea; } Link; /* exit: an index into the map's exits, or LEDGE */
typedef struct {
    bool linked;
    int width, height, areas, base; /* base: the search's node for area 0, so area a is node base + a */
    uint16_t *area;                 /* [y * width + x]: which area a tile is in, 0 for walls and the like */
    uint8_t *level;                 /* [y * width + x]: its elevation (see frLevels) */
    int *grass;                     /* [area]: tiles wild Pokémon turn up on, [0] for the whole map */
    int *wet, *shore;               /* [area]: water they turn up on (an area of water: only with Surf); tiles to fish from */
    uint8_t *land;                  /* [y * width + x]: wild Pokémon turn up there: 1 on land (tall grass, a cave's floor), 2 on
                                       water */
    int exitCount, doorCount, doors[FR_MAX_EVENTS][2];
    bool dead[FR_MAX_EVENTS];       /* a door on plain floor: only somewhere to arrive (the dead tiles of an exit mat) */
    bool elevator;                  /* its door goes to whichever floor its panel (a "FloorSelect" sign) is set to */
    FRExit exits[64];
    int linkCount, linkCapacity;
    Link *links;
} Place;

typedef struct {
    FR *fr;
    uint32_t story;         /* a hash of its badges and story variables, as they were when its areas were worked out */
    long checked;           /* the frame the story was last checked on */
    Place *places[1 << 16]; /* by group << 8 | num */
    int nodes, nodeMap[MAX_NODES];
} World;
/* Each run plays on its own thread, so all the planner's working state is per thread. */
static _Thread_local World *worlds[4], *W; /* W: the run being planned for */
static _Thread_local int worldCount;
static _Thread_local struct { FR *fr; int map, area, exit; long until; } blocks[256]; /* ways out a run found shut, for a while */
static _Thread_local int blockCount;
static _Thread_local int *keys, keyCount, keyRoom; /* flags the way depends on: an elevator panel's key, the Bicycle, the hide
                                                 flag of something lying across a road (Snorlax), what a map's ON_LOAD checks (a
                                                 card-key door, the Mansion's switch). As many as it meets: there were 32, filled
                                                 in a run's first game minute, and any after (Silph Co's doors, the Bicycle, the
                                                 Mansion's switch 0x26C) went unwatched, the planner keeping a floor as it first
                                                 saw it */

static void keyFlag(int flag) {
    int k = 0;
    while (k < keyCount && keys[k] != flag) k++;
    if (k < keyCount) return;
    if (keyCount == keyRoom) keys = realloc(keys, (keyRoom = keyRoom ? keyRoom * 2 : 64) * sizeof *keys);
    keys[keyCount++] = flag;
}

static uint32_t storyOf(FR *fr) { /* FNV-1a over the badge flags, the story variables past the temporary ones, and Cut */
    uint32_t h = 2166136261u;
    h = (h ^ worldCanCut(fr)) * 16777619u;
    h = (h ^ worldCanSmash(fr)) * 16777619u;
    h = (h ^ worldCanSurf(fr)) * 16777619u;
    h = (h ^ worldCanClimb(fr)) * 16777619u;
    for (int i = 0; i < 8; i++) h = (h ^ frFlag(fr, 0x820 + i)) * 16777619u;
    for (int v = 0x4010; v < 0x4100; v++) h = (h ^ frVar(fr, v)) * 16777619u;
    for (int i = 0; i < keyCount; i++) h = (h ^ frFlag(fr, keys[i]) << 1) * 16777619u;
    h = (h ^ (frMoney(fr) >= WORLD_SAFARI_FEE)) * 16777619u; /* (the Safari Zone's desk: see gate) */
    return h;
}

static void use(FR *fr) {
    if (W && W->fr == fr && W->checked == frFrames(fr)) return;
    W = NULL;
    for (int i = 0; i < worldCount && !W; i++)
        if (worlds[i]->fr == fr) W = worlds[i];
    if (!W) {
        W = worlds[worldCount < 4 ? worldCount++ : 3] = calloc(1, sizeof *W);
        W->fr = fr, W->nodes = 1, W->story = storyOf(fr);
    }
    W->checked = frFrames(fr);
    uint32_t story = storyOf(fr);
    if (story == W->story) return;
    for (int m = 0; m < (1 << 16); m++) {
        Place *p = W->places[m];
        if (!p) continue;
        free(p->area), free(p->level), free(p->grass), free(p->wet), free(p->shore), free(p->land), free(p->links), free(p);
        W->places[m] = NULL;
    }
    W->nodes = 1, W->story = story;
}

static bool guarding(const char *name) { return name && (strstr(name, "Guard") || strstr(name, "Guide") || strstr(name, "Locked")); }

enum { GOT_BICYCLE = 0x271, GOT_TEA = 0x2A6, WARP_PAD = 0x67 };

/* A trigger tile that turns you back (a guard's, a guide's, a locked door's), while active, and, if it names a badge,
   until you have it; Cycling Road's gates, until you have the Bicycle; Saffron's, until you have the Tea; the Safari Zone's
   desk, without the money for a trip. */
static bool gate(FR *fr, const FRMap *m, int i) {
    static const char *badges[] = {"Boulder", "Cascade", "Thunder", "Rainbow", "Soul", "Marsh", "Volcano", "Earth"};
    const char *name = m->coords[i].active ? frSymName(fr, m->coords[i].script) : NULL;
    if (name && strstr(name, "NeedBike")) return keyFlag(GOT_BICYCLE), !frFlag(fr, GOT_BICYCLE);
    if (name && strstr(name, "SafariZone_Entrance_EventScript_EntryTrigger")) return frMoney(fr) < WORLD_SAFARI_FEE; /* (only active
                                    on the way in: mid-trip they're off) the attendant sends you back without ₽500, so all of the
                                    Safari Zone is out of reach till there's the money (run 2, ₽30 after the Hall of Fame, walked up
                                    to the desk for a Nugget in there and back, for days) */
    if (name && strstr(name, "Entrance_EventScript_GuardTrigger")) return keyFlag(GOT_TEA), !frFlag(fr, GOT_TEA); /* Saffron's
                                    gates: with the Tea, stepping on one hands it over and opens all four */
    /* Gym doors whose locks are only worked out on arriving in town (a temporary var, or one set then): Cinnabar's opens
       with the Secret Key (its ball's flag, 0x1A8), Viridian's with badges 2 to 7 */
    if (name && !strcmp(name, "CinnabarIsland_EventScript_GymDoorLocked")) return keyFlag(0x1A8), !frFlag(fr, 0x1A8);
    if (name && !strcmp(name, "ViridianCity_EventScript_GymDoorLocked")) {
        bool all = true;
        for (int b = 1; b < 7; b++) all &= frFlag(fr, 0x820 + b);
        return !all;
    }
    if (!guarding(name)) return false;
    for (int b = 0; b < 8; b++)
        if (strstr(name, badges[b])) return !frFlag(fr, 0x820 + b);
    return true;
}

static int ledgeWay(int behavior) {
    return behavior == FR_LEDGE_SOUTH ? 0 : behavior == FR_LEDGE_NORTH ? 1 : behavior == FR_LEDGE_WEST ? 2 : behavior == FR_LEDGE_EAST ? 3 : -1;
}

static void addLink(Place *p, int area, int exit, int map, int toArea) {
    for (int i = 0; i < p->linkCount; i++)
        if (p->links[i].area == area && p->links[i].exit == exit && p->links[i].toArea == toArea) return;
    if (p->linkCount == p->linkCapacity) p->links = realloc(p->links, (p->linkCapacity = p->linkCapacity * 2 + 16) * sizeof *p->links);
    p->links[p->linkCount++] = (Link){area, exit, map, toArea};
}

static int areaAt(const Place *p, int x, int y) { return x >= 0 && y >= 0 && x < p->width && y < p->height ? p->area[y * p->width + x] : 0; }

static int areaNear(const Place *p, int x, int y) {
    if (areaAt(p, x, y)) return areaAt(p, x, y);
    for (int d = 0; d < 4; d++)
        if (areaAt(p, x + DX[d], y + DY[d])) return areaAt(p, x + DX[d], y + DY[d]);
    return 0;
}

static bool partyKnows(FR *fr, int move) {
    FRState s;
    frState(fr, &s);
    for (int i = 0; i < s.partyCount; i++)
        for (int k = 0; k < 4; k++)
            if (s.party[i].moves[k] == move) return true;
    return false;
}

bool worldCanCut(FR *fr) { return frFlag(fr, 0x821) && partyKnows(fr, 15); } /* the Cascade Badge, and Cut in the party */
bool worldCanSurf(FR *fr) { return frFlag(fr, 0x824) && partyKnows(fr, 57); } /* the Soul Badge, and Surf */

bool worldCanSmash(FR *fr) { return frFlag(fr, 0x825) && partyKnows(fr, 249); } /* the Marsh Badge, and Rock Smash */

bool worldCanClimb(FR *fr) { return frFlag(fr, 0x826) && partyKnows(fr, 127); } /* the Volcano Badge, and Waterfall */

bool worldCuttable(FR *fr, uint32_t script) { /* (a Rock Smash rock too, with Rock Smash: faced, A, YES, the same way) */
    static _Thread_local uint32_t tree, rock;
    if (!tree) tree = frSym(fr, "EventScript_CutTree"), rock = frSym(fr, "EventScript_RockSmash");
    return script && ((script == tree && worldCanCut(fr)) || (script == rock && worldCanSmash(fr)));
}

bool worldObstacle(FR *fr, uint32_t script) {
    static _Thread_local uint32_t scripts[3];
    if (!scripts[0])
        scripts[0] = frSym(fr, "EventScript_CutTree"), scripts[1] = frSym(fr, "EventScript_RockSmash"), scripts[2] = frSym(fr, "EventScript_StrengthBoulder");
    if (script && (script == scripts[0] || script == scripts[1] || script == scripts[2])) return true;
    /* and those who stand in the way until the story moves them: a sleeping Snorlax (the Poké Flute), Cerulean's
       policeman (Bill's), Saffron's Rocket grunts at the doors (Giovanni beaten in Silph Co), the guard in Cerulean Cave's
       doorway (after the Hall of Fame and the Sevii Islands) */
    const char *name = frSymName(fr, script);
    return name && (strstr(name, "_EventScript_Snorlax") || strstr(name, "_EventScript_Policeman") || strstr(name, "SaffronCity_EventScript_RocketGrunt") ||
                    strstr(name, "_EventScript_CeruleanCaveGuard"));
}

static Place *load(FR *fr, int map) {
    if (W->places[map]) return W->places[map];
    Place *p = W->places[map] = calloc(1, sizeof *p);
    static _Thread_local FRMap m;
    if (!frMapAt(fr, map >> 8, map & 255, &m)) return p;
    frMapOnLoad(fr, &m, ^(int flag) { /* as it would be on arriving (a card-key door shut, a barrier up), rebuilt as those change */
        if (flag >= 0x20) keyFlag(flag);
    });
    int w = m.width, h = m.height, n = w * h;
    p->width = w, p->height = h;
    p->area = calloc(n, sizeof *p->area);
    p->level = malloc(n);
    memcpy(p->level, m.elevation, n);
    const char *label = frMapLabel(fr, map >> 8, map & 255);
    if (!strncmp(label, "SeafoamIslands_B", 16)) { /* Seafoam's floors below: currents sweep you along until a chain of boulders
                                                      stops them (B3F's, flag 0x2D2; B4F's, the last, 0x2D3); until then Route 21
                                                      is the way south. After the Hall of Fame, B1F to B3F for the boulders
                                                      (see STORY), B4F once its current's stopped. */
        keyFlag(0x2D3), keyFlag(0x2D2), keyFlag(0x82C);
        bool post = frFlag(fr, 0x82C), b3 = !strcmp(label, "SeafoamIslands_B3F"), b4 = !strcmp(label, "SeafoamIslands_B4F");
        bool open = frFlag(fr, 0x2D3) || post; /* (B3F's and B4F's ground too: their currents' tiles, 0x50-0x53, aren't surfed;
                                       the ladders down from B2F's pockets land there, and lead on) */
        (void)b3, (void)b4;
        if (!open) return p;
    }

    /* Water's a way of its own with Surf (not where it pushes you along): the two only join where you can get on (onto water
       you can start surfing on, from ground at the usual level, 3) and off (onto ground at level 3). */
    static _Thread_local uint8_t open[128 * 128], sea[128 * 128];
    bool surf = worldCanSurf(fr);
    bool calm = (!strcmp(label, "SeafoamIslands_B3F") && frFlag(fr, 0x2D2)) || (!strcmp(label, "SeafoamIslands_B4F") && frFlag(fr, 0x2D3)); /* the
                                       current stopped: its layout's swapped for one with still water (the ROM's still has the
                                       current's tiles), and Articuno's across it */
    for (int i = 0; i < n; i++) {
        sea[i] = surf && !m.wall[i] && m.water[i] && (!frRough(m.behavior[i]) || calm);
        open[i] = sea[i] || (!m.wall[i] && !m.water[i] && ledgeWay(m.behavior[i]) < 0 && frSpinWay(m.behavior[i]) < 0);
    }
    /* Ground at the water's level (1) beside it is the water's too: a surfer rides onto it, still surfing, and back off, and
       no one walking gets there (only off the water onto level 3). A few tiles in all, each shut in by water and walls:
       behind Vermilion's Fan Club, two on Route 12, One Island, Seafoam's floors below, the Memorial Pillar. Run 4 surfed
       onto Vermilion's, an area of its own that reached nothing, and gave up on Farfetch'd's trade from there. */
    for (bool more = surf; more;) {
        more = false;
        for (int i = 0; i < n; i++)
            for (int d = 0; d < 4 && open[i] && !sea[i] && !m.water[i] && m.elevation[i] == 1; d++) {
                int x = i % w + DX[d], y = i / w + DY[d], j = y * w + x;
                if (x >= 0 && y >= 0 && x < w && y < h && sea[j] && m.elevation[j] == 1) sea[i] = more = true;
            }
    }
    for (int i = 0; i < n; i++) /* a warp pad sends you off as you step on: never a way across */
        if (m.behavior[i] == WARP_PAD) open[i] = 0;
    for (int i = 0; i < m.templateCount; i++) { /* still there unless its flag hides it */
        int x = m.templates[i].x, y = m.templates[i].y;
        bool standing = m.templates[i].trainerType && frStanding(m.templates[i].movement); /* a trainer who never moves: beaten or
                                                                          not, still in the way (Silph Co 5F's grunts) */
        if ((!worldObstacle(fr, m.templates[i].script) && !standing) || worldCuttable(fr, m.templates[i].script)) continue;
        if (m.templates[i].flag >= 0x20) keyFlag(m.templates[i].flag); /* gone for good once set (temporary flags, under 0x20, reset
                                                                          as you leave: a smashed rock's) */
        if (x >= 0 && y >= 0 && x < w && y < h && !(m.templates[i].flag && frFlag(fr, m.templates[i].flag))) open[y * w + x] = 0;
    }
    bool gated = false; /* and while a gate's up, the guard or guide standing by it blocks the way too */
    for (int i = 0; i < m.coordCount; i++) {
        int x = m.coords[i].x, y = m.coords[i].y;
        if (x >= 0 && y >= 0 && x < w && y < h && gate(fr, &m, i)) open[y * w + x] = 0, gated = true;
    }
    for (int i = 0; gated && i < m.templateCount; i++) {
        int x = m.templates[i].x, y = m.templates[i].y;
        if (x >= 0 && y >= 0 && x < w && y < h && guarding(frSymName(fr, m.templates[i].script))) open[y * w + x] = 0;
    }
    static _Thread_local int queue[128 * 128];
    for (int i = 0; i < n && p->areas < 65535 && W->nodes + p->areas + 1 < MAX_NODES; i++) {
        if (!open[i] || p->area[i]) continue;
        int id = ++p->areas, head = 0, tail = 0;
        p->area[i] = id, queue[tail++] = i;
        while (head < tail) {
            int c = queue[head++], cx = c % w, cy = c / w;
            for (int d = 0; d < 4 && m.behavior[c] != FR_ICE; d++) { /* an area is what you can walk both ways between (each tile of
                                                                          sliding ice one of its own: see below) */
                int nx = cx + DX[d], ny = cy + DY[d], ni = ny * w + nx;
                if (nx >= 0 && ny >= 0 && nx < w && ny < h && open[ni] && !p->area[ni] && sea[ni] == sea[c] && frCanStep(m.behavior[c], m.behavior[ni], d) &&
                    frCanStep(m.behavior[ni], m.behavior[c], d ^ 1) && frLevels(m.elevation[c], m.elevation[ni]) && m.behavior[ni] != FR_ICE)
                    p->area[ni] = id, queue[tail++] = ni;
            }
        }
    }
    p->base = W->nodes;
    for (int a = 0; a <= p->areas; a++) W->nodeMap[W->nodes++] = map;
    p->grass = calloc(p->areas + 1, sizeof *p->grass);
    p->land = calloc(n, 1); /* by the metatiles' encounter type, not tall grass alone: a cave's floor counts, and Route 21
                               South (no grass, its land table never used) has none, where a run once paced the sand */
    p->wet = calloc(p->areas + 1, sizeof *p->wet), p->shore = calloc(p->areas + 1, sizeof *p->shore);
    for (int i = 0; i < n; i++) p->land[i] = frEncounterType(fr, map >> 8, map & 255, i % w, i / w);
    for (int i = 0; i < n; i++) {
        if (p->area[i] && p->land[i] == 1) p->grass[p->area[i]]++, p->grass[0]++;
        if (p->area[i] && p->land[i] == 2) p->wet[p->area[i]]++, p->wet[0]++;
        for (int d = 0; p->area[i] && !sea[i] && d < 4; d++) { /* ground beside water a rod can reach (not a current's) */
            int x = i % w + DX[d], y = i / w + DY[d], j = y * w + x;
            if (x >= 0 && y >= 0 && x < w && y < h && m.water[j] && !m.wall[j] && !frRough(m.behavior[j])) {
                p->shore[p->area[i]]++, p->shore[0]++;
                break;
            }
        }
    }

    for (int i = 0; surf && i < n; i++) /* getting on the water and off it */
        for (int d = 0; d < 4; d++) {
            int x = i % w + DX[d], y = i / w + DY[d], j = y * w + x;
            if (x < 0 || y < 0 || x >= w || y >= h || !p->area[i] || !p->area[j] || sea[i] == sea[j]) continue;
            int e = m.elevation[j];
            if (!sea[i] && m.elevation[i] == 3 && m.terrain[j] == 2 && e != 0 && e != 15 && e != 3) addLink(p, p->area[i], LEDGE, map, p->area[j]);
            if (sea[i] && e == 3) addLink(p, p->area[i], LEDGE, map, p->area[j]);
        }
    /* Waterfalls (rough water, not surfed): with Waterfall, from the water at a fall's foot up it to the water above (Icefall
       Cave's Entrance). One way: coming down is the game pushing you, not a way it plans. */
    for (int i = 0; surf && worldCanClimb(fr) && i < n; i++) {
        int x = i % w, y = i / w, top = y;
        if (m.behavior[i] != FR_WATERFALL || y + 1 >= h || m.behavior[i + w] == FR_WATERFALL) continue; /* (its foot) */
        while (top > 0 && m.behavior[(top - 1) * w + x] == FR_WATERFALL) top--;
        int below = areaAt(p, x, y + 1), above = areaAt(p, x, top - 1);
        if (below && above && below != above && sea[i + w] && sea[(top - 1) * w + x]) addLink(p, below, LEDGE, map, above);
    }

    /* Steps that only go one way (off a cliff's rim, say), like ledges: links between the areas they join. */
    for (int i = 0; i < n; i++)
        for (int d = 0; d < 4; d++) {
            int x = i % w + DX[d], y = i / w + DY[d], j = y * w + x;
            if (x < 0 || y < 0 || x >= w || y >= h || !p->area[i] || !p->area[j] || p->area[i] == p->area[j] || sea[i] != sea[j]) continue;
            if (m.behavior[i] == FR_ICE || m.behavior[j] == FR_ICE) continue; /* (a slide: below) */
            if (frCanStep(m.behavior[i], m.behavior[j], d) && frLevels(m.elevation[i], m.elevation[j])) addLink(p, p->area[i], LEDGE, map, p->area[j]);
        }
    /* Sliding ice (Icefall Cave B1F): from beside it or stopped on it, a slide its way till the next tile's in the way, or off
       the ice onto anything else; and off it a step. Each ice tile is an area of its own: somewhere a slide can stop. */
    for (int i = 0; i < n; i++)
        for (int d = 0; p->area[i] && d < 4; d++) {
            int x = i % w + DX[d], y = i / w + DY[d];
            if (x < 0 || y < 0 || x >= w || y >= h || !p->area[y * w + x] || p->level[y * w + x] != p->level[i]) continue;
            if (m.behavior[y * w + x] == FR_ICE) {
                for (int nx = x + DX[d], ny = y + DY[d]; m.behavior[y * w + x] == FR_ICE && nx >= 0 && ny >= 0 && nx < w && ny < h && p->area[ny * w + nx];
                     nx += DX[d], ny += DY[d])
                    x = nx, y = ny;
                if (p->area[y * w + x] != p->area[i]) addLink(p, p->area[i], LEDGE, map, p->area[y * w + x]);
            } else if (m.behavior[i] == FR_ICE)
                addLink(p, p->area[i], LEDGE, map, p->area[y * w + x]);
        }
    /* Spinning floor: from beside it to wherever the ride ends. */
    for (int i = 0; i < n; i++)
        for (int d = 0; d < 4 && p->area[i]; d++) {
            int x = i % w + DX[d], y = i / w + DY[d], lx, ly;
            if (x < 0 || y < 0 || x >= w || y >= h || frSpinWay(m.behavior[y * w + x]) < 0) continue;
            frSpinLanding(&m, x, y, ^bool(int bx, int by) { return m.wall[by * w + bx] || m.water[by * w + bx]; }, &lx, &ly);
            if (areaAt(p, lx, ly) && areaAt(p, lx, ly) != p->area[i]) addLink(p, p->area[i], LEDGE, map, areaAt(p, lx, ly));
        }
    /* Ledges: from the tile before one to the tile past it. */
    for (int i = 0; i < n; i++) {
        int d = ledgeWay(m.behavior[i]), x = i % w, y = i / w;
        int a = d < 0 ? 0 : areaAt(p, x - DX[d], y - DY[d]), b = d < 0 ? 0 : areaAt(p, x + DX[d], y + DY[d]);
        if (a && b && a != b) addLink(p, a, LEDGE, map, b);
    }
    for (int i = 0; i < m.signCount; i++) {
        const char *name = frSymName(fr, m.signs[i].script);
        if (!name || !strstr(name, "FloorSelect")) continue;
        if (strstr(name, "SilphCo") || strstr(name, "DepartmentStore")) continue; /* their floor lists run top floor first,
                                                                      against map order; the stairs reach every floor anyway */
        /* A panel that wants a key opens with "lockall; checkflag KEY; goto_if 0 (no key)": it runs once that's set. */
        uint32_t a = m.signs[i].script + (frRead(fr, m.signs[i].script, 1) == 0x69);
        int key = frRead(fr, a, 1) == 0x2B && frRead(fr, a + 3, 1) == 0x06 && frRead(fr, a + 4, 1) == 0 ? frRead(fr, a + 1, 2) : 0;
        if (key) keyFlag(key);
        p->elevator |= !key || frFlag(fr, key);
    }
    p->exitCount = frExits(fr, map >> 8, map & 255, p->exits, 64);
    /* Thin ice (Icefall Cave 1F's) cracks as you step on it and gives way the next time: down the hole its map's scripts warp
       you through (warphole) onto the same tile there. Each tile a way out of its own, like a door (warp -1: the same tile). */
    for (int i = 0, below = 0; i < n && p->exitCount < 64 && below >= 0; i++) {
        if (m.behavior[i] != FR_THIN_ICE && m.behavior[i] != FR_CRACKED_ICE) continue;
        if (!below) {
            __block int hole = -1;
            uint32_t scripts[16];
            for (int k = 0, count = frMapScripts(fr, map >> 8, map & 255, scripts, 16); k < count; k++)
                frScriptEach(fr, scripts[k], ^(uint32_t a, int op) {
                    if (op == 0x3C) hole = frRead(fr, a + 1, 1) << 8 | frRead(fr, a + 2, 1); /* warphole: its map's group, num */
                });
            if ((below = hole) < 0) break;
        }
        p->exits[p->exitCount++] = (FRExit){false, i % w, i / w, 0, 0, below >> 8, below & 255, -1};
    }
    p->doorCount = m.warpCount;
    for (int i = 0; i < m.warpCount; i++) {
        int x = m.warps[i].x, y = m.warps[i].y;
        p->doors[i][0] = x, p->doors[i][1] = y;
        /* A warp only works on a door, ladder, arrow, hole, pad, escalator or stair tile (0x60-0x6F; the Union Room's 0x71):
           the behaviors the game's warp checks compare against. Elsewhere it's only where you land (the Mansion's and
           Seafoam's holes come down on plain floor). */
        int behavior = x >= 0 && y >= 0 && x < w && y < h ? m.behavior[y * w + x] : 0x60;
        p->dead[i] = !(behavior >= 0x60 && behavior <= 0x6F) && behavior != 0x71;
        /* The S.S. Anne sails once you're off it with Cut (var 0x407E at 3: Vermilion's ticket check then turns you back
           at the dock). Its trainers left behind can't be reached; every new game's run stalled there for one. */
        if (frVar(fr, 0x407E) >= 3 && !strcmp(frMapLabel(fr, m.warps[i].group, m.warps[i].num), "SSAnne_Exterior")) p->dead[i] = true;
    }
    return p;
}

/* A door's links: from the area it's in (or each one beside it, for a door in a wall) to where it lands. */
static void doorLinks(Place *p, int exit, int map, int toArea) {
    int x = p->exits[exit].x, y = p->exits[exit].y;
    if (areaAt(p, x, y)) addLink(p, areaAt(p, x, y), exit, map, toArea);
    else
        for (int d = 0; d < 4; d++)
            if (areaAt(p, x + DX[d], y + DY[d])) addLink(p, areaAt(p, x + DX[d], y + DY[d]), exit, map, toArea);
}

static bool deadDoor(const Place *p, int x, int y) {
    for (int i = 0; i < p->doorCount; i++)
        if (p->doors[i][0] == x && p->doors[i][1] == y) return p->dead[i];
    return false;
}

/* An elevator's door leads to every floor with a door into it, arriving there. */
static void floorLinks(FR *fr, Place *p, int map, int exit) {
    FRExit there[64];
    for (int g = 0; g < 43; g++)
        for (int n = 0; n < 128; n++) {
            int w, h, count = frMapSize(fr, g, n, &w, &h) ? frExits(fr, g, n, there, 64) : 0;
            for (int i = 0; i < count; i++) {
                if (there[i].edge || (there[i].group << 8 | there[i].num) != map) continue;
                Place *q = load(fr, g << 8 | n);
                int b = areaNear(q, there[i].x, there[i].y);
                if (b) doorLinks(p, exit, g << 8 | n, b);
            }
        }
}

int worldFloors(FR *fr, int elevator, int *maps, int max) {
    FRExit there[64];
    int count = 0;
    for (int g = 0; g < 43; g++)
        for (int n = 0; n < 128 && count < max; n++) {
            int w, h, exits = frMapSize(fr, g, n, &w, &h) ? frExits(fr, g, n, there, 64) : 0;
            for (int i = 0; i < exits; i++)
                if (!there[i].edge && (there[i].group << 8 | there[i].num) == elevator) {
                    maps[count++] = g << 8 | n; /* in map order already */
                    break;
                }
        }
    return count;
}

bool worldElevator(FR *fr, int map) {
    use(fr);
    return load(fr, map)->elevator;
}

static void link(FR *fr, int map) {
    Place *p = load(fr, map);
    if (p->linked) return;
    p->linked = true;
    for (int i = 0; i < p->exitCount; i++) {
        const FRExit *e = &p->exits[i];
        if (e->group < 0 && p->elevator && !e->edge) floorLinks(fr, p, map, i);
        if (e->group < 0) continue; /* back where you came from: only known at the start */
        int to = e->group << 8 | e->num;
        Place *q = load(fr, to);
        if (!q->areas) continue;
        if (!e->edge) {
            if (deadDoor(p, e->x, e->y)) continue;
            if (e->warp >= q->doorCount) continue;
            int dx = e->warp < 0 ? e->x : q->doors[e->warp][0], dy = e->warp < 0 ? e->y : q->doors[e->warp][1]; /* (a hole: below) */
            if (areaAt(q, dx, dy)) doorLinks(p, i, to, areaAt(q, dx, dy));
            else { /* arriving on a tile that isn't floor (a warp pad, a door in a wall): any side of it on a level it reaches */
                bool landed = false;
                for (int d = 0; d < 4; d++) {
                    int x = dx + DX[d], y = dy + DY[d];
                    if (areaAt(q, x, y) && dx >= 0 && dy >= 0 && dx < q->width && dy < q->height &&
                        frLevels(q->level[dy * q->width + dx], q->level[y * q->width + x]))
                        doorLinks(p, i, to, areaAt(q, x, y)), landed = true;
                }
                /* Walled in all round, as in the Elite Four's rooms, which shut their doorway on load and walk you
                   in: the floor a few steps on. */
                for (int k = 2; k <= 3 && !landed; k++)
                    if (areaAt(q, dx, dy - k)) doorLinks(p, i, to, areaAt(q, dx, dy - k)), landed = true;
            }
            continue;
        }
        /* Along an edge, each border tile steps onto the neighbor's facing border, `offset` tiles along. */
        bool across = e->dir == FR_NORTH || e->dir == FR_SOUTH;
        int length = across ? p->width : p->height;
        for (int j = 0; j < length; j++) {
            int k = j - e->offset;
            if (k < 0 || k >= (across ? q->width : q->height)) continue;
            int x = across ? j : e->dir == FR_WEST ? 0 : p->width - 1, y = across ? (e->dir == FR_NORTH ? 0 : p->height - 1) : j;
            int qx = across ? k : e->dir == FR_WEST ? q->width - 1 : 0, qy = across ? (e->dir == FR_NORTH ? q->height - 1 : 0) : k;
            if (areaAt(p, x, y) && areaAt(q, qx, qy)) addLink(p, areaAt(p, x, y), i, to, areaAt(q, qx, qy));
        }
    }
}

static bool shut(FR *fr, int map, int area, int exit) {
    for (int i = 0; i < blockCount; i++)
        if (blocks[i].fr == fr && blocks[i].map == map && (blocks[i].area == area || !blocks[i].area) && blocks[i].exit == exit && frFrames(fr) < blocks[i].until)
            return true;
    return false;
}

void worldBlock(FR *fr, int map, int area, const FRExit *e, long until) {
    use(fr);
    Place *p = load(fr, map);
    if (!e->edge) area = 0; /* a door: shut from wherever it's reached (the way to it can cross areas: off the water to
                               Cerulean Cave's doorstep), area 0 standing for all of them. An edge spans areas: just this one. */
    for (int i = 0; i < p->exitCount; i++) {
        const FRExit *x = &p->exits[i];
        if (x->edge != e->edge || x->group != e->group || x->num != e->num || (e->edge ? x->dir != e->dir : x->x != e->x || x->y != e->y)) continue;
        int slot = 0; /* reuse this run's matching or expired slot, else the oldest */
        while (slot < blockCount && !(blocks[slot].fr == fr && blocks[slot].map == map && blocks[slot].area == area && blocks[slot].exit == i) &&
               !(blocks[slot].fr == fr && frFrames(fr) >= blocks[slot].until))
            slot++;
        if (slot == 256) slot = 0;
        if (slot == blockCount) blockCount++;
        blocks[slot].fr = fr, blocks[slot].map = map, blocks[slot].area = area, blocks[slot].exit = i, blocks[slot].until = until;
    }
}

void worldForget(FR *fr) {
    for (int i = 0; i < blockCount; i++)
        if (blocks[i].fr == fr) blocks[i].until = 0;
}

int worldArea(FR *fr, int map, int x, int y, bool orBeside) {
    use(fr);
    return orBeside ? areaNear(load(fr, map), x, y) : areaAt(load(fr, map), x, y);
}

int worldGrass(FR *fr, int map, int area) {
    use(fr);
    Place *p = load(fr, map);
    return p->grass && area >= 0 && area <= p->areas ? p->grass[area] : 0;
}

bool worldWildTile(FR *fr, int map, int x, int y) {
    use(fr);
    Place *p = load(fr, map);
    return p->land && x >= 0 && y >= 0 && x < p->width && y < p->height && p->land[y * p->width + x] == 1;
}

int worldWet(FR *fr, int map, int area) {
    use(fr);
    Place *p = load(fr, map);
    return p->wet && area >= 0 && area <= p->areas ? p->wet[area] : 0;
}

int worldShore(FR *fr, int map, int area) {
    use(fr);
    Place *p = load(fr, map);
    return p->shore && area >= 0 && area <= p->areas ? p->shore[area] : 0;
}

bool worldWetTile(FR *fr, int map, int x, int y) {
    use(fr);
    Place *p = load(fr, map);
    return p->land && x >= 0 && y >= 0 && x < p->width && y < p->height && p->land[y * p->width + x] == 2;
}

void worldPretty(const char *label, char *out, size_t size) {
    size_t n = 0;
    for (const char *c = label; *c && n + 4 < size; c++) {
        if (*c == '_') {
            n += snprintf(out + n, size - n, " · ");
            continue;
        }
        bool upper = *c >= 'A' && *c <= 'Z', digit = *c >= '0' && *c <= '9';
        if (c > label && c[-1] != '_' && ((upper && c[-1] >= 'a' && c[-1] <= 'z') || (digit && !(c[-1] >= '0' && c[-1] <= '9')))) out[n++] = ' ';
        out[n++] = *c;
    }
    out[n] = 0;
}

/* Breadth-first over areas, nearest first by doors and edges crossed: ledges cost nothing, so they go to the front
   of the queue. A building's "back where you came from" door only counts from the start, where the game remembers
   where that is. */
static int search(FR *fr, int map, int x, int y, int maxDepth, bool (^accept)(int map, int area), void (^visit)(int map, int area, int depth));
static _Thread_local int dist[MAX_NODES], parent[MAX_NODES];
static _Thread_local Link via[MAX_NODES];

bool worldRoute(FR *fr, int map, int x, int y, int maxDepth, bool (^accept)(int map, int area), WorldRoute *out) {
    use(fr);
    memset(out, 0, sizeof *out);
    int found = search(fr, map, x, y, maxDepth, accept, NULL);
    if (found < 0) return false;
    out->map = W->nodeMap[found], out->area = found - W->places[out->map]->base;

    int chain[256], length = 0; /* the nodes from the start's next one to the end */
    for (int c = found; parent[c] >= 0 && length < 256; c = parent[c]) chain[length++] = c;
    char name[64];
    worldPretty(frMapLabel(fr, map >> 8, map & 255), name, sizeof name);
    size_t used = snprintf(out->plan, sizeof out->plan, "%s", name);
    for (int i = length - 1; i >= 0; i--) {
        Link l = via[chain[i]];
        if (l.exit == LEDGE) continue;
        if (!out->doors++) out->hop = W->places[W->nodeMap[parent[chain[i]]]]->exits[l.exit], out->hopArea = l.toArea, out->hopMap = l.map;
        worldPretty(frMapLabel(fr, l.map >> 8, l.map & 255), name, sizeof name);
        if (used < sizeof out->plan) used += snprintf(out->plan + used, sizeof out->plan - used, " → %s", name);
    }
    return true;
}

void worldReach(FR *fr, int map, int x, int y, int maxDepth, void (^visit)(int map, int area, int depth)) {
    use(fr);
    search(fr, map, x, y, maxDepth, ^bool(int m, int a) { return false; }, visit);
}

/* The node `accept` likes first, or -1; dist, parent and via hold the way there. */
static int search(FR *fr, int map, int x, int y, int maxDepth, bool (^accept)(int map, int area), void (^visit)(int map, int area, int depth)) {
    Place *start = load(fr, map);
    int from = areaNear(start, x, y);
    if (!from) return -1;
    /* Standing on a tile of no area: a warp pad or a door, where any side of it's a start (Silph 5F's pad opens onto two
       rooms); or where a boulder started (the areas go by where they start), pushed off it, where any side is but the one
       it's on now. Run 4 stood on Mt. Ember's (17,46), its boulder pushed a tile west onto (16,46): the grass past it was
       in reach that way, and it hunted Magmar into the boulder for days. */
    bool door = false;
    for (int i = 0; i < start->doorCount; i++) door |= start->doors[i][0] == x && start->doors[i][1] == y;
    bool (^beside)(int) = ^bool(int d) {
        int a = areaAt(start, x + DX[d], y + DY[d]);
        return a && x >= 0 && y >= 0 && x < start->width && y < start->height &&
               frLevels(start->level[y * start->width + x], start->level[(y + DY[d]) * start->width + x + DX[d]]) &&
               (door || !frSomeoneAt(fr, map >> 8, map & 255, x + DX[d], y + DY[d]));
    };
    for (int d = 0; !areaAt(start, x, y) && !door && d < 4; d++) /* (the boulder's side first in line: not that one) */
        if (beside(d)) {
            from = areaAt(start, x + DX[d], y + DY[d]);
            break;
        }
    static _Thread_local int seen[MAX_NODES], done[MAX_NODES], queue[2 * MAX_NODES], round;
    round++;
    __block int head = MAX_NODES, tail = MAX_NODES;
    int found = -1, s = start->base + from;
    seen[s] = round, dist[s] = 0, parent[s] = -1, queue[tail++] = s;
    for (int d = 0; !areaAt(start, x, y) && d < 4; d++) {
        int a = areaAt(start, x + DX[d], y + DY[d]), t = start->base + a;
        if (seen[t] != round && beside(d)) seen[t] = round, dist[t] = 0, parent[t] = -1, queue[tail++] = t;
    }
    void (^relax)(int, Link) = ^(int c, Link l) {
        int t = W->places[l.map]->base + l.toArea, nd = dist[c] + (l.exit != LEDGE);
        if (nd > maxDepth || (seen[t] == round && dist[t] <= nd) || done[t] == round) return;
        seen[t] = round, dist[t] = nd, parent[t] = c, via[t] = l;
        if (l.exit == LEDGE && head > 0) queue[--head] = t;
        else if (l.exit != LEDGE && tail < 2 * MAX_NODES) queue[tail++] = t;
    };
    while (head < tail) {
        int c = queue[head++], cm = W->nodeMap[c];
        if (done[c] == round) continue;
        done[c] = round;
        Place *p = W->places[cm];
        int ca = c - p->base;
        if (visit) visit(cm, ca, dist[c]);
        if (accept(cm, ca)) {
            found = c;
            break;
        }
        link(fr, cm);
        for (int i = 0; i < p->linkCount; i++)
            if (p->links[i].area == ca && !(p->links[i].exit != LEDGE && shut(fr, cm, ca, p->links[i].exit))) relax(c, p->links[i]);
        for (int i = 0; cm == map && i < p->exitCount; i++) {
            int g, n, bx, by, x0 = p->exits[i].x, y0 = p->exits[i].y;
            if (p->exits[i].edge || p->exits[i].group >= 0 || shut(fr, cm, ca, i) || deadDoor(p, x0, y0) || !frDynamicWarp(fr, &g, &n, &bx, &by)) continue;
            Place *q = load(fr, g << 8 | n);
            int b = areaNear(q, bx, by), here = areaAt(p, x0, y0);
            bool beside = false;
            for (int d = 0; d < 4; d++) beside |= areaAt(p, x0 + DX[d], y0 + DY[d]) == ca;
            if (b && (here == ca || (!here && beside))) relax(c, (Link){ca, i, g << 8 | n, b});
        }
    }
    return found;
}
