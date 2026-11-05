// flags state Symbol...: the flags a script checks, sets and clears (checkflag 0x2B, setflag 0x29, clearflag 0x2A)
#include "fr.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (!fr || argc < 3 || !frLoadState(fr, argv[1])) return 1;
    for (int i = 2; i < argc; i++) {
        printf("%s:", argv[i]);
        frScriptEach(fr, frSym(fr, argv[i]), ^(uint32_t a, int op) {
            if (op == 0x2B || op == 0x29 || op == 0x2A) printf(" %s %#x(%d)", op == 0x2B ? "check" : op == 0x29 ? "set" : "clear", frRead(fr, a + 1, 2), frFlag(fr, frRead(fr, a + 1, 2)));
        });
        printf("\n");
    }
    return 0;
}
