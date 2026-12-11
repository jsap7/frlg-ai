// catchtest in.state seed frames: plays the bot from a save with the game's random state set to `seed`, and reports one RES line about the
// catch of species TARGET (national, default 146 Moltres): balls thrown by kind, turns, our faints, items used, the outcome, game frames.
// A knocked-out one is soft-reset by the bot (the battle's tried again): the run goes on through those tries to a catch, a blackout, the
// bot running from it, or MAXTRY battles. LG=1 STARTER=n SLOT=n as for play. GIVE="ULTRA BALL=47;POKé BALL=100" (or ULTRA_BALL=47,POKé_BALL=100): the bag's counts set
// before it starts. VERBOSE=1: each throw and each turn. IDLE=n: n idle frames first (the randomness moves on). FR_BALLPOLICY=... is
// read by bot.c.
#include "bot.h"
#include "living.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void setItem(FR *fr, const char *name, int count) {
    int item = frItemId(fr, name), pocket = item > 0 ? frItemPocket(fr, item) - 1 : -1;
    if (pocket < 0 || pocket > 4) return (void)fprintf(stderr, "no item %s\n", name);
    int slot = frBagSlot(fr, pocket, item);
    if (slot < 0) slot = frBagSlot(fr, pocket, 0);
    if (slot < 0) return (void)fprintf(stderr, "pocket %d full\n", pocket + 1);
    uint32_t slots = frRead(fr, frSym(fr, "gBagPockets") + 8 * pocket, 4);
    uint32_t key = frRead(fr, frRead(fr, frSym(fr, "gSaveBlock2Ptr"), 4) + 0xF20, 4) & 0xFFFF;
    frWrite(fr, slots + 4 * slot, item, 2);
    frWrite(fr, slots + 4 * slot + 2, (count ^ key) & 0xFFFF, 2);
}

/* a party slot's 4th move set to `move` (PP 15), re-encrypted and its checksum fixed (as givemove) */
static void setMove(FR *fr, int slot, int move) {
    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
    uint32_t mon = frSym(fr, "gPlayerParty") + 100 * slot, personality = frRead(fr, mon, 4), key = personality ^ frRead(fr, mon + 4, 4), data[12];
    for (int i = 0; i < 12; i++) data[i] = frRead(fr, mon + 32 + 4 * i, 4) ^ key;
    int a = (int)(strchr(orders[personality % 24], 'A') - orders[personality % 24]);
    data[a * 3 + 1] = (data[a * 3 + 1] & 0xFFFF) | ((uint32_t)move << 16);
    data[a * 3 + 2] = (data[a * 3 + 2] & 0x00FFFFFF) | (15u << 24);
    uint16_t sum = 0;
    for (int i = 0; i < 12; i++) sum += (data[i] & 0xFFFF) + (data[i] >> 16);
    for (int i = 0; i < 12; i++) frWrite(fr, mon + 32 + 4 * i, data[i] ^ key, 4);
    frWrite(fr, mon + 28, sum, 2);
}

int main(int argc, char **argv) {
    FR *fr = getenv("LG") ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
    if (argc < 4 || !fr || !frLoadState(fr, argv[1])) return fprintf(stderr, "catchtest in.state seed frames\n"), 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    uint32_t seed = (uint32_t)strtoul(argv[2], NULL, 0);
    long frames = atol(argv[3]);
    int target = getenv("TARGET") ? atoi(getenv("TARGET")) : 146;
    int maxTry = getenv("MAXTRY") ? atoi(getenv("MAXTRY")) : 12;
    bool verbose = getenv("VERBOSE") != NULL;
    frSeed(fr, seed * 2654435761u + 0x1234567u);
    if (getenv("IDLE")) frRun(fr, 0, atoi(getenv("IDLE")));
    frRun(fr, 0, 2);
    if (getenv("GIVE")) {
        char *copy = strdup(getenv("GIVE")), *save = NULL;
        for (char *tok = strtok_r(copy, ";,", &save); tok; tok = strtok_r(NULL, ";,", &save)) {
            char *eq = strrchr(tok, '=');
            for (char *c = tok; *c; c++) *c = *c == '_' ? ' ' : *c; /* (ULTRA_BALL=0,POKé_BALL=50: the suite's env field has no spaces or semicolons) */
            if (eq) *eq = 0, setItem(fr, tok, atoi(eq + 1));
        }
        free(copy);
    }
    if (getenv("PARTYFROM")) { /* PARTYFROM=other.state: its party in place of this save's (healed: HP, status; PP as it was there) */
        const char *game = getenv("PARTYGAME"); /* PARTYGAME=fr|lg: which game that save is (as this one by default) */
        bool lg = game ? !strcmp(game, "lg") : getenv("LG") != NULL;
        FR *other = lg ? frOpen("Pokemon - Leaf Green Version (U) (V1.1).gba", "data/pokeleafgreen_rev1.sym") : frOpen("1636 - Pokemon Fire Red (U)(Squirrels).gba", "data/pokefirered.sym");
        if (!other || !frLoadState(other, getenv("PARTYFROM"))) return fprintf(stderr, "no party save\n"), 1;
        frRun(other, 0, 2);
        uint32_t base = frSym(fr, "gPlayerParty"), from = frSym(other, "gPlayerParty"), count = frSym(fr, "gPlayerPartyCount"), ocount = frSym(other, "gPlayerPartyCount");
        int n = frRead(other, ocount, 1);
        for (int i = 0; i < 600; i++) frWrite(fr, base + i, i < 100 * n ? frRead(other, from + i, 1) : 0, 1);
        frWrite(fr, count, n, 1);
        for (int i = 0; i < n; i++) {
            frWrite(fr, base + 100 * i + 0x56, frRead(fr, base + 100 * i + 0x58, 2), 2); /* full HP */
            frWrite(fr, base + 100 * i + 0x50, 0, 4);                                    /* no status */
        }
    }
    if (getenv("GIVEMOVE")) { /* GIVEMOVE=slot:move: that party slot's 4th move (79 Sleep Powder, 95 Hypnosis, 147 Spore, 86 Thunder Wave) */
        int slot = atoi(getenv("GIVEMOVE")), move = atoi(strchr(getenv("GIVEMOVE"), ':') + 1);
        setMove(fr, slot, move);
    }
    if (getenv("SAVEAFTERGIVE")) return frSaveState(fr, getenv("SAVEAFTERGIVE")) ? 0 : 1; /* SAVEAFTERGIVE=out.state: just make that save (the bag as GIVE says, the party as PARTYFROM) */
    Bot b;
    botInit(&b, getenv("STARTER") ? atoi(getenv("STARTER")) : 2, BOT_PLAY);
    dexSlot(getenv("SLOT") ? atoi(getenv("SLOT")) - 1 : (getenv("LG") ? 3 : 0) + b.starter);
    if (getenv("FLEET")) { /* FLEET=all, or national numbers as play's */
        static bool owned[DEX_SPECIES];
        bool all = !strcmp(getenv("FLEET"), "all");
        for (int i = 1; i < DEX_SPECIES; i++) owned[i] = all;
        for (char *p = getenv("FLEET"), *end; !all && *p; p = end) {
            long n = strtol(p, &end, 10);
            if (end == p) end = p + 1;
            else if (n > 0 && n < DEX_SPECIES) owned[n] = true;
        }
        dexFleet(owned);
    }
    static const char *KINDS[4] = {"ULTRA BALL", "GREAT BALL", "POKé BALL", "MASTER BALL"};
    int ids[4], held[4], startBalls[4], thrown[4] = {0}, thrownCalm[4] = {0};
    for (int k = 0; k < 4; k++) ids[k] = frItemId(fr, KINDS[k]), held[k] = startBalls[k] = frItemCount(fr, ids[k]);
    uint16_t bagBefore[400], bagAfter[400];
    frBagCounts(fr, bagBefore);
    int moneyStart = frMoney(fr);
    bool inB = false, putBack = false;
    int wipes = 0;
    long firstFrame = -1, endFrame = 0, lastBattleEnd = 0;
    int battles = 0, kos = 0, reloads = 0, ran = 0, turns = 0, lastTurn = -1, faints = 0, sends = 0, level = 0, foeMax = 0, hitsTaken = 0, totalAlive0 = -1;
    long damageTaken = 0, foeTurnsAwake = 0;
    int lastLeadHp = -1, lastLeadSlot = -1, partyHp[6] = {0}, caught = 0, firstThrowTurn = -1, prevAlive = -1, minAlive = 99, minHpSum = 1 << 30, firstHpPct = -1;
    long hpPctSum = 0;
    char firstLead[16] = "";
    bool black = false;
    char foeMoves[120] = "", lastGoal[96] = "", endWhy[16] = "TIMEOUT";
    long f;
    int stuckWas = b.stuck;
    for (f = 0; f < frames; f++) {
        frRun(fr, botStep(&b, fr), 1);
        FRState s;
        frState(fr, &s);
        int lv = 0;
        int foeSpecies = b.inBattle ? frBattlerSpecies(fr, 1, &lv) : 0; /* (the bot's own flag: true through the bag and party screens too) */
        bool on = b.inBattle && foeSpecies == target;
        if (on && !inB) {
            FRBattle bt;
            frBattle(fr, &bt);
            inB = true, battles++;
            if (firstFrame < 0) {
                firstFrame = f, level = lv, foeMax = bt.mon[1].maxHp;
                for (int i = 0; i < 4; i++)
                    if (bt.mon[1].moves[i]) snprintf(foeMoves + strlen(foeMoves), sizeof foeMoves - strlen(foeMoves), "%s%s/%d", i ? " " : "", bt.mon[1].moveNames[i], bt.mon[1].pp[i]);
                frBagCounts(fr, bagBefore); /* (as the battle began: the walk before it may spend things) */
                for (int k = 0; k < 4; k++) held[k] = startBalls[k] = frItemCount(fr, ids[k]);
                moneyStart = frMoney(fr);
                int a = 0;
                for (int i = 0; i < s.partyCount; i++) a += s.party[i].hp > 0, partyHp[i] = s.party[i].hp;
                totalAlive0 = a;
            }
            lastTurn = -1, lastLeadHp = -1, lastLeadSlot = -1, prevAlive = -1;
            if (verbose) printf("battle %d starts at %ld: %s Lv %d HP %d; lead %s HP %d/%d; balls U%d G%d P%d\n", battles, f, bt.mon[1].name, lv, bt.mon[1].maxHp, bt.mon[0].name, bt.mon[0].hp, bt.mon[0].maxHp,
                                frItemCount(fr, ids[0]), frItemCount(fr, ids[1]), frItemCount(fr, ids[2]));
        }
        if (inB && b.inBattle) {
            FRBattle bt;
            frBattle(fr, &bt);
            if (bt.turn != lastTurn) {
                if (lastTurn >= 0) turns++;
                lastTurn = bt.turn;
                if (verbose)
                    printf("  f=%ld turn %d: foe %d/%d st=%x; lead %s %d/%d; party alive %d; balls U%d G%d P%d; goal: %s\n", f - firstFrame, bt.turn, bt.mon[1].hp, bt.mon[1].maxHp, bt.mon[1].status,
                           bt.mon[0].name, bt.mon[0].hp, bt.mon[0].maxHp, ({ int a = 0; for (int i = 0; i < s.partyCount; i++) a += s.party[i].hp > 0; a; }), frItemCount(fr, ids[0]),
                           frItemCount(fr, ids[1]), frItemCount(fr, ids[2]), b.goal);
            }
            int slot = bt.partySlot, hp = bt.mon[0].hp;
            if (slot == lastLeadSlot && lastLeadHp >= 0 && hp < lastLeadHp) damageTaken += lastLeadHp - hp, hitsTaken++;
            lastLeadSlot = slot, lastLeadHp = hp;
            {
                int alive = 0, hpSum = 0;
                for (int i = 0; i < s.partyCount; i++) alive += s.party[i].hp > 0, hpSum += s.party[i].hp;
                if (prevAlive >= 0 && alive < prevAlive) faints += prevAlive - alive;
                prevAlive = alive;
                if (alive < minAlive) minAlive = alive;
                if (hpSum < minHpSum) minHpSum = hpSum;
            }
        }
        if (inB) {
            for (int k = 0; k < 4; k++) {
                int now = frItemCount(fr, ids[k]);
                if (now < held[k]) {
                    thrown[k] += held[k] - now;
                    FRBattle bt2;
                    frBattle(fr, &bt2);
                    uint32_t st = bt2.mon[1].status;
                    if (st & 0xFF) thrownCalm[k] += held[k] - now;
                    if (firstThrowTurn < 0) firstThrowTurn = turns;
                    {
                        int pct = bt2.mon[1].maxHp ? (bt2.mon[1].hp * 100 + bt2.mon[1].maxHp - 1) / bt2.mon[1].maxHp : 0;
                        if (firstHpPct < 0) firstHpPct = pct, snprintf(firstLead, sizeof firstLead, "%s", bt2.mon[0].name);
                        hpPctSum += (long)pct * (held[k] - now);
                    }
                    if (verbose) printf("  throw %s at f=%ld: foe %d/%d (%d%%) st=%x, lead %s %d/%d\n", KINDS[k], f - firstFrame, bt2.mon[1].hp, bt2.mon[1].maxHp,
                                        bt2.mon[1].maxHp ? bt2.mon[1].hp * 100 / bt2.mon[1].maxHp : 0, st, bt2.mon[0].name, bt2.mon[0].hp, bt2.mon[0].maxHp);
                }
                held[k] = now;
            }
            if (strncmp(b.goal, "Send out", 8) == 0 && strncmp(lastGoal, "Send out", 8) != 0) sends++;
        } else
            for (int k = 0; k < 4; k++) held[k] = frItemCount(fr, ids[k]); /* (a soft reset puts them back: not a throw) */
        if (b.stuck != stuckWas) stuckWas = b.stuck, printf("  STALL at f=%ld: %s\n", f - firstFrame, b.stuckWhy);
        if (verbose && strncmp(b.goal, lastGoal, 40) && (inB || firstFrame >= 0)) printf("  f=%ld goal: %s · %s\n", f - firstFrame, b.goal, b.why);
        if (strncmp(b.goal, "Soft reset: back", 16) == 0 && strstr(b.why, "went down") && strncmp(lastGoal, "Soft reset: back", 16) != 0) wipes++;
        snprintf(lastGoal, sizeof lastGoal, "%s", b.goal);
        if (inB && !strncmp(b.goal, "Soft reset", 10)) putBack = true; /* (the bot put it back: the game before the battle, balls and all) */
        if (inB && !b.inBattle && putBack) { /* put back by the bot mid-battle */
            putBack = false;
            inB = false, lastBattleEnd = f, reloads++;
            if (verbose) printf("  battle %d put back at %ld (reload %d)\n", battles, f - firstFrame, reloads);
            for (int k = 0; k < 4; k++) held[k] = frItemCount(fr, ids[k]);
        } else if (inB && !b.inBattle) { /* over: its outcome now (a soft reset's reload, a moment later, puts back an older one) */
            int outcome = frBattleOutcome(fr);
            inB = false, lastBattleEnd = f;
            if (verbose) printf("  battle %d over at %ld: outcome %d, thrown so far U%d G%d P%d\n", battles, f - firstFrame, outcome, thrown[0], thrown[1], thrown[2]);
            if (outcome == 7) caught = 1, snprintf(endWhy, sizeof endWhy, "CAUGHT");
            else if (outcome == 4) ran++, snprintf(endWhy, sizeof endWhy, "RAN");
            else kos++;
            if (caught || ran || battles >= maxTry) {
                if (!caught && !ran) snprintf(endWhy, sizeof endWhy, "MAXTRY");
                endFrame = f;
                break;
            }
        }
        if (!inB && lastBattleEnd && f - lastBattleEnd > (getenv("GONEWAIT") ? atol(getenv("GONEWAIT")) : 40000)) { /* (GONEWAIT=n: frames to wait for the next battle: the plan may have other jobs first) */
            snprintf(endWhy, sizeof endWhy, "GONE");
            endFrame = f;
            break;
        }
        if (b.blackedOut) { /* (the bot's own word: it puts a wipe against a one-off back before it counts as one) */
            black = true;
            snprintf(endWhy, sizeof endWhy, "BLACKOUT");
            endFrame = f;
            break;
        }
        if (firstFrame < 0 && f > (getenv("PREWAIT") ? atol(getenv("PREWAIT")) : 6000)) { /* (PREWAIT=n: frames to get to the battle: the Power Plant's Zapdos is a walk) */
            snprintf(endWhy, sizeof endWhy, "NOBATTLE");
            break;
        }
    }
    FRState s1;
    frState(fr, &s1);
    frBagCounts(fr, bagAfter);
    char used[600] = "";
    for (int i = 1; i < 400; i++) {
        bool ball = false;
        for (int k = 0; k < 4; k++) ball |= i == ids[k];
        if (ball || bagAfter[i] == bagBefore[i]) continue;
        char name[16];
        frItemName(fr, i, name);
        snprintf(used + strlen(used), sizeof used - strlen(used), "%s%s%+d", used[0] ? "," : "", name, (int)bagAfter[i] - (int)bagBefore[i]);
    }
    int up = 0, upHp = 0, upMax = 0;
    for (int i = 0; i < s1.partyCount; i++) up += s1.party[i].hp > 0, upHp += s1.party[i].hp, upMax += s1.party[i].maxHp;
    int net[4];
    for (int k = 0; k < 4; k++) net[k] = startBalls[k] - frItemCount(fr, ids[k]); /* (net of any soft reset's refund) */
    int tot = thrown[0] + thrown[1] + thrown[2] + thrown[3];
    int cost = net[0] * 1200 + net[1] * 600 + net[2] * 200;
    printf("RES seed=%u %s wipes=%d lead=%s firstHp=%d avgHp=%ld level=%d foeHp=%d thrown=%d U=%d G=%d P=%d M=%d net=%d/%d/%d cost=%d calmThrows=%d battles=%d kos=%d reloads=%d ran=%d turns=%d hits=%d dmg=%ld faints=%d sends=%d alive=%d->%d minAlive=%d minHp=%d hp=%d/%d used=[%s] frames=%ld moves=[%s] money=%d->%d goal=\"%s\"\n",
           seed, endWhy, wipes, firstLead, firstHpPct, tot ? hpPctSum / tot : -1L, level, foeMax, tot, thrown[0], thrown[1], thrown[2], thrown[3], net[0], net[1], net[2], cost, thrownCalm[0] + thrownCalm[1] + thrownCalm[2], battles, kos, reloads, ran, turns, hitsTaken, damageTaken,
           faints, sends, totalAlive0, up, minAlive, minHpSum, upHp, upMax, used, firstFrame >= 0 ? (endFrame ? endFrame : f) - firstFrame : 0L, foeMoves, moneyStart, frMoney(fr), b.goal);
    (void)black, (void)foeTurnsAwake, (void)firstThrowTurn;
    return 0;
}
