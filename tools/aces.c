// aces state: each gym leader's and the League's top level, read from the ROM
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    const char *who[] = {"PewterCity_Gym_EventScript_Brock", "CeruleanCity_Gym_EventScript_Misty", "VermilionCity_Gym_EventScript_LtSurge", "CeladonCity_Gym_EventScript_Erika",
                         "FuchsiaCity_Gym_EventScript_Koga", "SaffronCity_Gym_EventScript_Sabrina", "CinnabarIsland_Gym_EventScript_Blaine", "ViridianCity_Gym_EventScript_Giovanni",
                         "PokemonLeague_LoreleisRoom_EventScript_Lorelei", "PokemonLeague_BrunosRoom_EventScript_Bruno", "PokemonLeague_AgathasRoom_EventScript_Agatha", "PokemonLeague_LancesRoom_EventScript_Lance"};
    for (int i = 0; i < 12; i++) {
        int t = frTrainerId(fr, frSym(fr, who[i])), species[6], levels[6], n = t > 0 ? frTrainerParty(fr, t, species, levels) : 0, top = 0;
        char name[32] = "?"; if (t > 0) frTrainerName(fr, t, name);
        printf("%-14s", name);
        for (int k = 0; k < n; k++) { char sp[16]; frSpeciesName(fr, species[k], sp); printf(" %s %d", sp, levels[k]); top = levels[k] > top ? levels[k] : top; }
        printf("  | top %d cap %d\n", top, top + 2);
    }
}
