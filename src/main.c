// main.c: fr, for driving FireRed (or, with --game leafgreen, LeafGreen) headless from the command line. Run it from
// the project folder.
//   ./fr boot          new game: title screen to the player's bedroom. Saves states/bedroom.state, out/boot.gif
//                      (the intro, fast-forwarded) and out/bedroom.png
//   ./fr walk          loads the bedroom, walks around, and prints where the game's memory says the player is;
//                      saves out/walk.gif
//   ./fr state [file]  what the game's memory says, from a saved state (default states/bedroom.state)
//   ./fr starter [bulbasaur|squirtle|charmander]
//                      from power-on, the bot plays until it has that starter (default Charmander), headless;
//                      saves states/starter.state and out/starter.png
//   ./fr rival [--from file]
//                      plays on through the rival's battle in Oak's lab (from power-on, or a saved state such as
//                      states/starter.state); saves states/rival.state and out/rival.png
//   ./fr viridian [--from file]
//                      plays on north through Route 1 to Viridian City, fighting wild Pokémon on the way (running
//                      if hurt); saves states/viridian.state and out/viridian.png
//   ./fr parcel [--from file]
//                      Oak's errand: the Parcel from the Viridian Mart, a Pokémon Center stop if hurt, and back to
//                      Oak's lab for the Pokédex; saves states/parcel.state and out/parcel.png
//   ./fr catch [--from file] [--limit n]
//                      hunts for Pokémon you don't have yet: picks the nearest area with some (from the game's encounter
//                      tables), walks its grass, weakens and catches them, healing and buying Poké Balls as needed;
//                      stops after n catches, or when nothing new is within reach; saves states/catch.state
//   ./fr watch [--runs n] [--remote host]
//                      the fleet in a window: 3 FireRed and 3 LeafGreen runs, one of each starter in each, playing
//                      here (or on another Mac running ./fr serve)
//   ./fr serve [--runs n] [--speed s]
//                      the fleet with no window, for watching from another Mac
//   ./fr map [file]    the current map as text: # walls, D doors/stairs (and where they go), T trigger tiles,
//                      o people and items, @ the player, , tall grass, ~ water, v ^ < > ledges (the way you hop)
#include "bot.h"
#include "fleet.h"
#include "fr.h"
#include "watch.h"
#include "wire.h"

static const char *LESSONS = "states/lessons.txt";
static const char *SOCKET = "Development/pokemonfireredai/fleet.sock"; /* where ./fr serve listens, from the serving Mac's home */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

/* The ROM in this folder for a game: the .gba whose header (at 0xAC) has its code, at the revision (at 0xBC) its symbol
   file matches. */
static const char *findRom(const FleetGame *game) {
    static char name[2][1024];
    char *out = name[game == &GAMES[1]];
    DIR *d = opendir(".");
    for (struct dirent *e; d && (e = readdir(d));) {
        size_t n = strlen(e->d_name);
        if (n <= 4 || strcasecmp(e->d_name + n - 4, ".gba")) continue;
        FILE *f = fopen(e->d_name, "rb");
        unsigned char header[0xC0] = {0};
        bool match = f && fread(header, 1, sizeof header, f) == sizeof header && !memcmp(header + 0xAC, game->code, 4) && header[0xBC] == game->revision;
        if (f) fclose(f);
        if (match) {
            snprintf(out, 1024, "%s", e->d_name);
            closedir(d);
            return out;
        }
    }
    if (d) closedir(d);
    return NULL;
}

static void show(const FRState *s) {
    printf("  %s%s, map %d.%d at (%d, %d), play time %d:%02d:%02d, badges %d\n", s->player[0] ? s->player : "(no name yet)",
           s->overworld ? " in the overworld" : " in a menu or cutscene", s->mapGroup, s->mapNum, s->x, s->y, s->hours, s->minutes, s->seconds,
           __builtin_popcount(s->badges));
    for (int i = 0; i < s->partyCount; i++)
        printf("    %d. %-10s %-10s Lv %3d  HP %d/%d\n", i + 1, s->party[i].nickname, s->party[i].species, s->party[i].level, s->party[i].hp, s->party[i].maxHp);
    if (!s->partyCount) printf("    (no Pokémon yet)\n");
}

static void printMap(FR *fr) {
    FRMap m;
    FRState s;
    frState(fr, &s);
    if (!frMap(fr, &m)) {
        printf("No map loaded\n");
        return;
    }
    printf("%s (map %d.%d), %d x %d\n", m.name[0] ? m.name : "?", m.group, m.num, m.width, m.height);
    for (int y = 0; y < m.height; y++) {
        printf("  ");
        for (int x = 0; x < m.width; x++) {
            int behavior = m.behavior[y * m.width + x];
            char c = m.wall[y * m.width + x] ? '#' : behavior == FR_GRASS ? ',' : frSurfable(fr, behavior) ? '~' : behavior == FR_LEDGE_SOUTH ? 'v'
                   : behavior == FR_LEDGE_NORTH ? '^' : behavior == FR_LEDGE_EAST ? '>' : behavior == FR_LEDGE_WEST ? '<' : '.';
            for (int i = 0; i < m.coordCount; i++) c = m.coords[i].x == x && m.coords[i].y == y ? 'T' : c;
            for (int i = 0; i < m.warpCount; i++) c = m.warps[i].x == x && m.warps[i].y == y ? 'D' : c;
            for (int i = 0; i < m.liveCount; i++) c = m.live[i].x == x && m.live[i].y == y ? 'o' : c;
            printf("%c", x == s.x && y == s.y ? '@' : c);
        }
        printf("\n");
    }
    for (int i = 0; i < m.warpCount; i++) printf("  door at (%d, %d) -> map %d.%d\n", m.warps[i].x, m.warps[i].y, m.warps[i].group, m.warps[i].num);
    for (int i = 0; i < m.templateCount; i++) printf("  object %d placed at (%d, %d), script %08x\n", m.templates[i].localId, m.templates[i].x, m.templates[i].y, m.templates[i].script);
    static const char *habitats[] = {"grass", "water", "rock smash", "fishing"};
    for (int h = FR_LAND; h <= FR_FISHING; h++) {
        FRWild wild[16];
        int n = frWild(fr, m.group, m.num, h, wild, 16);
        if (n) printf("  wild (%s):", habitats[h]);
        for (int i = 0; i < n; i++) {
            char name[13];
            frSpeciesName(fr, wild[i].species, name);
            printf(" %s %d%% (Lv %d-%d)%s", name, wild[i].percent, wild[i].minLevel, wild[i].maxLevel, frOwned(fr, frNational(fr, wild[i].species)) ? " caught" : "");
        }
        if (n) printf("\n");
    }
}

static void everyFourth(FR *fr, void *gif) {
    static int n;
    if (++n % 4 == 0) frGifAdd(gif, fr, 0.05);
}

static const char *STATES = "states"; /* where saves go: states/ for FireRed, states/leafgreen/ for LeafGreen */

static int boot(FR *fr) {
    double start = now();
    FRGif *gif = frGifOpen("out/boot.gif", 1);
    bool ok = frBootNewGame(fr, 60 * 60 * 15, 0, NULL, everyFourth, gif);
    frGifAdd(gif, fr, 2);
    frGifClose(gif);
    printf("%s after %ld frames (%.1f minutes of game time) in %.2f s\n", ok ? "Reached the bedroom" : "Didn't reach the overworld", frFrames(fr),
           frFrames(fr) / 3600.0, now() - start);
    FRState s;
    frState(fr, &s);
    show(&s);
    if (!ok) return 1;
    frScreenshot(fr, "out/bedroom.png");
    char path[256];
    snprintf(path, sizeof path, "%s/bedroom.state", STATES);
    if (!frSaveState(fr, path)) {
        fprintf(stderr, "Couldn't write %s\n", path);
        return 1;
    }
    printf("Saved %s, out/bedroom.png and out/boot.gif\n", path);
    return 0;
}

static int walk(FR *fr) {
    if (!frLoadState(fr, "states/bedroom.state")) {
        fprintf(stderr, "No states/bedroom.state yet; run ./fr boot first\n");
        return 1;
    }
    static const struct {
        uint32_t key;
        int steps;
        const char *name;
    } route[] = {{FR_LEFT, 3, "left"}, {FR_DOWN, 3, "down"}, {FR_RIGHT, 5, "right"}, {FR_UP, 4, "up"}, {FR_LEFT, 2, "left"}, {FR_RIGHT, 4, "right"}, {FR_UP, 2, "up"}};
    FRGif *gif = frGifOpen("out/walk.gif", 2);
    FRState s, was;
    frState(fr, &was);
    show(&was);
    int moved = 0;
    for (size_t r = 0; r < sizeof route / sizeof *route; r++)
        for (int i = 0; i < route[r].steps; i++) {
            for (int f = 0; f < 4; f++) { /* a step takes 16 frames */
                frRun(fr, route[r].key, 4);
                frGifAdd(gif, fr, 1 / 15.0);
            }
            frState(fr, &s);
            bool step = s.x != was.x || s.y != was.y, newMap = s.mapGroup != was.mapGroup || s.mapNum != was.mapNum;
            moved += step;
            printf("  %-5s -> (%d, %d)%s", route[r].name, s.x, s.y, step ? "" : "  blocked (or turning)");
            if (newMap) printf("  now on map %d.%d", s.mapGroup, s.mapNum);
            printf("\n");
            was = s;
        }
    frRun(fr, 0, 30);
    frGifAdd(gif, fr, 1.5);
    frGifClose(gif);
    printf("Moved %d tiles. Saved out/walk.gif\n", moved);
    frState(fr, &s);
    show(&s);
    return 0;
}

static int pickStarter(const char *name) {
    for (int i = BOT_BULBASAUR; i <= BOT_CHARMANDER; i++)
        if (name && !strcasecmp(name, botStarterName(i))) return i;
    return BOT_CHARMANDER;
}

/* Plays a mission headless, printing each new goal; saves states/<name>.state and out/<name>.png at the end. A
   blackout ends a run: it starts over from the same state, up to 5 runs, with what it learned in states/lessons.txt. */
static int play(FR *fr, int which, int mission, const char *from, int limit) {
    const char *name = botMissionName(mission);
    Bot bot;
    double start = now();
    long first = 0;
    for (int attempt = 0; attempt < 5; attempt++) {
        if (from ? !frLoadState(fr, from) : (frReset(fr), false)) {
            fprintf(stderr, "Couldn't load %s\n", from);
            return 1;
        }
        botInit(&bot, which, mission);
        botRecall(&bot, LESSONS);
        bot.catchLimit = limit;
        if (bot.run > 1 || attempt) printf("Run %d (train to Lv %d)\n", bot.run, bot.trainTo);
        first = frFrames(fr);
        char goal[96] = "", action[48] = "";
        while (!bot.done && frFrames(fr) - first < 60 * 60 * 60) {
            frRun(fr, botStep(&bot, fr), 1);
            FRState s;
            if (strcmp(goal, bot.goal)) {
                frState(fr, &s);
                printf("  %7ld  map %d.%d (%2d, %2d)  %s\n", frFrames(fr), s.mapGroup, s.mapNum, s.x, s.y, bot.goal);
                snprintf(goal, sizeof goal, "%s", bot.goal);
            }
            if (bot.inBattle && strcmp(action, bot.action) && bot.keys == FR_A && strcmp(bot.action, "A") && strcmp(bot.action, "FIGHT")) {
                FRBattle b;
                frBattle(fr, &b);
                printf("           %s (HP %d/%d) vs %s (HP %d/%d): %s\n", b.mon[0].name, b.mon[0].hp, b.mon[0].maxHp, b.mon[1].name, b.mon[1].hp,
                       b.mon[1].maxHp, bot.action);
            }
            snprintf(action, sizeof action, "%s", bot.action);
        }
        if (bot.done) botRemember(&bot, LESSONS);
        if (!bot.blackedOut) break;
    }
    bool won = bot.done && !bot.blackedOut;
    printf("%s after %ld frames (%.1f minutes of game time) in %.2f s\n", bot.done ? bot.goal : "Gave up", frFrames(fr) - first,
           (frFrames(fr) - first) / 3600.0, now() - start);
    FRState s;
    frState(fr, &s);
    show(&s);
    char path[64];
    snprintf(path, sizeof path, "out/%s.png", name);
    frScreenshot(fr, path);
    snprintf(path, sizeof path, "%s/%s.state", STATES, won ? name : "stuck");
    if (frSaveState(fr, path)) printf("Saved %s\n", path);
    return won ? 0 : 1;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0); /* progress shows up line by line, even into a file */
    const char *command = argc > 1 ? argv[1] : "", *from = NULL, *named = NULL;
    const char *remote = NULL;
    const FleetGame *game = &GAMES[0];
    int limit = 0, runs = 6, speed = -1; /* (serve: the speed last set, else flat out) */
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--from") && i + 1 < argc) from = argv[++i];
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) game = !strcasecmp(argv[++i], "leafgreen") ? &GAMES[1] : &GAMES[0];
        else if (!strcmp(argv[i], "--runs") && i + 1 < argc) runs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--speed") && i + 1 < argc) speed = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--remote") && i + 1 < argc) remote = argv[++i];
        else if (!strcmp(argv[i], "--limit") && i + 1 < argc) limit = atoi(argv[++i]);
        else named = argv[i];
    }
    int which = pickStarter(named);
    if (strcmp(command, "boot") && strcmp(command, "walk") && strcmp(command, "state") && strcmp(command, "map") && strcmp(command, "starter") &&
        strcmp(command, "rival") && strcmp(command, "viridian") && strcmp(command, "parcel") &&
        strcmp(command, "catch") && strcmp(command, "brock") && strcmp(command, "play") && strcmp(command, "watch") && strcmp(command, "serve")) {
        fprintf(stderr, "usage: ./fr boot | walk | starter [name] | rival | viridian | parcel | catch [--limit n] | brock | play [--from file]\n"
                        "            | watch [--runs n] [--from file] [--remote host] | serve [--runs n] [--speed s] | state [file] | map [file]\n"
                        "       --game leafgreen: LeafGreen instead of FireRed (its saves in states/leafgreen/)\n");
        return 2;
    }
    const char *rom = findRom(game);
    if (!rom) {
        fprintf(stderr, "Put the %s .gba file (US, revision %d) in this folder\n", game->name, game->revision);
        return 1;
    }
    FR *fr = frOpen(rom, game->symbols);
    if (!fr) {
        fprintf(stderr, "Couldn't load %s with %s\n", rom, game->symbols);
        return 1;
    }
    STATES = game->states;
    mkdir("out", 0755);
    mkdir("states", 0755);
    mkdir(game->states, 0755);
    const char *roms[2] = {findRom(&GAMES[0]), findRom(&GAMES[1])};
    int result = 0;
    if (!strcmp(command, "boot")) result = boot(fr);
    else if (!strcmp(command, "walk")) result = walk(fr);
    else if (!strcmp(command, "starter")) result = play(fr, which, BOT_GET_STARTER, from, 0);
    else if (!strcmp(command, "rival")) result = play(fr, which, BOT_BEAT_RIVAL, from, 0);
    else if (!strcmp(command, "viridian")) result = play(fr, which, BOT_REACH_VIRIDIAN, from, 0);
    else if (!strcmp(command, "parcel")) result = play(fr, which, BOT_DELIVER_PARCEL, from, 0);
    else if (!strcmp(command, "catch")) result = play(fr, which, BOT_CATCH, from, limit);
    else if (!strcmp(command, "brock")) result = play(fr, which, BOT_BEAT_BROCK, from, 0);
    else if (!strcmp(command, "play")) result = play(fr, which, BOT_PLAY, from, 0);
    else if (!strcmp(command, "watch")) result = frWatch(roms, runs, from, LESSONS, remote, SOCKET);
    else if (!strcmp(command, "serve")) result = fleetServe(runs, speed, roms, "fleet.sock", LESSONS);
    else {
        char bedroom[256];
        snprintf(bedroom, sizeof bedroom, "%s/bedroom.state", STATES);
        const char *path = named ? named : bedroom;
        FRState s;
        if (frLoadState(fr, path)) {
            frState(fr, &s);
            if (!strcmp(command, "map")) printMap(fr);
            else show(&s);
        } else {
            fprintf(stderr, "Couldn't load %s\n", path);
            result = 1;
        }
    }
    frClose(fr);
    return result;
}
