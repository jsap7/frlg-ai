// exam [-n timings] [-j jobs] [-s starters] [-u levels] [-lg] [-build] [name...]: the gym exams, a table of win rates. Each is a
// save in front of a fight (a gym leader, a rival's scene, the League) with a team at that point's level cap and a bag to
// match, built from a late-game base save; the bot plays the fight from there after a different number of idle frames
// each time (the game's luck), with each starter (the rival's team follows it). Exams build once into exams/ (again with
// -build); the base saves are copies of runs' (states/exams/base-fr.state from FireRed, base-lg.state from LeafGreen:
// any save with all 8 badges and Silph Co done).
//   exam                   every exam, each starter, 6 timings
//   exam -u 4              ...with every team 4 levels under the cap (each such set of saves is built once too)
//   exam -v brock 2 40     one trial, printing what the bot's doing as it changes (starter 2, 40 idle frames)
// Every trial runs with the game's options as the bot sets them (text FAST, battle scene OFF: see bot.c optionsMenus); EXAM_OLD_OPTIONS=1 for
// the game's own (text MID, battle scene ON).
#include "bot.h"
#include "world.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { LEADER, RIVAL, LEAGUE };

/* team: the line each member starts as (the starter's comes first), caught at Lv 5 unless "/level" says otherwise
   (a gift); each is raised to the cap as the bot would (teamGrow), or to "@level" ("STARTER@35": the starter's: a team
   as the old bot raised them, one carry and filler). hms: taught as the story would, to whoever gives up least for it
   (see bot.c's teach). The cap: the next leader's top level + 2; none after 8 badges. */
typedef struct {
    const char *name, *story;  /* the exam, and the story step the bot's on (Bot.storyFrom) */
    int kind;
    const char *map, *target;  /* where, and whose fight: a leader's script, or a rival's trigger (its script's name) */
    int badges, level;
    const char *team, *hms, *bag;
} Exam;

static const Exam EXAMS[] = {
    {"brock", "Pewter Gym · Brock", LEADER, "PewterCity_Gym", "_EventScript_Brock", 0, 16, "CATERPIE WEEDLE PIDGEY RATTATA MANKEY", "", "POTION 3"},
    {"misty", "Cerulean Gym · Misty", LEADER, "CeruleanCity_Gym", "_EventScript_Misty", 1, 23, "PIDGEY CATERPIE ABRA MANKEY PARAS", "", "POTION 5"},
    {"rival-cerulean", "Bill · the S.S. Ticket", RIVAL, "CeruleanCity", "_EventScript_RivalTriggerMid", 2, 26, "PIDGEY CATERPIE ABRA MANKEY PARAS", "", "POTION 5"},
    {"carry-cerulean", "Bill · the S.S. Ticket", RIVAL, "CeruleanCity", "_EventScript_RivalTriggerMid", 2, 26, /* (run 2's blackout: Wartortle 35, the
                                                                                                    rest Lv 2-7, healing that over-fired) */
     "STARTER@35 BEEDRILL@13 BUTTERFREE@11 RATTATA@3 WEEDLE@6 PIDGEY@4", "", "POTION 5"},
    {"rival-ssanne", "S.S. Anne · HM01 Cut", RIVAL, "SSAnne_2F_Corridor", "_EventScript_RivalTriggerMid", 2, 26, "PIDGEY CATERPIE ABRA MANKEY DIGLETT", "", "SUPER POTION 5"},
    {"surge", "Vermilion Gym · Lt. Surge", LEADER, "VermilionCity_Gym", "_EventScript_LtSurge", 2, 26, "DIGLETT GEODUDE PIDGEY CATERPIE ABRA", "CUT", "SUPER POTION 5"},
    {"erika", "Celadon Gym · Erika", LEADER, "CeladonCity_Gym", "_EventScript_Erika", 3, 31, "PIDGEY SPEAROW CATERPIE DROWZEE DIGLETT", "CUT", "SUPER POTION 8 REVIVE 2"},
    {"rival-tower", "Pokémon Tower · Mr. Fuji", RIVAL, "PokemonTower_2F", "_EventScript_RivalTriggerDown", 4, 45, "PIDGEY SPEAROW ABRA DROWZEE DIGLETT", "CUT", "SUPER POTION 10 REVIVE 3"},
    {"koga", "Fuchsia Gym · Koga", LEADER, "FuchsiaCity_Gym", "_EventScript_Koga", 4, 45, "PIDGEY SNORLAX/30 ABRA DROWZEE DIGLETT", "CUT", "SUPER POTION 10 REVIVE 3"},
    {"rival-silph", "Silph Co 7F · Lapras", RIVAL, "SilphCo_7F", "_EventScript_RivalTriggerTop", 5, 45, "PIDGEY SNORLAX/30 ABRA DROWZEE DIGLETT", "CUT STRENGTH", "HYPER POTION 10 REVIVE 3"},
    {"sabrina", "Saffron Gym · Sabrina", LEADER, "SaffronCity_Gym", "_EventScript_Sabrina", 5, 45, "PIDGEY SNORLAX/30 GASTLY LAPRAS/25 DIGLETT", "CUT STRENGTH SURF", "HYPER POTION 10 REVIVE 3"},
    {"blaine", "Cinnabar Gym · Blaine", LEADER, "CinnabarIsland_Gym", "_EventScript_Blaine", 6, 49, "LAPRAS/25 SNORLAX/30 PIDGEY DIGLETT GASTLY", "CUT STRENGTH SURF", "HYPER POTION 10 REVIVE 3"},
    {"giovanni", "Viridian Gym · Giovanni", LEADER, "ViridianCity_Gym", "_EventScript_Giovanni", 7, 52, "LAPRAS/25 SNORLAX/30 PIDGEY GASTLY DIGLETT", "CUT STRENGTH SURF", "HYPER POTION 10 REVIVE 3"},
    {"rival-22", "Victory Road 1F · a boulder to the switch", RIVAL, "Route22", "_EventScript_LateRivalTriggerMid", 8, 52, "LAPRAS/25 SNORLAX/30 PIDGEY GASTLY DIGLETT", "CUT STRENGTH SURF", "HYPER POTION 10 REVIVE 3"},
    {"league", "Elite Four · Lorelei", LEAGUE, "IndigoPlateau_PokemonCenter_1F", NULL, 8, 60, "LAPRAS/25 SNORLAX/30 PIDGEY GASTLY MAGNEMITE", "CUT STRENGTH SURF", "HYPER POTION 10 FULL RESTORE 5 REVIVE 5"},
};
enum { EXAM_COUNT = sizeof EXAMS / sizeof EXAMS[0] };
static const int STARTERS[3] = {1, 7, 4}; /* Bulbasaur, Squirtle, Charmander: Bot's order, and VAR_STARTER_MON's */

static bool lg;
static int under; /* levels under the cap */

static FR *game(void) {
    return lg ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
}

static void savePath(const Exam *e, int starter, char out[96]) {
    snprintf(out, 96, "exams/%s-%s-%d%s%.0d.state", lg ? "lg" : "fr", e->name, starter, under ? "-u" : "", under);
}

static uint32_t sb1(FR *fr) { return frRead(fr, frSym(fr, "gSaveBlock1Ptr"), 4); }
static uint32_t sb2(FR *fr) { return frRead(fr, frSym(fr, "gSaveBlock2Ptr"), 4); }
static void setFlag(FR *fr, int flag, bool on) {
    uint32_t a = sb1(fr) + 0xEE0 + flag / 8;
    frWrite(fr, a, on ? frRead(fr, a, 1) | 1 << (flag % 8) : frRead(fr, a, 1) & ~(1 << (flag % 8)), 1);
}
static void setVar(FR *fr, int var, int value) { frWrite(fr, sb1(fr) + 0x1000 + 2 * (var - 0x4000), value, 2); }

static int speciesNamed(FR *fr, const char *name) {
    for (int s = 1; s < 412; s++) {
        char n[13];
        frSpeciesName(fr, s, n);
        if (!strcmp(n, name)) return s;
    }
    return 0;
}
static int moveNamed(FR *fr, const char *name) {
    FRMove m;
    for (int id = 1; id <= 354; id++)
        if (frMoveInfo(fr, id, &m) && !strcmp(m.name, name)) return id;
    return 0;
}

/* Runs a script as the game runs a step's or a talk's (ScriptContext_SetupScript), from RAM or ROM. */
static void runScript(FR *fr, uint32_t script) {
    uint32_t ctx = frSym(fr, "sGlobalScriptContext");
    frWrite(fr, ctx + 0, 0, 1), frWrite(fr, ctx + 1, 1, 1), frWrite(fr, ctx + 8, script, 4);
    frWrite(fr, ctx + 0x5C, frSym(fr, "gScriptCmdTable"), 4), frWrite(fr, ctx + 0x60, frSym(fr, "gScriptCmdTableEnd"), 4);
    frWrite(fr, frSym(fr, "sGlobalScriptContextStatus"), 0, 1), frWrite(fr, frSym(fr, "sLockFieldControls"), 1, 1);
}

static bool warp(FR *fr, int g, int n, int x, int y) {
    uint32_t buf = frSym(fr, "gStringVar4") + 0x300; /* warp, waitstate, releaseall, end */
    uint8_t s[] = {0x39, (uint8_t)g, (uint8_t)n, 0xFF, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8), 0x27, 0x6B, 0x02};
    for (unsigned i = 0; i < sizeof s; i++) frWrite(fr, buf + i, s[i], 1);
    runScript(fr, buf);
    for (int i = 0; i < 60; i++) {
        frRun(fr, 0, 10);
        FRState st;
        frState(fr, &st);
        if (st.mapGroup == g && st.mapNum == n && st.overworld && !st.locked) return frRun(fr, 0, 30), true;
    }
    return false;
}

/* A party Pokémon written from scratch, as the game lays one out (100 bytes; see fr.c's substruct): the player's own,
   IVs 15, no EVs, a neutral nature, full HP and PP. */
static void writeMon(FR *fr, uint32_t at, int slot, int species, int level, const int moves[4]) {
    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
    uint32_t ot = frRead(fr, sb2(fr) + 0xA, 4), personality = 25 * (1000 + 37 * slot); /* % 25 == 0: Hardy */
    while (((ot >> 16) ^ (ot & 0xFFFF) ^ (personality >> 16) ^ (personality & 0xFFFF)) < 8) personality += 25 * 24; /* not shiny */
    FRSpecies sp;
    frSpeciesInfo(fr, species, &sp);
    uint32_t data[12] = {0}, key = personality ^ ot; /* G, A, E, M: three words each */
    uint32_t *g = data, *a = data + 3, *m = data + 9;
    g[0] = species, g[1] = frExperience(fr, sp.growth, level), g[2] = 70 << 8; /* friendship */
    for (int k = 0; k < 4; k++) {
        FRMove mv;
        int pp = moves[k] && frMoveInfo(fr, moves[k], &mv) ? mv.pp : 0;
        if (k < 2) a[0] |= (uint32_t)moves[k] << 16 * k;
        else a[1] |= (uint32_t)moves[k] << 16 * (k - 2);
        a[2] |= (uint32_t)pp << 8 * k;
    }
    m[0] = 0x58 << 8 | (uint32_t)(5 | (lg ? 5 : 4) << 7 | 4 << 11) << 16; /* met in Pallet at Lv 5, this game, a Poké Ball */
    m[1] = 15 | 15 << 5 | 15 << 10 | 15 << 15 | 15 << 20 | 15 << 25;
    uint16_t sum = 0;
    for (int i = 0; i < 12; i++) sum += (data[i] & 0xFFFF) + (data[i] >> 16);
    for (int i = 0; i < 100; i++) frWrite(fr, at + i, 0, 1);
    frWrite(fr, at, personality, 4), frWrite(fr, at + 4, ot, 4);
    uint32_t names = frSym(fr, "gSpeciesNames") + 11 * species;
    for (int i = 0; i < 10; i++) frWrite(fr, at + 8 + i, frRead(fr, names + i, 1), 1);
    frWrite(fr, at + 0x12, 2, 1), frWrite(fr, at + 0x13, 2, 1); /* English; has a species */
    for (int i = 0; i < 7; i++) frWrite(fr, at + 0x14 + i, frRead(fr, sb2(fr) + i, 1), 1);
    frWrite(fr, at + 0x1C, sum, 2);
    const char *order = orders[personality % 24];
    for (int s = 0; s < 4; s++) {
        int from = (int)(strchr("GAEM", order[s]) - "GAEM");
        for (int w = 0; w < 3; w++) frWrite(fr, at + 32 + 12 * s + 4 * w, data[3 * from + w] ^ key, 4);
    }
    int hp = (2 * sp.hp + 15) * level / 100 + level + 10;
    int base[5] = {sp.attack, sp.defense, sp.speed, sp.spAttack, sp.spDefense};
    frWrite(fr, at + 0x54, level, 1), frWrite(fr, at + 0x56, hp, 2), frWrite(fr, at + 0x58, hp, 2);
    for (int i = 0; i < 5; i++) frWrite(fr, at + 0x5A + 2 * i, (2 * base[i] + 15) * level / 100 + 5, 2);
}

/* The bag's Items pocket, emptied, then filled: "HYPER POTION 10 REVIVE 3". Quantities are XORed with the key. */
static void fillBag(FR *fr, const char *bag) {
    uint32_t pockets = frSym(fr, "gBagPockets"), slots = frRead(fr, pockets, 4), key = frRead(fr, sb2(fr) + 0xF20, 4) & 0xFFFF;
    int capacity = frRead(fr, pockets + 4, 1), n = 0;
    for (int i = 0; i < capacity; i++) frWrite(fr, slots + 4 * i, 0, 2), frWrite(fr, slots + 4 * i + 2, key, 2);
    char words[160], name[32] = "";
    snprintf(words, sizeof words, "%s", bag);
    for (char *w = strtok(words, " "); w; w = strtok(NULL, " ")) {
        if (!isdigit((unsigned char)w[0])) {
            snprintf(name + strlen(name), sizeof name - strlen(name), "%s%s", name[0] ? " " : "", w);
            continue;
        }
        int item = frItemId(fr, name);
        if (item > 0 && n < capacity) frWrite(fr, slots + 4 * n, item, 2), frWrite(fr, slots + 4 * n++ + 2, atoi(w) ^ key, 2);
        name[0] = 0;
    }
}

/* Teaching an HM the way bot.c's teach does: to whoever can learn it and gives up least (a free slot, a move that doesn't
   hit), the higher level of a tie. */
static void teachHM(FR *fr, int count, int species[6], int levels[6], int moves[6][4], int move, int tm) {
    int learner = -1, forget = -1;
    double least = 1e9;
    for (int i = 0; i < count; i++) {
        if (!frCanLearnTM(fr, species[i], tm)) continue;
        int f = -1;
        for (int k = 0; k < 4 && f < 0; k++) f = !moves[i][k] ? k : -1;
        bool room = f >= 0;
        if (!room) f = teamForget(fr, species[i], moves[i], move);
        for (int k = 0; k < 4 && !room && f < 0; k++)
            if (!teamHM(moves[i][k]) && (f < 0 || teamWorth(fr, species[i], moves[i][k]) < teamWorth(fr, species[i], moves[i][f]))) f = k;
        if (f < 0) continue;
        double loss = room ? 0 : teamWorth(fr, species[i], moves[i][f]);
        if (loss < least || (loss == least && levels[i] > levels[learner])) learner = i, forget = f, least = loss;
    }
    if (learner >= 0) moves[learner][forget] = move;
}

static int storyStep(const char *name) {
    for (int i = 0; botStoryName(i); i++)
        if (!strcmp(botStoryName(i), name)) return i;
    return -1;
}

/* A rival's trigger: where it is, and the var (and value) that has it run. */
static bool trigger(FR *fr, int g, int n, uint32_t script, int *x, int *y, int *var, int *value) {
    uint32_t groups = frSym(fr, "gMapGroups"), header = frRead(fr, frRead(fr, groups + 4 * g, 4) + 4 * n, 4), events = frRead(fr, header + 4, 4);
    int coords = frRead(fr, events + 2, 1);
    uint32_t table = frRead(fr, events + 12, 4);
    for (int i = 0; i < coords; i++) {
        uint32_t c = table + 16 * i;
        if (frRead(fr, c + 12, 4) != script) continue;
        *x = (int16_t)frRead(fr, c, 2), *y = (int16_t)frRead(fr, c + 2, 2), *var = frRead(fr, c + 6, 2), *value = frRead(fr, c + 8, 2);
        return true;
    }
    return false;
}

static bool league(FR *fr, int id) {
    char name[32];
    frTrainerName(fr, id, name);
    return !strncmp(name, "ELITE FOUR", 10) || !strncmp(name, "CHAMPION", 8);
}

/* A trainer's, beaten or not: frScriptTrainer follows the branches as things stand, and one beaten branches past it. */
static int scriptTrainer(FR *fr, uint32_t script) {
    int t = frTrainerId(fr, script);
    return t > 0 ? t : frScriptTrainer(fr, script);
}

/* The exam's fight: the trainer (for the League, the Champion's flag stands in) */
static int opponent(FR *fr, const Exam *e) {
    char script[96];
    snprintf(script, sizeof script, "%s%s", e->map, e->target ? e->target : "");
    return e->kind == LEAGUE ? 0 : scriptTrainer(fr, frSym(fr, script));
}

static bool build(const Exam *e, int starter) {
    FR *fr = game();
    char base[64], out[96];
    snprintf(base, sizeof base, "states/exams/base-%s.state", lg ? "lg" : "fr");
    if (!frLoadState(fr, base)) return fprintf(stderr, "no base save %s\n", base), false;
    frRun(fr, 0, 30);
    int g, n, x = -1, y = -1, var = 0, value = 0;
    if (!frFindMap(fr, e->map, &g, &n)) return fprintf(stderr, "%s: no map %s\n", e->name, e->map), false;
    setVar(fr, 0x4031, starter);
    for (int i = 0; i < 8; i++) setFlag(fr, 0x820 + i, i < e->badges);
    static FRMap m;
    frMapAt(fr, g, n, &m);
    char script[96];
    snprintf(script, sizeof script, "%s%s", e->map, e->target ? e->target : "");
    if (e->kind == LEADER) { /* beside the leader (below, if there's floor); the gym's other trainers beaten */
        for (int i = 0; i < m.templateCount; i++) {
            int t = m.templates[i].trainerType ? scriptTrainer(fr, m.templates[i].script) : -1;
            if (t > 0) setFlag(fr, 0x500 + t, m.templates[i].script != frSym(fr, script));
            if (m.templates[i].script != frSym(fr, script)) continue;
            setFlag(fr, 0x500 + opponent(fr, e), false);
            static const int dx[4] = {0, -1, 1, 0}, dy[4] = {1, 0, 0, -1};
            for (int d = 0; d < 4 && x < 0; d++) {
                int tx = m.templates[i].x + dx[d], ty = m.templates[i].y + dy[d];
                if (tx >= 0 && ty >= 0 && tx < m.width && ty < m.height && !m.wall[ty * m.width + tx]) x = tx, y = ty;
            }
        }
    } else if (e->kind == RIVAL) { /* on the trigger, its scene due */
        if (!trigger(fr, g, n, frSym(fr, script), &x, &y, &var, &value)) return fprintf(stderr, "%s: no trigger\n", e->name), false;
        setVar(fr, var, value);
        setFlag(fr, 0x500 + opponent(fr, e), false);
    } else { /* the League: every member and Champion not yet beaten; at the Plateau's Center, by the way in */
        for (int t = 1; t < 743; t++)
            if (league(fr, t)) setFlag(fr, 0x500 + t, false);
        for (int f = 0x4B8; f <= 0x4BB; f++) setFlag(fr, f, false);
        setFlag(fr, 0x82C, false);
        for (int i = 0; i < m.warpCount; i++)
            if (!strcmp(frMapLabel(fr, m.warps[i].group, m.warps[i].num), "PokemonLeague_LoreleisRoom")) x = m.warps[i].x, y = m.warps[i].y + 2;
    }
    if (x < 0 || !warp(fr, g, n, x, y)) return fprintf(stderr, "%s: couldn't get there\n", e->name), false;
    if (e->kind == RIVAL) setVar(fr, var, value); /* (the map's load may have its own ideas) */

    int count = 0, species[6], levels[6], moves[6][4];
    char words[160];
    snprintf(words, sizeof words, "%s", e->team);
    int to[6] = {e->level - under};
    species[count] = STARTERS[starter], levels[count++] = 5;
    for (char *w = strtok(words, " "); w && count < 6; w = strtok(NULL, " ")) {
        char *at = strchr(w, '/'), *fixed = strchr(w, '@');
        if (fixed) *fixed++ = 0;
        if (at) *at++ = 0;
        if (!strcmp(w, "STARTER")) {
            to[0] = fixed ? atoi(fixed) : to[0];
            continue;
        }
        if (!(species[count] = speciesNamed(fr, w))) return fprintf(stderr, "%s: no species %s\n", e->name, w), false;
        to[count] = fixed ? atoi(fixed) : e->level - under;
        levels[count] = at ? atoi(at) : to[count] < 5 ? to[count] : 5;
        count++;
    }
    for (int i = 0; i < count; i++) {
        int level = to[i];
        teamWildMoves(fr, species[i], levels[i], moves[i]);
        species[i] = teamGrow(fr, species[i], levels[i], moves[i], level > levels[i] ? level : levels[i]);
        levels[i] = level > levels[i] ? level : levels[i];
    }
    snprintf(words, sizeof words, "%s", e->hms);
    for (char *w = strtok(words, " "); w; w = strtok(NULL, " ")) {
        static const char *hms[] = {"CUT", "FLY", "SURF", "STRENGTH"};
        for (int k = 0; k < 4; k++)
            if (!strcmp(w, hms[k])) teachHM(fr, count, species, levels, moves, moveNamed(fr, w), 50 + k);
    }
    uint32_t party = frSym(fr, "gPlayerParty");
    for (int i = 0; i < 6; i++) {
        if (i < count) writeMon(fr, party + 100 * i, i, species[i], levels[i], moves[i]);
        else for (int b = 0; b < 100; b++) frWrite(fr, party + 100 * i + b, 0, 1);
    }
    frWrite(fr, frSym(fr, "gPlayerPartyCount"), count, 1);
    uint32_t storage = frRead(fr, frSym(fr, "gPokemonStoragePtr"), 4); /* the PC emptied: these six are the team */
    for (int i = 0; i < 420 * 80; i += 4) frWrite(fr, storage + 4 + i, 0, 4);
    fillBag(fr, e->bag);
    frRun(fr, 0, 10);
    savePath(e, starter, out);
    mkdir("exams", 0755);
    bool ok = frSaveState(fr, out);
    FRState s;
    frState(fr, &s);
    printf("built %s: %s (%d,%d) vs trainer %d; party", out, frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y, opponent(fr, e));
    for (int i = 0; i < s.partyCount; i++) printf(" %s %d", s.party[i].species, s.party[i].level);
    printf("\n");
    frClose(fr);
    return ok;
}

/* One trial's result, as a line: exam starter delay W/L/T frames fainted hp% heals revives beaten foe... */
typedef struct {
    int exam, starter, delay;
    char result; /* W, L, or T (out of time) */
    long frames;
    int fainted, hp, heals, revives, beaten; /* beaten: League members (the Champion counts 5) */
    bool ready;                              /* the team plan (team.h) called the team ready going in */
    char foe[64];
} Trial;

static int itemsHeld(FR *fr, const char *const *names, int count) {
    int held = 0;
    for (int i = 0; i < count; i++) held += frItemCount(fr, frItemId(fr, names[i]));
    return held;
}
static const char *HEAL_ITEMS[] = {"POTION", "SUPER POTION", "HYPER POTION", "MAX POTION", "FULL RESTORE"}, *REVIVES[] = {"REVIVE", "MAX REVIVE"};

static Trial trial(int index, int starter, int delay, bool verbose) {
    const Exam *e = &EXAMS[index];
    Trial t = {index, starter, delay, 'T'};
    char path[96];
    savePath(e, starter, path);
    FR *fr = game();
    if (!frLoadState(fr, path)) {
        snprintf(t.foe, sizeof t.foe, "no save");
        return t;
    }
    if (!getenv("EXAM_OLD_OPTIONS")) frSetOptions(fr, 2, true); /* the game's options as the bot sets them (bot.c optionsMenus); EXAM_OLD_OPTIONS=1: as a save has them */
    frRun(fr, 0, delay);
    int foe = opponent(fr, e), heals = itemsHeld(fr, HEAL_ITEMS, 5), revives = itemsHeld(fr, REVIVES, 2);
    FRState start;
    TeamPlan ready;
    frState(fr, &start);
    t.ready = teamPlan(fr, &start, e->kind == LEAGUE ? frScriptTrainer(fr, frSym(fr, "PokemonLeague_LoreleisRoom_EventScript_Lorelei")) : foe, 101, -1, &ready);
    if (e->kind == RIVAL) { /* its scene, as stepping on the trigger starts it, with the plan's opener first (as the bot
                               puts it before it steps on one: see bot.c's open) */
        FRState s;
        TeamPlan plan;
        frState(fr, &s);
        teamPlan(fr, &s, foe, 101, -1, &plan);
        uint32_t party = frSym(fr, "gPlayerParty");
        for (int i = 0; i < 100 && plan.lead > 0; i++) {
            uint32_t a = frRead(fr, party + i, 1), z = frRead(fr, party + 100 * plan.lead + i, 1);
            frWrite(fr, party + i, z, 1), frWrite(fr, party + 100 * plan.lead + i, a, 1);
        }
        char script[96];
        snprintf(script, sizeof script, "%s%s", e->map, e->target);
        runScript(fr, frSym(fr, script));
    }
    Bot b;
    botInit(&b, starter, BOT_PLAY);
    b.rush = true, b.storyFrom = storyStep(e->story);
    long limit = e->kind == LEAGUE ? 600000 : 60000;
    int champs[8], champions = 0;
    for (int c = 1; c < 743 && e->kind == LEAGUE; c++) {
        char name[32];
        frTrainerName(fr, c, name);
        if (!strncmp(name, "CHAMPION", 8) && champions < 8) champs[champions++] = c;
    }
    char last[200] = "";
    for (t.frames = 0; t.frames < limit; t.frames++) {
        frRun(fr, botStep(&b, fr), 1);
        if (verbose) {
            char line[200];
            snprintf(line, sizeof line, "%s · %s", b.goal, b.why);
            if (strcmp(line, last)) printf("%7ld %s\n", t.frames, line), strcpy(last, line);
        }
        if (t.frames % 30) continue;
        FRState s;
        frState(fr, &s);
        int h = itemsHeld(fr, HEAL_ITEMS, 5), r = itemsHeld(fr, REVIVES, 2); /* used: what goes missing as it goes (the
                                                                     Hall of Fame's reload reads oddly at the end) */
        if (s.overworld || s.battle) t.heals += h < heals ? heals - h : 0, t.revives += r < revives ? revives - r : 0, heals = h, revives = r;
        bool champion = false; /* (the Champion's own flag: the game's comes after the Hall of Fame and the credits) */
        for (int c = 0; c < champions; c++) champion |= frTrainerBeaten(fr, champs[c]);
        t.beaten = champion;
        for (int f = 0x4B8; f <= 0x4BB; f++) t.beaten += frFlag(fr, f);
        bool won = e->kind == LEAGUE ? champion : frTrainerBeaten(fr, foe);
        if (b.blackedOut || s.whiteout) t.result = 'L';
        else if (won && !s.battle) t.result = 'W';
        if (t.result != 'T') break;
    }
    FRState s;
    frState(fr, &s);
    int hp = 0, max = 0;
    for (int i = 0; i < s.partyCount; i++) t.fainted += s.party[i].hp == 0, hp += s.party[i].hp, max += s.party[i].maxHp;
    t.hp = t.result == 'L' ? 0 : max ? hp * 100 / max : 0;
    snprintf(t.foe, sizeof t.foe, "%s", t.result == 'W' ? "-" : t.result == 'L' ? b.foe : b.goal);
    for (char *c = t.foe; *c; c++) *c = *c == ' ' ? '_' : *c;
    frClose(fr);
    return t;
}

static int delayOf(int k) { return 7 + 53 * k; }

int main(int argc, char **argv) {
    int timings = 6, jobs = (int)sysconf(_SC_NPROCESSORS_ONLN) - 2, starters = 7;
    bool rebuild = false, chosen[EXAM_COUNT] = {0}, any = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v") && i + 3 < argc) { /* one trial, out loud */
            int index = -1;
            for (int k = 0; k < EXAM_COUNT; k++)
                if (!strcmp(EXAMS[k].name, argv[i + 1])) index = k;
            if (index < 0) return fprintf(stderr, "no exam %s\n", argv[i + 1]), 1;
            for (int k = 1; k < i; k++) under = !strcmp(argv[k], "-u") ? atoi(argv[k + 1]) : under;
            Trial t = trial(index, atoi(argv[i + 2]), atoi(argv[i + 3]), true);
            printf("%c after %ld frames: %d fainted, %d%% HP left, %d heals, %d revives, %d of the League; %s\n", t.result, t.frames, t.fainted, t.hp, t.heals, t.revives, t.beaten, t.foe);
            return 0;
        }
        if (!strcmp(argv[i], "-n") && i + 1 < argc) timings = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-j") && i + 1 < argc) jobs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) { /* "02": Bulbasaur and Charmander */
            starters = 0;
            for (const char *c = argv[++i]; *c; c++) starters |= 1 << (*c - '0');
        } else if (!strcmp(argv[i], "-u") && i + 1 < argc) under = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-lg")) lg = true;
        else if (!strcmp(argv[i], "-build")) rebuild = true;
        else
            for (int k = 0; k < EXAM_COUNT; k++)
                if (!strcmp(EXAMS[k].name, argv[i]) || (strchr(argv[i], '*') && !strncmp(EXAMS[k].name, argv[i], strchr(argv[i], '*') - argv[i]))) chosen[k] = any = true;
    }
    if (jobs < 1) jobs = 1;
    for (int k = 0; k < EXAM_COUNT; k++) chosen[k] |= !any;
    for (int k = 0; k < EXAM_COUNT; k++)
        for (int s = 0; s < 3; s++) {
            char path[96];
            struct stat st;
            savePath(&EXAMS[k], s, path);
            if (chosen[k] && starters >> s & 1 && (rebuild || stat(path, &st))) build(&EXAMS[k], s);
        }

    /* Every trial in its own process, `jobs` at once; each sends back its Trial. */
    static Trial results[EXAM_COUNT * 3 * 64];
    int total = 0, next = 0, running = 0;
    struct { pid_t pid; int fd, at; } live[64];
    static Trial todo[EXAM_COUNT * 3 * 64];
    for (int k = 0; k < EXAM_COUNT; k++)
        for (int s = 0; s < 3; s++)
            for (int d = 0; d < timings && d < 64; d++)
                if (chosen[k] && starters >> s & 1) todo[total++] = (Trial){k, s, delayOf(d)};
    fprintf(stderr, "%d trials, %d at a time\n", total, jobs);
    while (next < total || running) {
        while (next < total && running < jobs && running < 64) {
            int fds[2];
            pipe(fds);
            pid_t pid = fork();
            if (!pid) {
                close(fds[0]);
                Trial t = trial(todo[next].exam, todo[next].starter, todo[next].delay, false);
                write(fds[1], &t, sizeof t);
                _exit(0);
            }
            close(fds[1]);
            live[running++] = (typeof(live[0])){pid, fds[0], next++};
        }
        int status;
        pid_t done = wait(&status);
        for (int i = 0; i < running; i++) {
            if (live[i].pid != done) continue;
            Trial t = todo[live[i].at];
            t.result = 'T', snprintf(t.foe, sizeof t.foe, "crashed");
            if (read(live[i].fd, &t, sizeof t) != sizeof t) t = todo[live[i].at], t.result = 'T', snprintf(t.foe, sizeof t.foe, "crashed");
            close(live[i].fd);
            results[live[i].at] = t;
            live[i] = live[--running];
            fprintf(stderr, "\r%d of %d done", next - running, total);
            break;
        }
    }
    fprintf(stderr, "\n");

    /* The table: per exam, wins by starter, then on average over its wins: fainted, team HP left, items used. */
    if (under) printf("Teams %d levels under the cap\n", under);
    printf("Options: %s\n", getenv("EXAM_OLD_OPTIONS") ? "as the saves have them (text MID, battle scene ON)" : "as the bot sets them (text FAST, battle scene OFF)");
    printf("%-15s %5s %5s %5s %6s %6s  %7s %5s %5s %7s  %s\n", "exam", "Bulb", "Squi", "Char", "all", "ready", "fainted", "hp%", "heals", "revives", "lost to");
    int allWins = 0, allTrials = 0;
    for (int k = 0; k < EXAM_COUNT; k++) {
        if (!chosen[k]) continue;
        int wins[3] = {0}, trials[3] = {0}, w = 0, n = 0, fainted = 0, hp = 0, heals = 0, revives = 0, ready = 0;
        char lost[256] = "";
        for (int i = 0; i < total; i++) {
            Trial *t = &results[i];
            if (t->exam != k) continue;
            trials[t->starter]++, n++, ready += t->ready;
            if (t->result == 'W') wins[t->starter]++, w++, fainted += t->fainted, hp += t->hp, heals += t->heals, revives += t->revives;
            else if (strlen(lost) < 200)
                snprintf(lost + strlen(lost), sizeof lost - strlen(lost), "%s%s%s", lost[0] ? ", " : "", t->result == 'T' ? "stuck: " : "", t->foe);
        }
        char cell[3][16];
        for (int s = 0; s < 3; s++) snprintf(cell[s], 16, trials[s] ? "%d/%d" : "-", wins[s], trials[s]);
        printf("%-15s %5s %5s %5s %5.0f%% %5.0f%%  %7.1f %5.0f %5.1f %7.1f  %s\n", EXAMS[k].name, cell[0], cell[1], cell[2], n ? 100.0 * w / n : 0, n ? 100.0 * ready / n : 0,
               w ? (double)fainted / w : 0, w ? (double)hp / w : 0, w ? (double)heals / w : 0, w ? (double)revives / w : 0, lost);
        allWins += w, allTrials += n;
    }
    printf("%-15s %24.0f%%  (%d of %d)\n", "all", allTrials ? 100.0 * allWins / allTrials : 0, allWins, allTrials);
    printf("(ready: how often the team plan called the team ready going in, against the League's first)\n");
}
