// hexd state addr count: halfwords at a ROM address
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    frLoadState(fr, argv[1]);
    uint32_t a = strtoul(argv[2], 0, 16);
    for (int i = 0; i < atoi(argv[3]); i++) printf("%08x: %04x\n", a + 2 * i, frRead(fr, a + 2 * i, 2));
}
