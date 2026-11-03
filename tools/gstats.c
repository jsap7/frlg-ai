// gstats state...: the game's own counters (SaveBlock1 + 0x1200, XOR SaveBlock2's key at + 0xF20), nonzero ones
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *NAMES[52] = {"saved game", "first HoF play time", "started trends", "planted berries", "traded bikes", "steps", "got interviewed",
    "total battles", "wild battles", "trainer battles", "entered HoF", "Pokémon captures", "fishing captures", "hatched eggs", "evolved Pokémon",
    "used Pokémon Center", "rested at home", "entered Safari Zone", "used Cut", "smashed rocks", "moved secret base", "Pokémon trades", "unknown 22",
    "link battle wins", "link battle losses", "link battle draws", "used Splash", "used Struggle", "slot jackpots", "roulette wins", "Battle Tower",
    "unknown 31", "Battle Tower streak", "Pokéblocks", "Pokéblocks w/ friends", "won link contest", "entered contest", "won contest", "shopped",
    "used Itemfinder", "got rained on", "checked Pokédex", "received ribbons", "jumped down ledges", "watched TV", "checked clock",
    "won lottery", "used Day Care", "rode cable car", "hot springs", "Union Room battles", "Berry Crush"};
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    for (int a = 1; a < argc; a++) {
        frLoadState(fr, argv[a]);
        uint32_t sb1 = frRead(fr, 0x03005008, 4), key = frRead(fr, frRead(fr, 0x0300500c, 4) + 0xF20, 4);
        printf("%s:", argv[a] + (strrchr(argv[a], '/') ? strrchr(argv[a], '/') - argv[a] + 1 : 0));
        for (int i = 0; i < 52; i++) { uint32_t v = frRead(fr, sb1 + 0x1200 + 4 * i, 4) ^ key; if (v) printf(" %s=%u", NAMES[i], v); }
        printf("\n");
    }
}
