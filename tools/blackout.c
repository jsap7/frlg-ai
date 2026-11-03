// blackout in.state out.state: a save that's about to black out, to test what ends a game. Plays the bot (STARTER=0/1/2,
// LG=1) until it's in a battle choosing what to do, then leaves the one out at 1 HP and the rest fainted, and makes the
// foe much stronger and quicker (so running fails and its first hit lands). Saves there. STORY= and RUSH=1 set the bot
// up as tools/exam does (an exam's save: the battle is that fight's).
#include "bot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 3 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "blackout in.state out.state\n"), 1;
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    for (int i = 0; getenv("STORY") && botStoryName(i); i++)
        if (!strcmp(botStoryName(i), getenv("STORY"))) b.storyFrom = i;
    b.rush = getenv("RUSH") != NULL;
    FRBattle bt;
    long f = 0;
    for (; f < 60 * 3600 && !(frBattle(fr, &bt) && bt.phase == FR_CHOOSE_ACTION); f++) frRun(fr, botStep(&b, fr), 1);
    if (!bt.active) return printf("no battle in an hour of play\n"), 1;
    uint32_t mons = frSym(fr, "gBattleMons"), party = frSym(fr, "gPlayerParty");
    int out = frBattlerSlot(fr, 0), count = frRead(fr, frSym(fr, "gPlayerPartyCount"), 1);
    for (int i = 0; i < count; i++) frWrite(fr, party + 100 * i + 86, i == out, 2); /* HP: 1 for the one out, 0 for the rest */
    frWrite(fr, mons + 0x28, 1, 2), frWrite(fr, mons + 6, 1, 2);                   /* ours: 1 HP, speed 1 */
    for (int k = 2; k <= 8; k += 2) frWrite(fr, mons + 0x58 + k, 999, 2);           /* theirs: Attack, Defense, Speed, Sp. Atk 999 */
    printf("after %ld frames: %s battle, %s out (slot %d) vs %s Lv %d\n", f, bt.trainer ? "a trainer" : "a wild", bt.mon[0].name, out, bt.mon[1].name, bt.mon[1].level);
    return frSaveState(fr, argv[2]) ? 0 : 1;
}
