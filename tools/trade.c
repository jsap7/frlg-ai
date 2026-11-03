// trade leader.state follower.state slot slot leader-out.state follower-out.state [swaps]: a link-cable trade between
// two saves (FireRed or LeafGreen, told apart by which ROM takes the save) on a Pokémon Center's 2F, as trade.c does it:
// the cable in, both to the Direct Corner and through the Cable Club, the party slot each offers (swaps 2: traded back
// too, as the fleet does), then out of the room and unplugged. Logs each game's screen as it changes, checks the result,
// and saves both.
//    trade show a.state ...: the party, its trainers and the Pokédex count, to compare
//    trade reload a.state ...: the same after a power cycle and CONTINUE: what the cartridge's own save holds
#include "trade.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *ROMS[2][2] = {{"1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym"},
                                 {"Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym"}};
static const char *GAME[2] = {"FR", "LG"};

/* mGBA won't load a save made with the other ROM, so the one that takes it says which game it is. */
static FR *openSave(const char *path, int *game) {
    for (*game = 0; *game < 2; ++*game) {
        FR *fr = frOpen(ROMS[*game][0], ROMS[*game][1]);
        if (fr && frLoadState(fr, path)) return fr;
        frClose(fr);
    }
    return NULL;
}

static uint32_t trainerId(FR *fr) { return frTrainerIdNumber(fr); }
static uint32_t monOT(FR *fr, int slot) {
    FRMonData d;
    return frPartyData(fr, slot, &d) ? d.otId : 0;
}

static void show(FR *fr, const char *label) {
    FRState s;
    frState(fr, &s);
    int owned = 0;
    for (int n = 1; n <= 151; n++) owned += frOwned(fr, n);
    printf("%s: %s, ID %05u, %d owned, %s (%d,%d)\n", label, s.player, trainerId(fr) & 0xFFFF, owned, frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y);
    for (int i = 0; i < s.partyCount; i++)
        printf("  %d %-10s Lv %-3d OT %05u%s\n", i, s.party[i].species, s.party[i].level, monOT(fr, i) & 0xFFFF, monOT(fr, i) == trainerId(fr) ? "" : " (traded)");
}

static void watch(const Trade *t, int side, int game, long frame) {
    static char seen[2][512];
    char now[512];
    tradeDescribe(t, side, now, sizeof now);
    if (strcmp(now, seen[side])) printf("%6ld %s%d %s\n", frame, GAME[game], side + 1, now), strcpy(seen[side], now);
}

int main(int argc, char **argv) {
    if (argc > 1 && (!strcmp(argv[1], "show") || !strcmp(argv[1], "reload"))) {
        for (int i = 2; i < argc; i++) {
            int game;
            FR *fr = openSave(argv[i], &game);
            if (!fr) continue;
            if (argv[1][0] == 'r') { /* off and on, then CONTINUE: what the cartridge's own save holds */
                frReset(fr);
                for (int tap = 0; tap < 400 && frScreen(fr) != FR_SCREEN_FIELD; tap++) frTap(fr, FR_A);
                frRun(fr, 0, 600);
            }
            show(fr, argv[i]), frClose(fr);
        }
        return 0;
    }
    if (argc < 7) {
        fprintf(stderr, "trade leader.state follower.state leader-slot follower-slot leader-out.state follower-out.state [swaps]\n");
        return 1;
    }
    FR *fr[2];
    int game[2], slot[2] = {atoi(argv[3]), atoi(argv[4])}, swaps = argc > 7 ? atoi(argv[7]) : 1, species[2], owned[2];
    for (int i = 0; i < 2; i++) {
        if (!(fr[i] = openSave(argv[1 + i], &game[i]))) return fprintf(stderr, "%s: no game takes it\n", argv[1 + i]), 1;
        FRState st;
        frState(fr[i], &st);
        species[i] = st.party[slot[i]].speciesId;
        owned[i] = 0;
        for (int n = 1; n <= 151; n++) owned[i] += frOwned(fr[i], n);
        show(fr[i], GAME[game[i]]);
        for (int k = 0; k < 300 && !tradeFloor(fr[i]); k++) frTap(fr[i], FR_B); /* (just warped there: the arrival) */
        if (!tradeFloor(fr[i])) return fprintf(stderr, "%s: not free on a Pokémon Center's 2F\n", argv[1 + i]), 1;
    }
    Trade *t = tradeOpen(fr[0], fr[1], slot[0], slot[1], swaps);
    clock_t began = clock();
    int state = TRADE_GOING;
    for (long frame = 0; state == TRADE_GOING; frame++) {
        state = tradeRun(t, 1);
        watch(t, 0, game[0], frame), watch(t, 1, game[1], frame);
    }
    printf("\n%s after %ld frames (%.1f s)%s%s\n", state == TRADE_DONE ? "Traded" : "Failed", tradeFrames(t), (double)(clock() - began) / CLOCKS_PER_SEC,
           state == TRADE_DONE ? "" : ": ", tradeWhy(t));
    tradeClose(t);
    bool ok = state == TRADE_DONE;
    for (int i = 0; i < 2; i++) {
        frRun(fr[i], 0, 60);
        show(fr[i], GAME[game[i]]);
        FRState st;
        frState(fr[i], &st);
        int got = st.party[slot[i]].speciesId, now = 0;
        for (int n = 1; n <= 151; n++) now += frOwned(fr[i], n);
        char sent[13], came[13];
        frSpeciesName(fr[i], species[i], sent);
        frSpeciesName(fr[i], got, came);
        /* One way, the other's Pokémon with the other's trainer; there and back, its own (evolved, maybe) */
        uint32_t ot = monOT(fr[i], slot[i]), want = swaps % 2 ? trainerId(fr[1 - i]) : trainerId(fr[i]);
        printf("  sent %s, has %s from %05u (%s), Pokédex %d -> %d\n", sent, came, ot & 0xFFFF, ot == want ? "as it should be" : "WRONG trainer", owned[i], now);
        ok &= ot == want && frOwned(fr[i], frNational(fr[i], got)) && (swaps % 2 == 0 || got != species[i]);
    }
    for (int i = 0; i < 2; i++)
        if (!frSaveState(fr[i], argv[5 + i])) ok = false;
    printf("%s\n", ok ? "OK" : "FAILED");
    return ok ? 0 : 1;
}
