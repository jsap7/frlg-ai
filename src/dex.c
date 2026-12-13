// dex.c: see dex.h. The table is read once per game: the encounter tables from gWildMonHeaders (each habitat only where
// its map has tiles for it), the maps' scripts walked down every branch for what they give (givemon), start
// (setwildbattle), trade (sInGameTrades, by the index a script sets) and sell (pokemart), and gEvolutionTable and
// gSpeciesInfo's egg groups for families. When each source opens comes from its map (PLACES, in the game's own labels)
// and how it's met (Surf, a rod). The plan weighs every way to each species against what's open now.
#include "dex.h"
#include "living.h"
#include "world.h"
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N(x) (1u << DEX_NEED_##x)

/* When a map opens, by its label: an entry ending in '_' takes every map starting with it; any other takes that map and
   its insides (CeruleanCity, CeruleanCity_House3). The first that fits wins. In story order as the bot plays it, which
   isn't always the only way (Saffron's open from the Tea on, but it goes after Fuchsia). */
static const struct { const char *label; uint32_t need; } PLACES[] = {
    {"PalletTown_ProfessorOaksLab", 0},
    {"PalletTown", N(POKEDEX)}, {"Route1", N(POKEDEX)}, {"ViridianCity", N(POKEDEX)}, {"Route22", N(POKEDEX)},
    {"Route2_House", N(BOULDER)}, /* by Diglett's Cave, or Cut */
    {"Route2", N(POKEDEX)}, {"ViridianForest", N(POKEDEX)}, {"PewterCity", N(POKEDEX)},
    {"Route3", N(BOULDER)}, {"MtMoon_", N(BOULDER)}, {"Route4", N(BOULDER)}, {"CeruleanCity", N(BOULDER)}, {"Route24", N(BOULDER)},
    {"Route25", N(BOULDER)}, {"Route5", N(BOULDER)}, {"Route6", N(BOULDER)}, {"UndergroundPath_", N(BOULDER)},
    {"VermilionCity", N(BOULDER)}, {"SSAnne_", N(BOULDER)}, {"Route11", N(BOULDER)}, {"DiglettsCave_", N(BOULDER)},
    {"Route9", N(CUT)}, {"Route10", N(CUT)}, {"RockTunnel_", N(CUT)}, {"LavenderTown", N(CUT)}, {"Route8", N(CUT)},
    {"Route7", N(CUT)}, {"CeladonCity", N(CUT)}, {"PokemonTower_", N(CUT) | N(SCOPE)}, /* ghosts can't be caught unseen */
    {"Route12_FishingHouse", N(FLUTE)}, {"Route12", N(CUT)}, {"Route16_House", N(CUT)}, {"Route16", N(CUT) | N(FLUTE)},
    {"Route13", N(FLUTE)}, {"Route14", N(FLUTE)}, {"Route15", N(FLUTE)}, {"Route17", N(FLUTE) | N(BICYCLE)}, /* Cycling Road */
    {"Route18", N(FLUTE)}, {"FuchsiaCity", N(FLUTE)}, {"SafariZone_", N(FLUTE)},
    {"SaffronCity", N(TEA)}, {"SilphCo_", N(TEA)},
    {"PowerPlant", N(SURF)}, {"Route19", N(SURF)}, {"Route20", N(SURF)}, {"Route21_", N(SURF)},
    {"SeafoamIslands_B3F", N(SURF) | N(STRENGTH)}, {"SeafoamIslands_B4F", N(SURF) | N(STRENGTH)}, {"SeafoamIslands_", N(SURF)},
    {"CinnabarIsland", N(SURF)}, {"PokemonMansion_", N(SURF)},
    {"Route23", N(EARTH)}, {"VictoryRoad_", N(EARTH) | N(STRENGTH)}, {"IndigoPlateau", N(EARTH)},
    {"CeruleanCave_", N(CAVE) | N(SURF)},
    {"MtEmber_RubyPath", N(CHAMPION) | N(TRI_PASS) | N(STRENGTH) | N(ROCK_SMASH)}, /* the Ruby's for after the League */
    {"MtEmber_Summit", N(TRI_PASS) | N(STRENGTH) | N(ROCK_SMASH)}, {"MtEmber_", N(TRI_PASS)},
    {"TwoIsland_CapeBrink", N(TRI_PASS) | N(SURF)}, {"ThreeIsland_BerryForest", N(TRI_PASS) | N(SURF)},
    {"OneIsland", N(TRI_PASS)}, {"TwoIsland", N(TRI_PASS)}, {"ThreeIsland", N(TRI_PASS)},
    {"FourIsland", N(RAINBOW_PASS)}, {"FiveIsland", N(RAINBOW_PASS)}, {"SixIsland", N(RAINBOW_PASS)}, {"SevenIsland", N(RAINBOW_PASS)},
};

static uint32_t placeNeed(const char *label) {
    for (size_t i = 0; i < sizeof PLACES / sizeof *PLACES; i++) {
        size_t n = strlen(PLACES[i].label);
        if (!strncmp(label, PLACES[i].label, n) && (PLACES[i].label[n - 1] == '_' || !label[n] || label[n] == '_')) return PLACES[i].need;
    }
    return N(CHAMPION); /* anywhere else: after the League */
}

static int rank(uint32_t need) { return need ? 32 - __builtin_clz(need) : 0; } /* how late it opens: 0 for now */

const char *dexHowName(int how) {
    static const char *names[DEX_HOWS] = {"grass", "surfing", "Old Rod", "Good Rod", "Super Rod", "Rock Smash", "starter", "gift", "battle",
                                          "trade", "fossil", "prize", "evolve", "breed", "another run", "the other game"};
    return how >= 0 && how < DEX_HOWS ? names[how] : "?";
}

const char *dexNeedName(int need) {
    static const char *names[DEX_NEEDS] = {"Pokédex", "Boulder Badge", "Cascade Badge", "Cut", "Old Rod", "Thunder Badge", "Bicycle",
                                           "Rainbow Badge", "Coin Case", "Silph Scope", "Poké Flute", "Good Rod", "Super Rod", "Soul Badge",
                                           "Surf", "Strength", "Tea", "Marsh Badge", "Volcano Badge", "Tri-Pass", "Rock Smash", "Earth Badge",
                                           "Hall of Fame", "Rainbow Pass", "Cerulean Cave"};
    return need >= 0 && need < DEX_NEEDS ? names[need] : "";
}

const char *dexActionName(int action) {
    static const char *names[DEX_ACTIONS] = {"caught", "catch", "hunt", "needed", "get", "later", "none"};
    return action >= 0 && action < DEX_ACTIONS ? names[action] : "?";
}

/* ---- The table ---- */

/* Key items that open things, by the bit they stand for. */
static const struct { int need; const char *item; } KEYS[] = {
    {DEX_NEED_OLD_ROD, "OLD ROD"}, {DEX_NEED_GOOD_ROD, "GOOD ROD"}, {DEX_NEED_SUPER_ROD, "SUPER ROD"}, {DEX_NEED_BICYCLE, "BICYCLE"},
    {DEX_NEED_COINS, "COIN CASE"}, {DEX_NEED_SCOPE, "SILPH SCOPE"}, {DEX_NEED_FLUTE, "POKé FLUTE"}, {DEX_NEED_TEA, "TEA"},
    {DEX_NEED_TRI_PASS, "TRI-PASS"}, {DEX_NEED_RAINBOW_PASS, "RAINBOW PASS"}};

static int gameOf(FR *fr) { return frRead(fr, 0x080000AC, 4) == ('B' | 'P' << 8 | 'G' << 16 | 'E' << 24); } /* 1: LeafGreen */

static void put(DexTable *t, DexSource s) {
    if (t->count < (int)(sizeof t->sources / sizeof *t->sources) && s.species > 0 && s.species < DEX_SPECIES) t->sources[t->count++] = s;
}

/* Where each item can be had (an item ball, someone's gift, a Mart), as the earliest that opens: for stones and fossils. */
typedef struct { uint32_t need[400]; bool any[400]; int16_t map[400]; } Items;

static void itemAt(Items *items, int item, uint32_t need, int map) {
    if (item <= 0 || item >= 400) return;
    if (!items->any[item] || rank(need) < rank(items->need[item])) items->need[item] = need, items->map[item] = map;
    items->any[item] = true;
}

/* A map's tiles that wild Pokémon turn up on: land (and of those, how many are tall grass), water. */
static void tilesOf(FR *fr, int group, int num, int *land, int *grass, int *water) {
    *land = *grass = *water = 0;
    int w, h;
    if (!frMapSize(fr, group, num, &w, &h)) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int type = frEncounterType(fr, group, num, x, y);
            *land += type == 1, *water += type == 2;
        }
    static _Thread_local FRMap m;
    if (*land && frMapAt(fr, group, num, &m))
        for (int i = 0; i < m.width * m.height; i++) *grass += m.behavior[i] == FR_GRASS;
}

static void build(FR *fr, DexTable *t) {
    memset(t, 0, sizeof *t);
    snprintf(t->game, sizeof t->game, "%s", gameOf(fr) ? "LeafGreen" : "FireRed");
    static Items items;
    memset(&items, 0, sizeof items);
    static FRMap m;
    uint32_t tradeInfo = frSym(fr, "EventScript_GetInGameTradeSpeciesInfo"), trades = frSym(fr, "sInGameTrades");
    static int fossilScientists, gifts; /* (static: the script walks below fill them; built under a lock) */
    static struct { int16_t species, map, level; uint32_t script; } fossils[4];
    static struct { int16_t species, level, price; uint32_t script; } given[16];
    fossilScientists = 0;

    /* Every map: its wild Pokémon, then what its scripts do. */
    for (int g = 0; g < 43; g++)
        for (int n = 0; n < 256; n++) {
            const char *label = frMapLabel(fr, g, n);
            if (!label[0] || !strncmp(label, "gMapGroup", 9)) break;
            int map = g << 8 | n;
            uint32_t need = placeNeed(label);
            static const int habitats[6] = {FR_LAND, FR_WATER, FR_OLD_ROD, FR_GOOD_ROD, FR_SUPER_ROD, FR_ROCK_SMASH};
            static const uint32_t extra[6] = {0, N(SURF), N(OLD_ROD), N(GOOD_ROD), N(SUPER_ROD), N(ROCK_SMASH)};
            int land = -1, grass = 0, water = 0;
            t->wildFirst[map] = t->count;
            for (int k = 0; k < 6; k++) {
                FRWild wild[16];
                int count = frWild(fr, g, n, habitats[k], wild, 16);
                if (count && land < 0) tilesOf(fr, g, n, &land, &grass, &water);
                if ((k == 0 && !land) || (k == 1 && !water)) continue; /* a table the map never uses (Route 21 South's grass) */
                uint32_t more = extra[k] | (k == 0 && !strcmp(label, "Route12") ? N(FLUTE) : 0); /* Route 12's grass is past Snorlax */
                for (int i = 0; i < count; i++)
                    put(t, (DexSource){k, 0, 0, wild[i].percent, wild[i].minLevel, wild[i].maxLevel, frNational(fr, wild[i].species), 0,
                                       k == 0 && !grass, map, need | more}); /* param 1: a cave's floor, not grass */
            }
            t->wildCount[map] = t->count - t->wildFirst[map];
            if (!frMapAt(fr, g, n, &m)) continue;
            uint32_t roots[256];
            int r = 0;
            for (int i = 0; i < m.templateCount; i++) roots[r++] = m.templates[i].script;
            for (int i = 0; i < m.coordCount; i++) roots[r++] = m.coords[i].script;
            for (int i = 0; i < m.signCount; i++) roots[r++] = m.signs[i].script;
            r += frMapScripts(fr, g, n, roots + r, 256 - r);
            gifts = 0;
            for (int i = 0; i < r; i++) {
                __block int giveVar = 0, giveLevel = 0, setCount = 0, tradeIndex = -1, traded = 0, statics = 0;
                __block uint32_t wants = 0;
                static uint32_t staticAt[4];
                static struct { int var, value, price; } set[32];
                uint32_t root = roots[i]; /* (the person's: who gives it) */
                frScriptEach(fr, root, ^(uint32_t a, int op) {
                    if (op == 0x79) { /* givemon species level item */
                        int species = frRead(fr, a + 1, 2), level = frRead(fr, a + 3, 1);
                        if (species >= 0x4000) giveVar = species, giveLevel = level; /* from a var: set below */
                        else if (strstr(label, "_PokemonLab_ExperimentRoom") && fossilScientists < 4)
                            fossils[fossilScientists++] = (typeof(fossils[0])){frNational(fr, species), map, level, root};
                        else if (gifts < 16) given[gifts++] = (typeof(given[0])){frNational(fr, species), level, -1, root};
                    }
                    if (op == 0x47) /* checkitem: a key item it wants first */
                        for (int k = 0; k < (int)(sizeof KEYS / sizeof *KEYS); k++)
                            if ((int)frRead(fr, a + 1, 2) == frItemId(fr, KEYS[k].item)) wants |= 1u << KEYS[k].need;
                    if (frSymName(fr, a) && strstr(frSymName(fr, a), "NoPokeFlute")) wants |= N(FLUTE); /* Snorlax: a special looks */
                    if (op == 0xB6 && !strstr(label, "PokemonTower") && statics < 4) { /* setwildbattle (not the Marowak's ghost) */
                        int species = frRead(fr, a + 1, 2);
                        if (species > 0 && species < 412) staticAt[statics++] = a;
                    }
                    if (op == 0x16 && setCount < 32) { /* setvar: a var a givemon reads, and maybe a price right after */
                        int next = frRead(fr, a + 5, 1) == 0x16 ? frRead(fr, a + 8, 2) : -1;
                        set[setCount++] = (typeof(set[0])){frRead(fr, a + 1, 2), frRead(fr, a + 3, 2), next};
                        if (frRead(fr, a + 1, 2) == 0x8008) tradeIndex = frRead(fr, a + 3, 2);
                    }
                    if (op == 0x04 && tradeInfo && frRead(fr, a + 1, 4) == tradeInfo) traded = 1;
                    if (op == 0x1A && frRead(fr, a + 1, 2) == 0x8000) itemAt(&items, frRead(fr, a + 3, 2), need, map); /* an item given or found */
                    if (op == 0x86) /* pokemart: its list */
                        for (uint32_t p = frRead(fr, a + 1, 4), k = 0; p >> 24 == 8 && k < 32 && frRead(fr, p, 2); p += 2, k++) itemAt(&items, frRead(fr, p, 2), need, map);
                });
                for (int k = 0; k < statics; k++)
                    put(t, (DexSource){DEX_STATIC, 0, 0, 0, frRead(fr, staticAt[k] + 3, 1), frRead(fr, staticAt[k] + 3, 1), frNational(fr, frRead(fr, staticAt[k] + 1, 2)),
                                       0, 0, map, need | wants, root}); /* (the script: what's walked up to for the battle) */
                for (int k = 0; giveVar && k < setCount; k++)
                    if (set[k].var == giveVar && set[k].value > 0 && set[k].value < 412 && gifts < 16) {
                        bool prize = strstr(label, "PrizeRoom") != NULL;
                        given[gifts++] = (typeof(given[0])){frNational(fr, set[k].value), giveLevel, prize ? set[k].price : -1, roots[i]};
                    }
                if (traded && tradeIndex >= 0 && tradeIndex < 16 && trades) { /* InGameTrade: 60 bytes, species at 0xC, wanted at 0x38 */
                    uint32_t trade = trades + 60 * tradeIndex;
                    put(t, (DexSource){DEX_TRADE, 0, 0, 0, 0, 0, frNational(fr, frRead(fr, trade + 0xC, 2)), frNational(fr, frRead(fr, trade + 0x38, 2)), 0, map, need,
                                       roots[i]});
                }
            }
            /* What this map's people hand over: Oak's three, the Dojo's two (one of each set), prizes, the rest. */
            bool starters = !strcmp(label, "PalletTown_ProfessorOaksLab"), prizes = strstr(label, "PrizeRoom") != NULL;
            int distinct = 0;
            for (int i = 0; i < gifts; i++) {
                bool again = false;
                for (int j = 0; j < i; j++) again |= given[j].species == given[i].species;
                distinct += !again;
            }
            for (int i = 0; i < gifts; i++) {
                bool again = false;
                for (int j = 0; j < i; j++) again |= given[j].species == given[i].species;
                if (again) continue;
                int how = starters ? DEX_STARTER : prizes ? DEX_PRIZE : DEX_GIFT, choice = starters ? 1 : !prizes && distinct > 1 ? 3 : 0;
                put(t, (DexSource){how, 0, choice, 0, given[i].level, given[i].level, given[i].species, 0, prizes ? given[i].price : 0, map,
                                   need | (prizes ? N(COINS) : 0), given[i].script});
            }
        }

    /* Fossils: revived on Cinnabar from the item each is named for; Mt. Moon's two are one or the other. */
    static const char *fossilItems[][2] = {{"OMANYTE", "HELIX FOSSIL"}, {"KABUTO", "DOME FOSSIL"}, {"AERODACTYL", "OLD AMBER"}};
    for (int i = 0; i < fossilScientists; i++) {
        char name[13];
        frSpeciesName(fr, fossils[i].species, name);
        for (int k = 0; k < 3; k++) {
            int item = frItemId(fr, fossilItems[k][1]);
            if (strcmp(name, fossilItems[k][0]) || item <= 0 || item >= 400) continue;
            bool moon = items.any[item] && !strncmp(frMapLabel(fr, items.map[item] >> 8, items.map[item] & 255), "MtMoon", 6);
            put(t, (DexSource){DEX_FOSSIL, 0, moon ? 2 : 0, 0, fossils[i].level, fossils[i].level, fossils[i].species, 0, item, fossils[i].map,
                               placeNeed(frMapLabel(fr, fossils[i].map >> 8, fossils[i].map & 255)) | (items.any[item] ? items.need[item] : N(CHAMPION)),
                               fossils[i].script});
        }
    }

    /* Families: gEvolutionTable (5 of {method, param, target} per species) and the egg groups (gSpeciesInfo + 20, 21:
       15 is Undiscovered, 13 Ditto). */
    uint32_t evolutions = frSym(fr, "gEvolutionTable"), info = frSym(fr, "gSpeciesInfo");
    for (int s = 1; s < 412; s++) {
        int from = frNational(fr, s);
        if (from <= 0 || from >= DEX_SPECIES) continue;
        int g1 = frRead(fr, info + 28 * s + 20, 1), g2 = frRead(fr, info + 28 * s + 21, 1);
        t->breeds[from] = g1 != 15 && g2 != 15;
        if (g1 == 13) t->ditto = from;
        for (int i = 0; evolutions && i < 5; i++) {
            uint32_t e = evolutions + 40 * s + 8 * i;
            int method = frRead(fr, e, 2), param = frRead(fr, e + 2, 2), into = frNational(fr, frRead(fr, e + 4, 2));
            if (!method || into <= 0 || into >= DEX_SPECIES) continue;
            uint32_t need = 0;
            if (method == 7 || method == 6) need |= param > 0 && param < 400 && items.any[param] ? items.need[param] : N(CHAMPION); /* a stone, or a held
                                                                                                                 item: where it's had */
            if (method == 5) need |= N(POKEDEX); /* by trading it: another run, any time (the Cable Club wants a Pokédex) */
            if (method == 6) need |= N(CHAMPION); /* ...holding an item: what it becomes is past Mew, for the National Pokédex */
            t->parent[into] = from, t->levelAt[into] = method == 4 || (method >= 8 && method <= 14) ? param : 0;
            put(t, (DexSource){DEX_EVOLVE, method, 0, 0, method == 4 || method >= 8 ? param : 0, 0, into, from, param, -1, need});
        }
    }
    for (int s = 1; s < DEX_SPECIES; s++) {
        int e = s;
        for (int depth = 0; t->parent[e] && depth < 4; depth++) e = t->parent[e];
        t->egg[s] = e;
    }
}

static pthread_mutex_t building = PTHREAD_MUTEX_INITIALIZER;
static DexTable *tables[2];
static bool otherTried[2];

const DexTable *dexTable(FR *fr) {
    int game = gameOf(fr);
    pthread_mutex_lock(&building);
    if (!tables[game]) {
        DexTable *t = malloc(sizeof *t);
        build(fr, t);
        tables[game] = t;
    }
    pthread_mutex_unlock(&building);
    return tables[game];
}

/* The other game's ROM, found in this folder by the code in its header (0xAC) and its revision (0xBC) the symbols fit. */
const DexTable *dexOther(FR *fr) {
    int other = !gameOf(fr);
    pthread_mutex_lock(&building);
    if (!tables[other] && !otherTried[other]) {
        otherTried[other] = true;
        const char *code = other ? "BPGE" : "BPRE", *symbols = other ? "data/pokeleafgreen_rev1.sym" : "data/pokefirered.sym";
        DIR *d = opendir(".");
        for (struct dirent *e; d && (e = readdir(d)) && !tables[other];) {
            size_t n = strlen(e->d_name);
            if (n <= 4 || strcasecmp(e->d_name + n - 4, ".gba")) continue;
            FILE *f = fopen(e->d_name, "rb");
            char header[0x14] = {0};
            if (f && fseek(f, 0xAC, SEEK_SET) == 0) fread(header, 1, sizeof header, f);
            if (f) fclose(f);
            if (memcmp(header, code, 4) || header[0xBC - 0xAC] != other) continue;
            FR *them = frOpen(e->d_name, symbols);
            if (!them) continue;
            DexTable *t = malloc(sizeof *t);
            build(them, t);
            tables[other] = t;
            frClose(them);
        }
        if (d) closedir(d);
    }
    pthread_mutex_unlock(&building);
    return tables[other];
}

/* ---- The plan ---- */

/* The game as it stands, for weighing ways: what's open, owned and in hand. */
typedef struct {
    uint32_t open;
    bool owned[DEX_SPECIES];
    int held[DEX_SPECIES];
    bool taken[4]; /* a choice made: 1 the starter, 2 a fossil, 3 the Dojo's */
    int fossil;    /* ...the fossil taken, while it's still to revive */
    int here;      /* where the player is (group << 8 | num), -1 for a game that isn't this one's as it stands */
    int mine[4];   /* ...or the one of 2 or 3 this run's slot takes (dexChoice), 0 if it goes by neither */
    bool living;   /* weighed for the living dex (living.h): `owned` is what's held, and a one-off is left if its giver still would (sourceLeft) */
} Now;

static int item(FR *fr, const char *name) { /* item ids by name, looked up once per game */
    static _Thread_local struct { FR *fr; char name[16]; int id; } cache[32];
    static _Thread_local int count;
    for (int i = 0; i < count; i++)
        if (cache[i].fr == fr && !strcmp(cache[i].name, name)) return cache[i].id;
    int id = frItemId(fr, name);
    if (count < 32) cache[count].fr = fr, snprintf(cache[count].name, 16, "%s", name), cache[count++].id = id;
    return id;
}

static bool has(FR *fr, const char *name) { return frHasItem(fr, item(fr, name)); }

static _Thread_local FR *caveFor; /* (openNow's: Cerulean Cave's guard flag for this game; dexForget drops it) */
static _Thread_local int caveFlag;
static _Thread_local struct { FR *fr; long at; uint32_t open; } openSeen; /* (openThisFrame's: dexForget drops it too: a game just loaded is at frame 0, wherever it is) */

static uint32_t openNow(FR *fr) {
    uint32_t o = 0;
    static const int badges[8] = {DEX_NEED_BOULDER, DEX_NEED_CASCADE, DEX_NEED_THUNDER, DEX_NEED_RAINBOW, DEX_NEED_SOUL, DEX_NEED_MARSH,
                                  DEX_NEED_VOLCANO, DEX_NEED_EARTH};
    for (int i = 0; i < 8; i++)
        if (frFlag(fr, 0x820 + i)) o |= 1u << badges[i];
    if (frFlag(fr, FR_FLAG_GOT_POKEDEX)) o |= N(POKEDEX);
    if (worldCanCut(fr)) o |= N(CUT);
    if (worldCanSurf(fr)) o |= N(SURF);
    if (frFlag(fr, 0x823) && has(fr, "HM04")) o |= N(STRENGTH);
    if (frFlag(fr, 0x825) && has(fr, "HM06")) o |= N(ROCK_SMASH);
    for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++)
        if (has(fr, KEYS[i].item)) o |= 1u << KEYS[i].need;
    if (o & N(RAINBOW_PASS)) o |= N(TRI_PASS); /* (Celio takes the Tri-Pass for it) */
    if (frFlag(fr, 0x2A6)) o |= N(TEA); /* (the guards drank it) */
    if (frFlag(fr, 0x82C)) o |= N(CHAMPION);
    if (caveFor != fr) { /* Cerulean Cave's guard: gone once his flag's set (after the Hall of Fame and the Sevii Islands) */
        static _Thread_local FRMap m;
        int g, n;
        caveFor = fr, caveFlag = 0;
        if (frFindMap(fr, "CeruleanCity", &g, &n) && frMapAt(fr, g, n, &m))
            for (int i = 0; i < m.templateCount; i++)
                if (frSymName(fr, m.templates[i].script) && strstr(frSymName(fr, m.templates[i].script), "CeruleanCaveGuard")) caveFlag = m.templates[i].flag;
    }
    if (caveFlag && frFlag(fr, caveFlag)) o |= N(CAVE);
    return o;
}

bool dexOpen(FR *fr, uint32_t need) { return !(need & ~openNow(fr)); }

/* A one-off battle's Pokémon no longer on its map: its person's flag set, and not cleared again on the map's loading (the
   Power Plant hides Zapdos while you're away and shows it on arrival, unless the flag its script checks first is set:
   fought). checkflag 0x2B, clearflag 0x2A. */
bool dexStaticGone(FR *fr, int map, uint32_t script, int here) {
    static _Thread_local FRMap at;
    int flag = -1;
    if (map < 0 || !frMapAt(fr, map >> 8, map & 255, &at)) return true;
    for (int i = 0; i < at.templateCount && flag < 0; i++)
        if (at.templates[i].script == script) flag = at.templates[i].flag;
    if (flag < 0) return true;
    __block int fought = -1; /* the flag its own script sets once it's fought and won or caught (Zapdos 0x2BF, Moltres 0x2BD, Mewtwo
                                0x2BC; not the scratch 0x807): set, it's gone till the League again; run from, it isn't (the map's
                                scripts' last check before showing it was Electrode's, and Zapdos knocked out read as run from).
                                Snorlax sets its own flag (Route 16's 0x80) as it wakes: gone whatever comes of the battle */
    frScriptEach(fr, script, ^(uint32_t a, int op) {
        int f = frRead(fr, a + 1, 2);
        if (op == 0x29 && f != 0x807 && f != flag && f >= 0x200 && f < 0x500 && fought < 0) fought = f;
    });
    if (fought > 0) return frFlag(fr, fought);
    if (!flag || !frFlag(fr, flag)) return false;
    uint32_t roots[64];
    int r = frMapScripts(fr, map >> 8, map & 255, roots, 64);
    __block int last = 0, guard = -1;
    for (int i = 0; i < r; i++)
        frScriptEach(fr, roots[i], ^(uint32_t a, int op) {
            if (op == 0x2B) last = frRead(fr, a + 1, 2);
            if (op == 0x2A && frRead(fr, a + 1, 2) == flag && guard < 0) guard = last;
        });
    if (here == map) return !(guard > 0 && !frFlag(fr, guard)); /* there: hidden, as the map's loading has it, unless its "fought" guard
                                       isn't set: run from (Moltres, out of balls), it's only gone till the map's loaded again */
    return guard < 0 || (guard && frFlag(fr, guard));
}

static void lookAround(FR *fr, Now *now) {
    memset(now, 0, sizeof *now);
    now->open = openNow(fr);
    for (int s = 1; s < DEX_SPECIES; s++) now->owned[s] = frOwned(fr, s);
    FRState st;
    frState(fr, &st);
    now->here = st.mapGroup << 8 | st.mapNum;
    for (int i = 0; i < st.partyCount; i++) {
        int s = frNational(fr, st.party[i].speciesId);
        if (s > 0 && s < DEX_SPECIES) now->held[s]++;
    }
    static _Thread_local FRStored stored[420];
    int count = frStored(fr, stored, 420);
    for (int i = 0; i < count; i++) {
        int s = frNational(fr, stored[i].speciesId);
        if (s > 0 && s < DEX_SPECIES) now->held[s]++;
    }
    now->taken[1] = frFlag(fr, FR_FLAG_GOT_POKEMON);
    now->fossil = has(fr, "HELIX FOSSIL") ? item(fr, "HELIX FOSSIL") : has(fr, "DOME FOSSIL") ? item(fr, "DOME FOSSIL") : 0;
    now->taken[2] = now->fossil || frOwned(fr, 138) || frOwned(fr, 140) || frVar(fr, 0x4069) == 1 || frVar(fr, 0x4069) == 2;
    now->taken[3] = frFlag(fr, 0x278);
    for (int c = 2; c < 4; c++) now->mine[c] = dexChoice(fr, c);
}

/* A way to one: how, where, what it still waits for, whether it rests on a rare encounter, and a rough cost (encounters,
   or the like) to break ties. */
typedef struct {
    bool ok, rare, once;
    int how, map, percent, from, param, method, minLevel;
    uint32_t need;
    int effort;
    uint32_t script; /* whom to talk to (a gift, a trade, a fossil) */
} Way;

/* When it opens, for comparing: everything after the League counts as one time. */
static int tier(uint32_t need) { return rank(need) < rank(N(CHAMPION)) ? rank(need) : rank(N(CHAMPION)); }

/* Better: a sure way over a rare one; then one open now, the cheaper of two that are; of two that aren't, the one that
   opens first (it's how it'll be got: once open, it's caught), then the cheaper. So a rare family's hunt goes for its
   first form (Cubone in Pokémon Tower, not Marowak on Seven Island). */
static bool better(const Way *a, const Way *b) {
    if (!a->ok) return false;
    if (!b->ok) return true;
    if (a->rare != b->rare) return !a->rare;
    if (!a->need != !b->need) return !a->need;
    if (a->need && tier(a->need) != tier(b->need)) return tier(a->need) < tier(b->need);
    if (a->effort != b->effort) return a->effort < b->effort;
    return rank(a->need) < rank(b->need);
}

static Way direct(FR *fr, const DexSource *s, const Now *now) {
    Way w = {true, dexWild(s->how) && s->percent <= 10, false, s->how, s->map, s->percent, s->from, s->param, s->method, s->minLevel, s->need & ~now->open};
    w.script = s->script;
    static const int factor[6] = {1, 1, 2, 2, 2, 3}; /* a rod's bite comes one cast in two; Rock Smash, one rock in a few */
    if (!dexWild(s->how)) {
        w.once = s->how != DEX_PRIZE, w.effort = s->how == DEX_PRIZE ? s->param / 5 : s->how == DEX_TRADE ? 30 : 10;
        if (s->how == DEX_PRIZE && frMoney(fr) < (s->param > frCoins(fr) ? s->param - frCoins(fr) : 0) * 20) w.need |= N(CHAMPION) & ~now->open; /* coins
                                                                     are ₽20 each (those it has already count): the dear ones wait for the money
                                                                     (Porygon's 9999) */
        return w;
    }
    w.effort = 1000 * factor[s->how] / (s->percent ? s->percent : 1); /* (in tenths of an encounter) */
    const char *label = s->map >= 0 ? frMapLabel(fr, s->map >> 8, s->map & 255) : "";
    if (!strncmp(label, "SafariZone_", 11)) w.effort *= 3; /* ₽500 a trip, and balls thrown blind */
    if (!strncmp(label, "SSAnne_", 7)) w.effort *= 2;      /* the dock, while the ship's in */
    return w;
}

typedef struct {
    FR *fr;
    const DexTable *t, *other;
    const Now *now;
    Way best[DEX_SPECIES];     /* the best way to one (another one, if it's owned) */
    Way direct[DEX_SPECIES];   /* ...of the one-offs alone (a gift, a battle, a trade, a fossil, a prize), before another run's loan beats them: the living dex's */
    Way bestWild[DEX_SPECIES]; /* the best odds anywhere, and open now: */
    Way openWild[DEX_SPECIES];
    bool otherSure[DEX_SPECIES], otherAny[DEX_SPECIES]; /* the other game gets it without a rare hunt; at all */
} Weigh;

/* An evolution's own cost and what it waits for: a stone (where it's had), a trade (another run). */
static void evolveStep(const DexSource *e, Way *w) {
    w->effort += e->method == 4 || e->method >= 8 ? ((e->param > 20 ? (e->param - 20) / 2 : 0) + 1) * 10 : e->method == 7 ? 20 : e->method <= 3 ? 200 : 100;
}

/* The ways to s through its family: evolving one before it (in hand, or got), or breeding one of the family. */
static void family(Weigh *x, int s, bool breed) {
    const DexTable *t = x->t;
    const Now *now = x->now;
    for (int i = 0; i < t->count; i++) {
        const DexSource *e = &t->sources[i];
        if (e->how != DEX_EVOLVE || e->species != s) continue;
        /* One in hand evolves into one thing (Eevee): those in hand, then a once-only one (the gift), go to the first of
           what it becomes that's still to catch */
        int before = 0, held = now->held[e->from];
        for (int k = 0; k < t->count; k++)
            before += t->sources[k].how == DEX_EVOLVE && t->sources[k].from == e->from && t->sources[k].species < s && t->sources[k].species <= DEX_KANTO &&
                      !now->owned[t->sources[k].species];
        const Way *another = &x->best[e->from];
        Way w = {0};
        if (before < held) w = (Way){true, false, false, DEX_EVOLVE, -1, 0, e->from, e->param, e->method, 0, 0, 0};
        else if (another->ok && another->how != DEX_BREED && (!another->once || before < held + 1))
            w = *another, w.how = DEX_EVOLVE, w.from = e->from, w.param = e->param, w.method = e->method;
        if (!w.ok) continue;
        w.need |= e->need & ~now->open;
        evolveStep(e, &w);
        if (better(&w, &x->best[s])) x->best[s] = w;
    }
    if (!breed || !t->ditto) return;
    /* Bred: an egg of its family (Nidoran♀'s can be either Nidoran), hatched and raised to it. */
    int egg = t->egg[s];
    Way parent = {0};
    for (int p = 1; p < DEX_SPECIES; p++) {
        bool kin = t->egg[p] == egg || (t->egg[p] == 29 && egg == 32);
        if (!kin || p == s || !t->breeds[p] || p == t->ditto) continue;
        Way w = now->held[p] ? (Way){true} : x->best[p];
        if (w.ok && w.how != DEX_BREED && better(&w, &parent)) parent = w, parent.from = p;
    }
    Way ditto = now->held[t->ditto] ? (Way){true} : x->best[t->ditto];
    if (!parent.ok || !ditto.ok) return;
    Way w = {true, parent.rare, false, DEX_BREED, -1, 0, parent.from, 0, 0, 0, (parent.need | ditto.need | N(RAINBOW_PASS)) & ~now->open,
             parent.effort + 300};
    for (int c = s, depth = 0; c != egg && t->parent[c] && depth < 4; c = t->parent[c], depth++) /* raised from the egg up */
        for (int i = 0; i < t->count; i++)
            if (t->sources[i].how == DEX_EVOLVE && t->sources[i].species == c && t->sources[i].from == t->parent[c]) {
                w.need |= t->sources[i].need & ~now->open;
                evolveStep(&t->sources[i], &w);
                break;
            }
    if (better(&w, &x->best[s])) x->best[s] = w;
}

bool dexStaticLeft(FR *fr, int national, int here) {
    const DexTable *t = dexTable(fr);
    for (int k = 0; k < t->count; k++)
        if (t->sources[k].how == DEX_STATIC && t->sources[k].species == national && !dexStaticGone(fr, t->sources[k].map, t->sources[k].script, here))
            return true;
    return false;
}

/* A one-off battle (source i) whose Pokémon is gone from its map while another of its kind is still on its own: two Snorlax
   (Routes 12 and 16), the Power Plant's two Electrode. One of a kind stays the way to it, gone or not: the errand finds it
   gone and lets it go (bot.c's getErrand), and a legendary's boulders wait (legendPast). Only for this game as it stands. */
static bool staticElsewhere(const Weigh *x, int i) {
    const DexTable *t = x->t;
    const DexSource *s = &t->sources[i];
    bool other = false;
    for (int k = 0; k < t->count && !other; k++)
        other = k != i && t->sources[k].how == DEX_STATIC && t->sources[k].species == s->species;
    if (!other || !dexStaticGone(x->fr, s->map, s->script, x->now->here)) return false;
    for (int k = 0; k < t->count; k++)
        if (k != i && t->sources[k].how == DEX_STATIC && t->sources[k].species == s->species &&
            !dexStaticGone(x->fr, t->sources[k].map, t->sources[k].script, x->now->here))
            return true;
    return false;
}

/* A one-off source that a living dex weighs (the Pokédex says nothing of whether it's been used, a loan having brought the species): a gift
   its person would still hand over, an in-game trade not yet done and with a spare of what they want in hand (more than the one it
   keeps), a fossil still to revive (the Pokédex's word for the rest); a battle's left while its Pokémon is (see staticElsewhere and the
   errand). */
static bool sourceLeft(const Weigh *x, const DexSource *s) {
    FR *fr = x->fr;
    switch (s->how) {
    case DEX_GIFT: return s->script && x->now->here >= 0 && frScriptGives(fr, s->script) && !frGiverHidden(fr, s->map, s->script); /* (a ball taken is
                                       hidden by its flag, which its script never checks: Celadon's Eevee, run 3 waited at its door for good) */
    case DEX_TRADE: {
        uint32_t trade = frSym(fr, "EventScript_DoInGameTrade");
        int held = s->from > 0 && s->from < DEX_SPECIES ? x->now->held[s->from] : 0;
        return s->script && x->now->here >= 0 && trade && frScriptCalls(fr, s->script, trade) && held > (s->from <= DEX_KANTO - 1 ? 1 : 0);
    }
    case DEX_STATIC: return x->now->here >= 0 && !dexStaticGone(fr, s->map, s->script, x->now->here);
    case DEX_FOSSIL: return !x->now->owned[s->species] && (x->now->fossil == s->param || !x->now->taken[2] || s->choice == 0);
    case DEX_PRIZE: return true;
    default: return false;
    }
}

static void weigh(Weigh *x) {
    const DexTable *t = x->t;
    const Now *now = x->now;
    memset(x->best, 0, sizeof x->best), memset(x->bestWild, 0, sizeof x->bestWild), memset(x->openWild, 0, sizeof x->openWild), memset(x->direct, 0, sizeof x->direct);
    for (int trades = 0; trades < 2; trades++) { /* trades once what they want is weighed */
        for (int i = 0; i < t->count; i++) {
            const DexSource *s = &t->sources[i];
            if (s->how == DEX_EVOLVE || (s->how == DEX_TRADE) != trades) continue;
            if (s->choice && now->taken[s->choice] && !(s->how == DEX_FOSSIL && now->fossil == s->param)) continue; /* a choice made: the
                                                                                         rest of its set are gone */
            if (s->choice && !now->taken[s->choice] && now->mine[s->choice] && s->species != now->mine[s->choice])
                continue; /* ...or to be made by this run's slot: the rest come from the runs that take them */
            if (s->how == DEX_ROCK_SMASH) continue; /* (no hunt smashes rocks for an encounter: huntOdds and farHunt go no further than the Super Rod. Graveler's only wild
                                       source in either game, so the plan sent every run that lacked one to Cerulean Cave "to hunt" and nothing went: five runs stood in
                                       Pokémon Centers for two days, "Nowhere to hunt from here" every 10 game minutes. Without it, a Graveler is a Geodude raised to 25) */
            Way w = direct(x->fr, s, now);
            if (w.once && (now->living ? !sourceLeft(x, s) : now->owned[s->species])) continue;   /* a one-off already had (for the living dex: used) */
            if (s->how == DEX_STATIC && now->here >= 0 && staticElsewhere(x, i)) continue; /* gone, and another of its kind
                                       still waits: that one (Route 12's Snorlax knocked out in every run, the plan kept sending them
                                       there and found it gone; Route 16's, in the road to the Cycling Road, never came up) */
            if (s->how == DEX_TRADE && !now->held[s->from]) { /* what they want, first */
                const Way *want = &x->best[s->from];
                w.need |= want->ok ? want->need : N(CHAMPION);
                w.rare = !want->ok || want->rare, w.effort += want->effort;
            }
            if (better(&w, &x->best[s->species])) x->best[s->species] = w;
            if (!dexWild(s->how) && s->how != DEX_STARTER && better(&w, &x->direct[s->species])) x->direct[s->species] = w;
            if (dexWild(s->how) && w.percent > x->bestWild[s->species].percent) x->bestWild[s->species] = w;
            if (dexWild(s->how) && !w.need && w.percent > x->openWild[s->species].percent) x->openWild[s->species] = w;
        }
        for (int pass = 0; pass < 2; pass++) /* up the families: evolving, then (after the trades) breeding, twice over for chains */
            for (int s = 1; s < DEX_SPECIES; s++) family(x, s, trades);
    }
    /* Other runs lend what this one can't get itself, any time it has a Pokédex (the Cable Club's): the rest of a choice
       once it's made (the other starters), and the other game's own. What this game has some way to, even later or
       rare, waits for the League as before: a trade that both games would wait on would never come. */
    for (int s = 1; s < DEX_SPECIES; s++) {
        bool own = x->best[s].ok;
        for (int i = 0; i < t->count; i++)
            if (t->sources[i].species == s && t->sources[i].choice) { /* the rest of a choice: from another run of this game */
                uint32_t need = now->taken[t->sources[i].choice] || now->mine[t->sources[i].choice] ? N(POKEDEX) : N(CHAMPION);
                Way w = {true, false, false, DEX_RUN, -1, 0, 0, 0, 0, 0, need & ~now->open, 400};
                if (better(&w, &x->best[s])) x->best[s] = w;
                break;
            }
        if (x->other && x->otherAny[s]) { /* from the other game (rare there too, and someone there hunts it) */
            Way w = {true, !x->otherSure[s], false, DEX_VERSION, -1, 0, 0, 0, 0, 0, (own ? N(CHAMPION) : N(POKEDEX)) & ~now->open, 400};
            if (better(&w, &x->best[s])) x->best[s] = w;
        }
    }
}

/* What the other game can get without a rare hunt (sure), and at all, everything open and nothing owned. */
static void otherGame(FR *fr, const DexTable *other, bool sure[DEX_SPECIES], bool any[DEX_SPECIES]) {
    static Weigh x;
    static Now all;
    memset(&all, 0, sizeof all);
    all.open = ~0u, all.here = -1; /* (its maps aren't this game's to read) */
    x.fr = fr, x.t = other, x.other = NULL, x.now = &all;
    weigh(&x);
    for (int s = 1; s < DEX_SPECIES; s++) any[s] = x.best[s].ok && x.best[s].how != DEX_RUN, sure[s] = any[s] && !x.best[s].rare;
}

static void place(FR *fr, int map, char *out, size_t size) {
    if (map < 0) {
        out[0] = 0;
        return;
    }
    worldPretty(frMapLabel(fr, map >> 8, map & 255), out, size);
}

/* How it'll be got, in a few words: "Route 24 · grass 15%", "raise Ivysaur to Lv 32", "breed from Nidoking". */
static void describe(FR *fr, const DexTable *t, int species, const Way *w, char *out, size_t size) {
    char where[64], from[13], thing[16], other[16];
    place(fr, w->map, where, sizeof where);
    frSpeciesName(fr, w->from, from);
    snprintf(other, sizeof other, "%s", strcmp(t->game, "FireRed") ? "FireRed" : "LeafGreen");
    switch (w->how) {
    case DEX_GRASS: case DEX_SURF: case DEX_OLD_ROD: case DEX_GOOD_ROD: case DEX_SUPER_ROD: case DEX_ROCK_SMASH:
        snprintf(out, size, "%s · %s %d%%", where, w->how == DEX_GRASS && w->param ? "cave" : dexHowName(w->how), w->percent);
        break;
    case DEX_STARTER: snprintf(out, size, "a starter from Oak"); break;
    case DEX_GIFT: snprintf(out, size, "a gift: %s", where); break;
    case DEX_STATIC: snprintf(out, size, "a battle: %s, Lv %d", where, w->minLevel); break;
    case DEX_TRADE: snprintf(out, size, "trade a %s: %s", from, where); break;
    case DEX_FOSSIL: frItemName(fr, w->param, thing), snprintf(out, size, "revive the %s on Cinnabar", thing); break;
    case DEX_PRIZE: snprintf(out, size, "a Game Corner prize: %d coins", w->param); break;
    case DEX_EVOLVE:
        if (w->method == 7 || w->method == 6) frItemName(fr, w->param, thing), snprintf(out, size, "evolve %s with a %s", from, thing);
        else if (w->method == 5) snprintf(out, size, "trade %s to evolve it", from);
        else if (w->method >= 1 && w->method <= 3) snprintf(out, size, "raise %s's friendship", from);
        else snprintf(out, size, "raise %s to Lv %d", from, w->param);
        break;
    case DEX_BREED: snprintf(out, size, "breed from %s at Four Island", from); break;
    case DEX_RUN: snprintf(out, size, "trade from another %s run", t->game); break;
    case DEX_VERSION: snprintf(out, size, "trade from a %s run", other); break;
    default: snprintf(out, size, "?");
    }
    (void)species;
}

static _Thread_local bool fleetOwned[DEX_SPECIES]; /* dexFleet's: what the fleet's runs have between them */
static _Thread_local bool fleetBreeding[DEX_SPECIES]; /* dexFleetHeld's */
static _Thread_local uint8_t fleetHeld[DEX_SPECIES], fleetLack[DEX_SPECIES]; /* (held: how many the other runs hold between them) */
static _Thread_local bool fleetKnown; /* ...told at all (a fleet's run, not a test's game on its own) */
static _Thread_local bool asideNow[DEX_SPECIES]; /* dexAside's */
static _Thread_local uint8_t fleetDemand[DEX_SPECIES]; /* dexFleetDemand's: seeds the other runs want of it, for the living dex */
static _Thread_local bool fleetProviding[DEX_SPECIES]; /* dexFleetProviding's: another run's making it (its claim came first) */
/* What this run makes for the fleet (dexProvide), as the last plan had it: since when, and when it last got anywhere (key: the
   levels and copies of what it's made from, and of it) */
static _Thread_local struct { FR *fr; int species, from, how; long since, moved, valid; uint32_t key; } provide; /* (valid: when it
                                       last read as one it could make: one misread, a party member mid-change, doesn't end it) */
static _Thread_local long provideSeen[DEX_SPECIES], provideRest[DEX_SPECIES]; /* (frames: since when each has been one this run
                                       could make, and till when one given up on is left to the others) */

/* An egg its parent leaves: its family's first (Nidoran♀'s can be either Nidoran). */
static bool eggOf(const DexTable *t, int parent, int egg) {
    return parent > 0 && parent < DEX_SPECIES && t->breeds[parent] && parent != t->ditto && (t->egg[parent] == egg || (t->egg[parent] == 29 && egg == 32));
}

/* Over 10% somewhere in the other game's wild (after the Hall of Fame everything there is open): false without its ROM. */
static bool commonThere(FR *fr, int species) {
    const DexTable *o = dexOther(fr);
    for (int i = 0; o && i < o->count; i++)
        if (o->sources[i].species == species && dexWild(o->sources[i].how) && o->sources[i].how != DEX_ROCK_SMASH && o->sources[i].percent > 10) return true;
    return false;
}

/* This run's own of each kind (by national number): the party's (not eggs), the PC's and the Day Care's. */
static void ownCopies(FR *fr, int own[DEX_SPECIES]) {
    memset(own, 0, sizeof(int) * DEX_SPECIES);
    FRMonData d;
    for (int i = 0; i < 6; i++) { /* (one read mid-change isn't the end of the party) */
        int s = frPartyData(fr, i, &d) && !d.egg ? frNational(fr, d.speciesId) : 0;
        if (s > 0 && s < DEX_SPECIES) own[s]++;
    }
    static _Thread_local FRStored pc[420];
    for (int i = 0, n = frStored(fr, pc, 420); i < n; i++) {
        int s = frNational(fr, pc[i].speciesId);
        if (s > 0 && s < DEX_SPECIES) own[s]++;
    }
    FRDaycare dc;
    bool daycare = frDaycare(fr, &dc);
    for (int i = 0; daycare && i < 2; i++) {
        int s = dc.species[i] ? frNational(fr, dc.species[i]) : 0;
        if (s > 0 && s < DEX_SPECIES) own[s]++;
    }
}

/* How many of a kind there are to work with: the other runs' (to lend) and this run's own (a test's game on its own knows
   only its own). */
static int copies(int s, const int *own) { return fleetHeld[s] + own[s]; }

/* One the fleet has to make (evolve, hatch, raise): no run holds one to lend, and this run lacks it, or a Champion does (one
   still in its story gets its own, or waits for the League as before). Vaporeon and Flareon, with every run's Eevee a Jolteon
   but run 3's, in its PC. */
static bool mustMake(FR *fr, int s, const int *own) { return !copies(s, own) && (!frOwned(fr, s) || fleetLack[s]); }

/* The copies of `node` its evolutions by a stone still need, past those held of each: one for each the fleet has to make, as a
   copy becomes only the one it's evolved into (each of Eevee's three takes an Eevee of its own). By a stone only: the stone job
   makes those for the fleet; one raised to a level is levelMakes's (raised by dexProvide's run). Kanto's only: Espeon and Umbreon
   need a clock FireRed hasn't got. */
static int copiesFor(FR *fr, const DexTable *t, int node, const int *own, int depth) {
    int n = 0;
    for (int i = 0; i < t->count && depth < 4; i++) {
        const DexSource *e = &t->sources[i];
        if (e->how != DEX_EVOLVE || e->method != 7 || e->from != node || e->species == node || e->species > DEX_KANTO) continue;
        int more = copiesFor(fr, t, e->species, own, depth + 1) - copies(e->species, own);
        n += mustMake(fr, e->species, own) ? (more > 1 ? more : 1) : (more > 0 ? more : 0);
    }
    return n;
}

/* The level `from` evolves into `into` at by leveling up (one step), 0 if it doesn't that way. */
static int levelFrom(const DexTable *t, int from, int into) {
    return from > 0 && into > 0 && into < DEX_SPECIES && t->parent[into] == from ? t->levelAt[into] : 0;
}

/* `lower` becomes `into` by leveling up alone, a step or two (Bulbasaur to Venusaur) */
static bool levelChain(const DexTable *t, int lower, int into) {
    for (int c = into, d = 0; c > 0 && d < 4; c = t->parent[c], d++) {
        if (!t->parent[c] || !levelFrom(t, t->parent[c], c)) return false;
        if (t->parent[c] == lower) return true;
    }
    return false;
}

/* One to spare of a kind: more than the one kept for a run that lacks it (see dexKeepOne), here and in the other runs */
static bool spareOf(FR *fr, int s, const int *own) { return copies(s, own) > (fleetLack[s] || !frOwned(fr, s) ? 1 : 0); }

/* The copies of `first` that raising would make into what the fleet has to make by leveling up (Ivysaur from a Bulbasaur), one
   each, where no run holds one of the forms in between that it could spare (raised, see dexProvide), nor is it or the one
   before it caught as easily here (over 10%). With the cards known, after the Hall of Fame. */
static int levelMakes(FR *fr, const DexTable *t, int first, const int *own) {
    int n = 0;
    for (int c = 1; fleetKnown && c < DEX_KANTO; c++) {
        if (c == first || t->egg[c] != first || !levelChain(t, first, c) || !mustMake(fr, c, own) || fleetProviding[c]) continue;
        bool spare = false;
        for (int q = t->parent[c], d = 0; q > 0 && !spare && d < 4; q = q == first ? 0 : t->parent[q], d++) spare = spareOf(fr, q, own);
        if (!spare && dexOpenWild(fr, c, NULL) <= 10 && dexOpenWild(fr, t->parent[c], NULL) <= 10) n++;
    }
    return n;
}

int dexBreed(FR *fr, int *parent, bool *ditto) {
    if (parent) *parent = 0;
    if (ditto) *ditto = false;
    const DexTable *t = dexTable(fr);
    if (!frFlag(fr, 0x82C) || !t->ditto || (N(RAINBOW_PASS) & ~openNow(fr))) return 0; /* (Four Island's on the Rainbow Pass's sailings) */
    /* What this run holds, and where: 3 in the Day Care, 2 the party (1 with a field move: it'd go without), 1 the PC */
    int where[DEX_SPECIES] = {0}, own[DEX_SPECIES];
    FRState st;
    frState(fr, &st);
    static _Thread_local FRStored pc[420];
    for (int i = 0, n = frStored(fr, pc, 420); i < n; i++) {
        int s = frNational(fr, pc[i].speciesId);
        if (s > 0 && s < DEX_SPECIES && !where[s]) where[s] = 1;
    }
    for (int i = 0; i < st.partyCount; i++) {
        FRMonData d;
        int s = frPartyData(fr, i, &d) && !d.egg ? frNational(fr, d.speciesId) : 0;
        bool field = false;
        for (int k = 0; k < 4; k++) field |= st.party[i].moves[k] == 15 || st.party[i].moves[k] == 19 || st.party[i].moves[k] == 57 ||
                                             st.party[i].moves[k] == 70 || st.party[i].moves[k] == 127 || st.party[i].moves[k] == 249; /* Cut, Fly,
                                             Surf, Strength, Waterfall, Rock Smash */
        if (s > 0 && s < DEX_SPECIES && where[s] < (field ? 1 : 2)) where[s] = field ? 1 : 2;
    }
    FRDaycare dc;
    frDaycare(fr, &dc);
    for (int i = 0; i < 2; i++) {
        int s = dc.species[i] ? frNational(fr, dc.species[i]) : 0;
        if (s > 0 && s < DEX_SPECIES) where[s] = 3;
    }
    if (ditto) *ditto = where[t->ditto] > 0;
    ownCopies(fr, own);
    if (livingOn(fr)) { /* the living dex (living.h): the first form it's short of, hatched from the family member held that's furthest along (in the
                           Day Care already, then the party, then the PC) */
        const Living *lv = livingNow(fr);
        int pick = 0, score = -1;
        for (int e = 1; e < DEX_SPECIES; e++) {
            if (lv->how[e] != LV_HATCH || lv->make[e] <= 0) continue;
            int best = 0;
            for (int p = 1; p < DEX_SPECIES; p++)
                if (eggOf(t, p, e) && where[p] > where[best]) best = p;
            int sc = best ? (where[best] == 3 ? 4 : 0) + 1 : 0;
            if (!best || sc <= score) continue;
            pick = e, score = sc;
            if (parent) *parent = best;
        }
        return pick;
    }
    /* A first form short of copies: one held for whoever lacks it (none held: hatched, as no run can lend one), and one for each
       of its evolutions the fleet still has to make (each Eevee becomes one of three: Vaporeon and Flareon each wanted an Eevee
       of their own, and the only first forms bred were ones no run held). First the one whose parent's in the Day Care already
       (under way), then what this run lacks itself (it, or an evolution of it to make), then what another lacks; of those, the
       lowest number */
    int pick = 0, score = -1;
    for (int e = 1; e <= DEX_KANTO; e++) {
        if (t->egg[e] != e || !t->breeds[e] || fleetBreeding[e]) continue;
        bool self = !frOwned(fr, e), lacked = self || fleetLack[e], mine = self;
        int have = copies(e, own), branches = copiesFor(fr, t, e, own, 0), raised = levelMakes(fr, t, e, own);
        if ((branches > lacked ? branches : lacked) + raised <= have) continue; /* (the larger of those two needs, not both: a loan
                                       to the one lacking it comes back; and one more for each to raise, which doesn't: Bulbasaur,
                                       lacked by three runs, and Ivysaur, which no run held, with every run's Bulbasaur a Venusaur) */
        for (int c = 1; c <= DEX_KANTO && (branches || raised) && !mine; c++) mine = c != e && t->egg[c] == e && !frOwned(fr, c) && mustMake(fr, c, own);
        int best = 0;
        for (int p = 1; p < DEX_SPECIES; p++)
            if (eggOf(t, p, e) && where[p] > where[best]) best = p;
        if (!best || (where[best] == 3 ? 4 : 0) + mine * 2 <= score) continue;
        bool wild = dexOpenWild(fr, e, NULL) > 10; /* (none held: caught as easily, by this run, then held and lent; or by one of this
                                       game that lacks it, see dexPlan; or of the other, if it's common there too. Not one only this
                                       game has for a run of the other: Oddish for a LeafGreen run. Once one's held, what its
                                       evolutions want is bred) */
        if (!have && lacked && (self ? wild : !((fleetLack[e] & 1 && !wild) || (fleetLack[e] & 2 && !commonThere(fr, e))))) continue;
        pick = e, score = (where[best] == 3 ? 4 : 0) + mine * 2;
        if (parent) *parent = best;
    }
    return pick;
}

int dexMakes(FR *fr, int first) {
    const DexTable *t = dexTable(fr);
    int own[DEX_SPECIES], made = 0;
    if (first <= 0 || first >= DEX_SPECIES) return 0;
    ownCopies(fr, own);
    for (int i = 0; i < t->count; i++) { /* (by a stone, as copiesFor has them) */
        const DexSource *e = &t->sources[i];
        if (e->how == DEX_EVOLVE && e->method == 7 && e->from == first && e->species <= DEX_KANTO && mustMake(fr, e->species, own) &&
            (!made || e->species < made))
            made = e->species;
    }
    return made;
}

bool dexMustMake(FR *fr, int national) {
    int own[DEX_SPECIES];
    if (national <= 0 || national >= DEX_SPECIES) return false;
    ownCopies(fr, own);
    return mustMake(fr, national, own);
}

bool dexKeepOne(FR *fr, int national) {
    int own[DEX_SPECIES];
    if (national <= 0 || national >= DEX_SPECIES) return false;
    ownCopies(fr, own);
    return (fleetLack[national] || !frOwned(fr, national)) && copies(national, own) <= 1;
}

/* ---- What the fleet has to make ---- */

/* A kind's copies held here and their levels, as one number (a job's progress: one caught, raised a level) */
static uint32_t heldKey(FR *fr, int national) {
    FRState st;
    frState(fr, &st);
    uint32_t key = 0;
    for (int i = 0; national > 0 && i < st.partyCount; i++)
        if (frNational(fr, st.party[i].speciesId) == national) key += 1000 + st.party[i].level;
    static _Thread_local FRStored pc[420];
    for (int i = 0, n = national > 0 ? frStored(fr, pc, 420) : 0; i < n; i++)
        if (frNational(fr, pc[i].speciesId) == national) key += 1000 + pc[i].level;
    return key;
}

/* What this run makes for the fleet now (dexProvide), and what its plan then wants caught for it. Of the Kanto species no run
   holds to lend while a run lacks it (one past its Hall of Fame, or this one: mustMake), one it can make here and now: by raising
   one it holds and can spare of a form before it (by leveling up: its Bulbasaur, with another kept for whoever lacks one), by
   catching it in the wild here (a spare, if the Pokédex has it already: Gloom on FireRed's routes for the LeafGreen runs), or by
   catching the one before and raising that. Not one another run's on (its claim came first, on the cards), nor one this run gave
   up on lately. Who takes it up: a run that lacks it and wants it already (it's caught anyway), or holds the form before, at
   once; any other after a minute or three, and two more for each job of its own (a Champion with nothing left to do before a
   busy one). It stays the job till it's made, claimed first elsewhere, or 90 game minutes go by with nothing to show (no catch,
   no level): then it's left to the others four hours. One at a time, after the Hall of Fame, with the cards known. */
static void provision(FR *fr, const Weigh *x, const Now *now, DexPlan *out) {
    const DexTable *t = x->t;
    long f = frFrames(fr);
    if (livingOn(fr)) { /* (the living dex: a run makes its own and swaps for seeds; raising its one Bulbasaur for another run's Pokédex was endless, the
                           evolution stopped at every level, see livingAllows. A job it was on when its Pokédex filled is over: left set, dexProvide went on
                           reporting it, its card kept claiming it for the others and the raise kept picking its parent: run 3's last, a Graveler, is exactly that) */
        if (provide.fr == fr) provide.species = provide.how = provide.from = 0;
        return;
    }
    if (provide.fr != fr || f < provide.since) /* (a save loaded, or a new game: the clocks start over) */
        memset(&provide, 0, sizeof provide), memset(provideSeen, 0, sizeof provideSeen), memset(provideRest, 0, sizeof provideRest), provide.fr = fr;
    int own[DEX_SPECIES], busy = 0, pick = 0, pickHow = 0, pickFrom = 0, pickRank = 99;
    ownCopies(fr, own);
    for (int s = 1; s <= DEX_KANTO; s++) {
        const DexEntry *e = &out->e[s];
        busy += dexWanted(out, s) || (e->action == DEX_GET && e->how != DEX_RUN && e->how != DEX_VERSION);
    }
    busy = busy > 10 ? 10 : busy;
    for (int s = 1; s < DEX_KANTO && fleetKnown && frFlag(fr, 0x82C); s++) { /* (not Mew) */
        if (s == t->ditto || !mustMake(fr, s, own) || fleetProviding[s] || f < provideRest[s]) { /* (not Ditto: each run hunts its own two, see dexPlan) */
            provideSeen[s] = 0;
            continue;
        }
        bool self = !now->owned[s];
        int how = 0, from = 0, rank = 0, parent = levelFrom(t, t->parent[s], s) ? t->parent[s] : 0;
        for (int q = t->parent[s], d = 0; q > 0 && !from && d < 4; q = t->parent[q], d++) /* the nearest held to spare */
            if (own[q] && levelChain(t, q, s) && spareOf(fr, q, own)) from = q;
        int wild = !asideNow[s] && x->openWild[s].ok ? x->openWild[s].percent : 0;
        int before = parent && !asideNow[parent] && x->openWild[parent].ok ? x->openWild[parent].percent : 0;
        if (from) how = DEX_PROVIDE_RAISE;
        else if (wild && (wild > 10 || wild >= before)) how = DEX_PROVIDE_CATCH, rank = wild > 10 ? 1 : 2;
        else if (before) how = DEX_PROVIDE_CATCH_RAISE, from = parent, rank = before > 10 ? 1 : 2;
        if (s == provide.species && how) provide.valid = f;
        else if (s == provide.species && f - provide.valid < 3600 && f >= provide.valid) how = provide.how, from = provide.from; /* (a
                                       misread: the party's lead read mid-change, its Squirtle not there for a frame, and run 2 turned
                                       to Nidorina with its Squirtle Lv 13 of 16) */
        if (!how) {
            provideSeen[s] = 0;
            continue;
        }
        int wait = how == DEX_PROVIDE_RAISE ? (self ? 0 : 1 + busy) : how == DEX_PROVIDE_CATCH && self && dexWanted(out, s) ? 0 : 3 + !self + 2 * busy;
        if (!provideSeen[s]) provideSeen[s] = f;
        if (getenv("FR_DEBUG_PROVIDE")) /* DEBUG */
            fprintf(stderr, "provide #%03d: how %d from #%03d, wild %d%%, before %d%%, wait %d min, seen %ld frames ago%s\n", s, how, from, wild, before, wait,
                    f - provideSeen[s], s == provide.species ? " (on it)" : "");
        rank = 2 * rank + !self; /* (of two as quick, the one this run lacks too: run 1 raised a Gloom for the LeafGreen runs before
                                    the Kadabra it lacked itself) */
        if (s == provide.species) rank = -1; /* (the one it's on stays) */
        else if (f - provideSeen[s] < wait * 3600L) continue;
        if (rank < pickRank) pick = s, pickHow = how, pickFrom = from, pickRank = rank;
    }
    if (pick != provide.species) provide.species = pick, provide.since = provide.moved = provide.valid = f, provide.key = 0;
    provide.how = pickHow, provide.from = pickFrom;
    if (pick) {
        uint32_t key = heldKey(fr, pick) * 7919u + heldKey(fr, pickFrom);
        if (key != provide.key) provide.key = key, provide.moved = f;
        if (f - provide.moved > 90 * 3600L) /* nothing to show for it: the others' turn */
            provideRest[pick] = f + 4 * 60 * 3600L, provide.species = provide.how = provide.from = pick = 0;
    }
    if (!pick) return;
    char how[56], name[13], before[13];
    frSpeciesName(fr, pick, name), frSpeciesName(fr, pickFrom, before);
    if (pickHow == DEX_PROVIDE_CATCH || pickHow == DEX_PROVIDE_CATCH_RAISE) { /* caught for it: wanted (a spare, if it's had) */
        int c = pickHow == DEX_PROVIDE_CATCH ? pick : pickFrom;
        const Way *open = &x->openWild[c];
        DexEntry *e = &out->e[c];
        if (open->ok && !dexWanted(out, c)) {
            e->action = open->percent > 10 ? DEX_CATCH : DEX_HUNT, e->how = open->how, e->map = open->map, e->percent = open->percent;
            e->need = DEX_NEEDS, e->from = 0, e->script = 0;
            describe(fr, t, c, open, how, sizeof how);
            if (c != pick) snprintf(e->text, sizeof e->text, "%s, to raise into %s: %s", now->owned[c] ? "again" : "for the fleet", name, how);
            else snprintf(e->text, sizeof e->text, "%s: %s", now->owned[c] ? "a spare to lend" : "for the fleet too", how);
        }
    }
    if (pickHow != DEX_PROVIDE_CATCH && !now->owned[pick]) { /* (its own too, raised) */
        DexEntry *e = &out->e[pick];
        e->action = DEX_GET, e->how = DEX_EVOLVE, e->from = pickFrom, e->map = -1, e->need = DEX_NEEDS, e->script = 0;
        snprintf(e->text, sizeof e->text, "raise %s into it: no run holds one", before);
    }
}

int dexProvide(FR *fr, int *from, int *how) {
    dexNow(fr); /* (the plan works it out) */
    bool on = provide.fr == fr && provide.species > 0;
    if (from) *from = on ? provide.from : 0;
    if (how) *how = on ? provide.how : 0;
    return on ? provide.species : 0;
}

void dexPlan(FR *fr, const bool *team, DexPlan *out) {
    memset(out, 0, sizeof *out);
    static _Thread_local Now now;
    static _Thread_local Weigh x;
    lookAround(fr, &now);
    x.fr = fr, x.t = dexTable(fr), x.other = dexOther(fr), x.now = &now;
    static bool sure[2][DEX_SPECIES], any[2][DEX_SPECIES], sureDone[2];
    int game = gameOf(fr);
    if (x.other) { /* (the other game's labels aren't this one's, but every map it weighs by name is in both) */
        pthread_mutex_lock(&building);
        if (!sureDone[!game]) otherGame(fr, x.other, sure[!game], any[!game]), sureDone[!game] = true;
        pthread_mutex_unlock(&building);
        memcpy(x.otherSure, sure[!game], sizeof x.otherSure), memcpy(x.otherAny, any[!game], sizeof x.otherAny);
    }
    weigh(&x);
    /* The living dex (living.h) first: the plan of what's held and how the rest are got, worked out here where the one-off ways are weighed
       (the Pokédex says nothing of whether a gift's been given: a second weighing with what's held for what's owned, and a one-off left only if its
       giver still would), and stored for the breeding, raising and stone jobs to ask */
    bool post = frFlag(fr, 0x82C); /* the Hall of Fame: "later" is now, so anything in the wild that's open is hunted, odds or not */
    bool living = post && livingOn(fr);
    static _Thread_local Weigh xl;
    static _Thread_local Now nl;
    static _Thread_local Living lvPlan;
    if (living) {
        int heldNow[DEX_SPECIES];
        uint8_t wild[DEX_SPECIES], oneOff[DEX_SPECIES] = {0};
        livingHeld(fr, heldNow);
        nl = now, nl.living = true;
        for (int s = 1; s < DEX_SPECIES; s++) nl.owned[s] = heldNow[s] > 0, nl.held[s] = heldNow[s];
        xl = x, xl.now = &nl;
        weigh(&xl);
        for (int s = 1; s < DEX_SPECIES; s++) wild[s] = x.openWild[s].ok ? x.openWild[s].percent : 0;
        for (int s = 1; s <= DEX_KANTO; s++) {
            const Way *w = &xl.direct[s];
            if (!heldNow[s] && w->ok) oneOff[s] = w->need || w->how == DEX_PRIZE ? 2 : 1; /* (a prize is never "open now": it's coins at ₽20 each, ₽130,000 to ₽200,000
                                       for a Porygon, and what it is a one-off of is also caught, hatched or swapped for: Scyther's 5500 coins beat its 4% catch at 20,000
                                       frames to 22,500, and no job spends coins on anything but Porygon, so run 1 waited for a Scyther nothing would fetch, and run 4
                                       for a Pinsir) */
        }
        livingPlan(x.t, heldNow, wild, oneOff, fleetDemand, &lvPlan);
        livingStore(fr, &lvPlan);
    }
    /* What a trade wants (for one it's the best way to), Ditto (to breed), and the team's: caught now, rare or not. */
    bool needed[DEX_SPECIES] = {0};
    for (int s = 1; s <= DEX_KANTO; s++) {
        if (now.owned[s]) continue;
        if (x.best[s].how == DEX_TRADE && x.best[s].from > 0) needed[x.best[s].from] = true;
        if (x.best[s].how == DEX_BREED && x.t->ditto) needed[x.t->ditto] = true;
    }
    for (int s = 1; team && s <= DEX_KANTO; s++) needed[s] |= team[s];
    /* Breeding at Four Island (see dexBreed) */
    int breedParent = 0;
    bool breedDitto = false;
    int breed = dexBreed(fr, &breedParent, &breedDitto); /* (with none in hand, the two-Ditto rule below hunts one, as for all of them) */
    /* An in-game trade's bait already in the Pokédex but not in hand (the Abra evolved, the Spearow let go): another, caught
       again. Mr. Mime, Jynx and Farfetch'd waited on what no run would look for. */
    bool bait[DEX_SPECIES] = {0}, held[DEX_SPECIES] = {0};
    {
        FRState st;
        frState(fr, &st);
        static _Thread_local FRStored pc[420];
        for (int i = 0; i < st.partyCount; i++) held[frNational(fr, st.party[i].speciesId) % DEX_SPECIES] = true;
        for (int i = 0, n = frStored(fr, pc, 420); i < n; i++) held[frNational(fr, pc[i].speciesId) % DEX_SPECIES] = true;
        for (int s = 1; s <= DEX_KANTO; s++) /* (an evolution's too, after the Hall of Fame: Wigglytuff from a Jigglypuff in hand) */
            if (!now.owned[s] && !(fleetOwned[s] && !(team && team[s])) && /* (not for what another run has: run 3 fished the Safari
                                       Zone for a 1% Dragonair, to raise a Dragonite the fleet already had) */
                (x.best[s].how == DEX_TRADE || (x.best[s].how == DEX_EVOLVE && frFlag(fr, 0x82C))) && x.best[s].from > 0 &&
                x.best[s].from <= DEX_KANTO && now.owned[x.best[s].from] && !held[x.best[s].from])
                bait[x.best[s].from] = true;
    }
    /* Two Dittos for each run after the Hall of Fame (the user's rule): one stays with the Day Care lady, the partner of every egg
       and never lent, and one's kept in the party or PC, where the card counts it (see fleetCopies). Hunted till this run holds
       both (caught again, if its Pokédex has one, and by this run for itself: not waited for as a loan): runs 2-5 each had one in
       the Day Care and none a run could lend, and the card read it as held. */
    if (post && x.t->ditto > 0 && x.t->ditto <= DEX_KANTO) {
        int own[DEX_SPECIES];
        ownCopies(fr, own);
        if (own[x.t->ditto] < 2) needed[x.t->ditto] = bait[x.t->ditto] = true;
    }
    /* The living dex (living.h): a specimen of each species held, so what the plan has caught in the wild is wanted whether the Pokédex has it or
       not (caught again, as Ditto's second is) */
    if (living)
        for (int s = 1; s <= DEX_KANTO; s++)
            if (lvPlan.how[s] == LV_CATCH && lvPlan.make[s] > 0) needed[s] = bait[s] = true;
    for (int s = 1; s <= DEX_KANTO; s++) {
        DexEntry *e = &out->e[s];
        const Way *best = &x.best[s], *open = &x.openWild[s], *anywhere = &x.bestWild[s];
        char how[56];
        e->need = DEX_NEEDS, e->map = -1;
        bool unheld = fleetKnown && fleetOwned[s] && !fleetHeld[s]; /* in some run's Pokédex, but no run has one to lend */
        if (now.owned[s] && bait[s] && open->ok) { /* (caught before, wanted again: see bait) */
            e->action = DEX_HUNT, e->how = open->how, e->map = open->map, e->percent = open->percent;
            describe(fr, x.t, s, open, how, sizeof how);
            snprintf(e->text, sizeof e->text, "again, %s: %s", s == x.t->ditto ? "two to keep" : living ? "for the living dex" : "to trade or evolve", how);
        } else if (now.owned[s]) {
            e->action = DEX_OWNED;
            snprintf(e->text, sizeof e->text, "caught");
        } else if (post && s == breed) { /* no run has one to lend: hatched at the Day Care from one of its family here */
            char from[13];
            frSpeciesName(fr, breedParent, from);
            e->action = DEX_GET, e->how = DEX_BREED, e->from = breedParent, e->map = -1;
            snprintf(e->text, sizeof e->text, "breed from %s at Four Island's Day Care%s", from, breedDitto ? "" : " (a Ditto first)");
        } else if (fleetOwned[s] && !post && !needed[s]) { /* another run has it: by trade after the Hall of Fame, not a hunt now */
            e->action = DEX_LATER, e->need = DEX_NEED_CHAMPION, e->map = -1;
            snprintf(e->text, sizeof e->text, "later: from the fleet (another run has it)");
        } else if (fleetOwned[s] && !needed[s] && !(unheld && open->ok && !(fleetProviding[s] && open->percent <= 10))) { /* ...and after
                                                     it too: a loan from that run (its party or PC), never a hunt (post-game runs spent
                                                     days hunting, and stuck at legendaries' puzzles, for what the fleet already had);
                                                     unless no run holds one and it's in the wild here (then caught, below), and it isn't
                                                     a rare one another run's making (run 1 fished the Safari Zone for a 1% Dragonair,
                                                     with a Dratini to raise in run 3's PC) */
            e->action = DEX_GET, e->how = DEX_RUN, e->map = -1;
            snprintf(e->text, sizeof e->text, "by trade: %s", !unheld ? "another run has it" : fleetBreeding[x.t->egg[s]] ? "another run's breeding one"
                                                                                 : fleetProviding[s] ? "another run's making one" : "no run holds one now");
        } else if (open->ok && open->percent > 10) {
            e->action = DEX_CATCH, e->how = open->how, e->map = open->map, e->percent = open->percent;
            describe(fr, x.t, s, open, e->text, sizeof e->text);
        } else if (needed[s] && open->ok) {
            e->action = DEX_NEED, e->how = open->how, e->map = open->map, e->percent = open->percent;
            describe(fr, x.t, s, open, how, sizeof how);
            snprintf(e->text, sizeof e->text, "%s %s", team && team[s] ? "for the team:" : s == x.t->ditto ? "two to keep:" : "for a trade:", how);
        } else if (best->ok && (!best->rare || !dexWild(best->how)) && !(post && best->need && open->ok) &&
                   !(post && open->ok && (best->how == DEX_RUN || best->how == DEX_VERSION || best->how == DEX_PRIZE))) { /* (a rare
                                       one's family: from the one hunted, or by trade; after the Hall of Fame, not waiting on what
                                       isn't open, nor on another run's trade or coins for what's in the wild here: four runs sat
                                       in Pokémon Centers with the Safari Zone's Chansey, Kangaskhan and Tauros open) */
            e->action = best->need ? DEX_LATER : DEX_GET, e->how = best->how, e->map = best->map, e->from = best->from, e->percent = best->percent;
            e->script = best->script, e->param = best->param;
            describe(fr, x.t, s, best, how, sizeof how);
            if (best->need) e->need = rank(best->need) - 1, snprintf(e->text, sizeof e->text, "later: %s (%s)", how, dexNeedName(e->need));
            else snprintf(e->text, sizeof e->text, "%s", how);
        } else if (post && open->ok) { /* after the Hall of Fame: in the wild and open, whatever the odds */
            e->action = DEX_HUNT, e->how = open->how, e->map = open->map, e->percent = open->percent;
            describe(fr, x.t, s, open, how, sizeof how);
            snprintf(e->text, sizeof e->text, "post-game: %s", how);
        } else if (!anywhere->ok && !best->ok) {
            e->action = DEX_NONE;
            snprintf(e->text, sizeof e->text, "not in %s's play: an event", x.t->game);
        } else if (open->ok && open->percent * 3 >= anywhere->percent * 2) { /* its family's only way in: the odds open now are
                                                                                 within 2/3 of the best there are */
            e->action = DEX_HUNT, e->how = open->how, e->map = open->map, e->percent = open->percent;
            describe(fr, x.t, s, open, how, sizeof how);
            snprintf(e->text, sizeof e->text, "hunt: %s", how);
        } else {
            const Way *w = anywhere->ok ? anywhere : best;
            e->action = DEX_LATER, e->how = w->how, e->map = w->map, e->percent = w->percent, e->from = w->from;
            e->need = w->need ? rank(w->need) - 1 : DEX_NEEDS;
            describe(fr, x.t, s, w, how, sizeof how);
            snprintf(e->text, sizeof e->text, "later: hunt at %s%s%s%s", how, w->need ? " (" : "", w->need ? dexNeedName(e->need) : "", w->need ? ")" : "");
        }
        /* Before the Hall of Fame nothing's caught for the Pokédex (the user's rule): only what the team wants (bot.c's
           storyCatch, an HM's learner); the rest waits for after it, as it would have been got */
        bool wild = e->action == DEX_CATCH || e->action == DEX_HUNT || e->action == DEX_NEED;
        if (!post && wild && team && team[s] && e->action == DEX_CATCH)
            describe(fr, x.t, s, open, how, sizeof how), snprintf(e->text, sizeof e->text, "for the team: %s", how);
        else if (!post && wild && !(team && team[s]) && now.owned[s])
            e->action = DEX_OWNED, e->map = -1, snprintf(e->text, sizeof e->text, "caught");
        else if (!post && wild && !(team && team[s])) {
            char was[sizeof e->text];
            memcpy(was, e->text, sizeof was);
            e->action = DEX_LATER, e->need = DEX_NEED_CHAMPION;
            snprintf(e->text, sizeof e->text, "after the Hall of Fame: %s", was);
        }
        if (asideNow[s] && (e->action == DEX_CATCH || e->action == DEX_HUNT || e->action == DEX_NEED || (e->action == DEX_GET && e->how == DEX_STATIC))) {
            char was[sizeof e->text]; /* tried long enough without a catch (a one-off's balls, the Safari Zone's encounters): a while
                                         later (see dexAside) */
            memcpy(was, e->text, sizeof was);
            e->action = DEX_LATER, e->need = DEX_NEEDS;
            snprintf(e->text, sizeof e->text, "set aside a while: %s", was);
        }
    }
    for (int s = 1; living && s <= DEX_KANTO; s++) { /* the living dex's one-offs: a gift, a battle, a trade, a fossil, a prize, as the plan weighed them */
        const Way *w = &xl.direct[s];
        char how[56];
        DexEntry *e = &out->e[s];
        if (lvPlan.how[s] != LV_ONEOFF || lvPlan.make[s] <= 0 || !w->ok) continue;
        e->action = w->need ? DEX_LATER : DEX_GET, e->how = w->how, e->map = w->map, e->from = w->from, e->percent = w->percent, e->script = w->script,
        e->param = w->param, e->need = w->need ? rank(w->need) - 1 : DEX_NEEDS;
        describe(fr, x.t, s, w, how, sizeof how);
        if (w->need) snprintf(e->text, sizeof e->text, "later: %s (%s)", how, dexNeedName(e->need));
        else snprintf(e->text, sizeof e->text, "for the living dex: %s", how);
    }
    provision(fr, &x, &now, out); /* (what this run makes for the fleet, and what that wants caught) */
    for (int s = 1; s <= DEX_KANTO; s++) out->counts[out->e[s].action]++;
}

/* Kept per thread (each run plays on its own), redone when what it depends on moves: the Pokédex, the bag, the party, the
   badges; and every few seconds of play regardless. */
static _Thread_local struct {
    FR *fr;
    long at, planned; /* last asked for, and last worked out */
    uint32_t key;
    bool team[DEX_SPECIES], teamMoved; /* dexTeam's, and whether they've changed since the plan */
    DexPlan plan;
} cached;

static uint32_t stateKey(FR *fr) {
    FRState s;
    frState(fr, &s);
    uint32_t h = 2166136261u;
    for (int i = 1; i <= DEX_KANTO; i++) h = (h ^ frOwned(fr, i)) * 16777619u;
    int ditto = frFlag(fr, 0x82C) ? dexTable(fr)->ditto : 0;
    if (ditto > 0 && ditto <= DEX_KANTO) { /* (the two Dittos' count: one caught into the PC ends the hunt now, not up to 10 game seconds
                                       on, when another's thrown at) */
        int own[DEX_SPECIES];
        ownCopies(fr, own);
        h = (h ^ (uint32_t)(own[ditto] < 2 ? own[ditto] + 1 : 3)) * 16777619u;
    }
    h = (h ^ openNow(fr)) * 16777619u;
    if (livingOn(fr)) { /* (what's held, a few of each: one caught into the PC ends the want at once, as Ditto's) */
        int held[DEX_SPECIES];
        livingHeld(fr, held);
        for (int i = 1; i <= DEX_KANTO; i++) h = (h ^ (uint32_t)(held[i] > 4 ? 4 : held[i])) * 16777619u;
    }
    for (int i = 0; i < s.partyCount; i++) h = (h ^ s.party[i].speciesId) * 16777619u;
    return (h ^ s.partyCount) * 16777619u;
}

const DexPlan *dexNow(FR *fr) {
    long f = frFrames(fr);
    if (cached.fr == fr && f >= cached.at && f - cached.at < 60) return &cached.plan;
    uint32_t key = stateKey(fr);
    if (cached.fr != fr || key != cached.key || cached.teamMoved || f < cached.at || f < cached.planned || (f - cached.planned > 600 && frFlag(fr, 0x82C)))
        dexPlan(fr, cached.team, &cached.plan), cached.key = key, cached.teamMoved = false, cached.planned = f; /* (after the Hall of
                                       Fame every 10 game seconds too, whatever else: the fleet's jobs go by the clock, see provision;
                                       asked for every few frames, `at` alone never got that far) */
    cached.fr = fr, cached.at = f;
    return &cached.plan;
}

void dexTeam(const bool *team) {
    static const bool none[DEX_SPECIES];
    if (!team) team = none;
    if (memcmp(cached.team, team, sizeof cached.team)) memcpy(cached.team, team, sizeof cached.team), cached.teamMoved = true;
}

void dexFleet(const bool *owned) {
    bool now[DEX_SPECIES] = {0};
    for (int n = 1; owned && n < DEX_SPECIES; n++) now[n] = owned[n];
    if (memcmp(fleetOwned, now, sizeof now)) memcpy(fleetOwned, now, sizeof now), cached.teamMoved = true; /* (plan afresh) */
}

void dexAside(const bool *aside) {
    bool now[DEX_SPECIES] = {0};
    for (int n = 1; aside && n < DEX_SPECIES; n++) now[n] = aside[n];
    if (memcmp(asideNow, now, sizeof now)) memcpy(asideNow, now, sizeof now), cached.teamMoved = true; /* (plan afresh) */
}

void dexFleetHeld(const uint8_t *held, const uint8_t *lack, const bool *breeding) {
    bool b[DEX_SPECIES] = {0};
    uint8_t l[DEX_SPECIES] = {0}, h[DEX_SPECIES] = {0};
    for (int n = 1; n < DEX_SPECIES; n++) h[n] = held ? held[n] : 0, l[n] = lack ? lack[n] : 0, b[n] = breeding && breeding[n];
    bool known = held != NULL;
    if (known != fleetKnown || memcmp(h, fleetHeld, sizeof h) || memcmp(l, fleetLack, sizeof l) || memcmp(b, fleetBreeding, sizeof b))
        memcpy(fleetHeld, h, sizeof h), memcpy(fleetLack, l, sizeof l), memcpy(fleetBreeding, b, sizeof b), fleetKnown = known,
            cached.teamMoved = true; /* (plan afresh) */
}

int dexFamily(FR *fr, int national) {
    const DexTable *t = dexTable(fr);
    for (int k = 0; k < 4 && national > 0 && national < DEX_SPECIES && t->parent[national]; k++) national = t->parent[national];
    return national;
}

bool dexFleetHas(int national) { return national > 0 && national < DEX_SPECIES && fleetOwned[national]; }
int dexFleetCopies(int national) { return fleetKnown && national > 0 && national < DEX_SPECIES ? fleetHeld[national] : 0; }
bool dexFleetKnown(void) { return fleetKnown; }

bool dexHave(FR *fr, int national) {
    if (national > 0 && national < DEX_SPECIES && livingOn(fr)) return national > 150 || livingNow(fr)->held[national] > 0; /* (the living dex: one in hand; past
                                       Kanto's 150 nothing's wanted for its own sake: a wild Sentret isn't worth the balls) */
    return frOwned(fr, national);
}

static _Thread_local int slotNow = -1; /* dexSlot's */

void dexSlot(int slot) {
    if (slot != slotNow) slotNow = slot, cached.teamMoved = true; /* (plan afresh) */
}

int dexChoice(FR *fr, int choice) {
    static const int took[4] = {0, 0, 0x232, 0x278}; /* each set taken from: Mt. Moon's (either fossil's script sets it), the Dojo's */
    if (choice < 2 || choice > 3 || frFlag(fr, took[choice])) return 0; /* (the starters: the fleet gives each slot its own) */
    const DexTable *t = dexTable(fr);
    int set[4], n = 0;
    for (int i = 0; i < t->count; i++) { /* the set, by national number */
        int s = t->sources[i].species, k = n;
        if (t->sources[i].choice != choice || s > DEX_KANTO || n == 4) continue;
        bool again = false;
        for (int j = 0; j < n; j++) again |= set[j] == s;
        if (again) continue;
        while (k > 0 && set[k - 1] > s) set[k] = set[k - 1], k--;
        set[k] = s, n++;
    }
    int mine = slotNow >= 0 && n ? set[slotNow % n] : 0, lack = 0, have = 0;
    for (int k = 0; k < n; k++)
        if (fleetOwned[set[k]]) have++;
        else if (!lack) lack = set[k];
    if (have && lack && (!mine || fleetOwned[mine])) return lack; /* (the slot's in the fleet and another isn't: the runs that take
                                                                     that one are behind, or starting over) */
    return mine;
}

void dexForget(FR *fr) {
    if (cached.fr == fr) cached.fr = NULL;
    if (provide.fr == fr) provide.fr = NULL; /* (its clocks start over) */
    if (openSeen.fr == fr) openSeen.fr = NULL;
    if (caveFor == fr) caveFor = NULL;
}

void dexFleetDemand(const uint8_t *demand) {
    uint8_t now[DEX_SPECIES] = {0};
    for (int n = 1; demand && n < DEX_SPECIES; n++) now[n] = demand[n];
    if (memcmp(fleetDemand, now, sizeof now)) memcpy(fleetDemand, now, sizeof now), cached.teamMoved = true; /* (plan afresh) */
}

void dexFleetProviding(const bool *providing) {
    bool now[DEX_SPECIES] = {0};
    for (int n = 1; providing && n < DEX_SPECIES; n++) now[n] = providing[n];
    if (memcmp(fleetProviding, now, sizeof now)) memcpy(fleetProviding, now, sizeof now), cached.teamMoved = true; /* (plan afresh) */
}

static uint32_t openThisFrame(FR *fr) { /* (asked for map after map as routes are planned) */
    if (openSeen.fr != fr || openSeen.at != frFrames(fr)) openSeen.fr = fr, openSeen.at = frFrames(fr), openSeen.open = openNow(fr);
    return openSeen.open;
}

int dexWildAt(FR *fr, int map, int how, FRWild *out, int max) {
    const DexTable *t = dexTable(fr);
    uint32_t open = openThisFrame(fr);
    int n = 0;
    for (int i = map >= 0 && map < 43 << 8 ? t->wildFirst[map] : 0; map >= 0 && map < 43 << 8 && i < t->wildFirst[map] + t->wildCount[map] && n < max; i++) {
        const DexSource *s = &t->sources[i];
        if (s->how == how && !(s->need & ~open)) out[n++] = (FRWild){s->species, s->minLevel, s->maxLevel, s->percent};
    }
    return n;
}

int dexOpenWild(FR *fr, int species, int *level) {
    const DexTable *t = dexTable(fr);
    uint32_t open = openThisFrame(fr);
    int best = 0;
    for (int i = 0; i < t->count; i++) {
        const DexSource *s = &t->sources[i];
        if (s->species != species || !dexWild(s->how) || s->how == DEX_ROCK_SMASH || (s->need & ~open) || s->percent <= best) continue; /* (no hunt smashes rocks: see weigh) */
        best = s->percent;
        if (level) *level = s->maxLevel;
    }
    return best;
}

void dexWildOdds(FR *fr, uint8_t odds[DEX_SPECIES]) {
    const DexTable *t = dexTable(fr);
    uint32_t open = openThisFrame(fr);
    memset(odds, 0, DEX_SPECIES);
    for (int i = 0; i < t->count; i++) {
        const DexSource *s = &t->sources[i];
        if (s->species > 0 && s->species < DEX_SPECIES && dexWild(s->how) && s->how != DEX_ROCK_SMASH && !(s->need & ~open) && s->percent > odds[s->species]) odds[s->species] = s->percent;
    }
}

int dexWantedThere(FR *fr, int map, int how, char *names, size_t size) {
    const DexTable *t = dexTable(fr);
    const DexPlan *p = dexNow(fr);
    struct { uint32_t open; } seen = {openThisFrame(fr)};
    int odds = 0;
    size_t used = 0;
    if (names) names[0] = 0;
    if (map < 0 || map >= 43 << 8) return 0;
    for (int i = t->wildFirst[map]; i < t->wildFirst[map] + t->wildCount[map]; i++) {
        const DexSource *s = &t->sources[i];
        if (s->how != how || (s->need & ~seen.open) || s->species > DEX_KANTO || !dexWanted(p, s->species)) continue;
        odds += s->percent;
        char name[13];
        frSpeciesName(fr, s->species, name);
        if (names && used < size) used += snprintf(names + used, size - used, "%s%s", used ? ", " : "", name);
    }
    return odds;
}
