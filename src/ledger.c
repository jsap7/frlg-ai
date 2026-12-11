// ledger.c: see ledger.h.
#include "ledger.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { WINDOW = 600 }; /* frames a payment and what it bought may be apart: the game hands over the item a moment before it takes the money, or after */

static const char *KINDS[SPEND_KINDS] = {"balls", "healing items", "Revives", "stones", "Game Corner coins", "Safari entries", "Day Care", "other"};

void ledgerReset(Ledger *l) {
    memset(l, 0, sizeof *l);
    l->money = -1;
}

static int kindOfItem(FR *fr, int item) {
    static const char *HEALING[] = {"POTION", "RESTORE", "FULL HEAL", "ANTIDOTE", "PARLYZ HEAL", "AWAKENING", "BURN HEAL", "ICE HEAL", "ELIXIR", "ETHER", "REPEL", "ESCAPE ROPE"};
    char name[16];
    frItemName(fr, item, name);
    if (strstr(name, "BALL")) return SPEND_BALLS;
    if (strstr(name, "REVIVE")) return SPEND_REVIVES;
    if (strstr(name, "STONE")) return SPEND_STONES;
    for (size_t k = 0; k < sizeof HEALING / sizeof *HEALING; k++)
        if (strstr(name, HEALING[k])) return SPEND_HEALS;
    return SPEND_OTHER;
}

/* A payment (owed) and what the bag gained (gain) meet, whichever came first. */
static void match(Ledger *l, long f) {
    for (int k = 0; k < SPEND_KINDS && l->owed > 0; k++) {
        long t = l->gain[k] < l->owed ? l->gain[k] : l->owed;
        l->total[k] += t, l->owed -= t, l->gain[k] -= t;
    }
    if (l->owed > 0 && f - l->owedAt > WINDOW) l->total[l->owedKind] += l->owed, l->owed = 0; /* nothing came for it: by where it was paid */
    if (f - l->gainAt > WINDOW) memset(l->gain, 0, sizeof l->gain);                             /* found, not bought */
}

void ledgerFrame(Ledger *l, FR *fr) {
    long f = frFrames(fr);
    if (f % 10) return;
    int m = frMoney(fr);
    if (m < 0 || m > 999999) return; /* (a frame as the save block moves reads nonsense) */
    if (l->money < 0) {
        if (m > 0) l->money = l->pending = m, l->loggedAt = f, frBagCounts(fr, l->bag);
        return;
    }
    if (f % 20 == 0) {
        uint16_t now[400];
        frBagCounts(fr, now);
        for (int i = 1; i < 400; i++) {
            if (now[i] > l->bag[i]) l->gain[kindOfItem(fr, i)] += (long)frItemPrice(fr, i) * (now[i] - l->bag[i]), l->gainAt = f;
            l->bag[i] = now[i];
        }
        match(l, f);
    }
    long bought = 0; /* (what the bag has gained, in ₽ at Mart prices, not yet matched) */
    for (int k = 0; k < SPEND_KINDS; k++) bought += l->gain[k];
    if (m == l->money || (m == 0 && bought < l->money)) { /* (0: a read mid-save or mid-trade, as the stats' wallet shows, is not a payment; unless the bag has just gained the
                                       whole of the wallet's worth: a payment that empties it, to exactly ₽0, was booked later as "other" and net of what came in) */
        l->pending = l->money;
        match(l, f);
        return;
    }
    if (m != l->pending) {
        l->pending = m, l->seenAt = f; /* (counts once it's held 30 frames) */
        return;
    }
    if (f - l->seenAt < 30) return;
    if (m < l->money) {
        FRState st;
        frState(fr, &st);
        const char *map = frMapLabel(fr, st.mapGroup, st.mapNum);
        l->owedKind = strstr(map, "GameCorner") ? SPEND_COINS : strstr(map, "SafariZone_Entrance") ? SPEND_SAFARI : strstr(map, "DayCare") ? SPEND_DAYCARE : SPEND_OTHER;
        l->owed += l->money - m, l->owedAt = f;
        match(l, f);
    } else l->gained += m - l->money;
    l->money = m;
}

bool ledgerLine(Ledger *l, FR *fr, int run, char *out, size_t size, bool force) {
    long f = frFrames(fr), any = 0;
    for (int k = 0; k < SPEND_KINDS; k++) any += l->total[k] - l->logged[k];
    if (!any || (!force && f - l->loggedAt < 10 * 3600 && f >= l->loggedAt)) return false;
    time_t t = time(NULL);
    struct tm tm;
    char at[16] = "";
    if (localtime_r(&t, &tm)) strftime(at, sizeof at, "%H:%M", &tm);
    int n = snprintf(out, size, "Run %d spent ₽%ld in the last %ld game minutes (₽%d left, %s):", run, any, f >= l->loggedAt ? (f - l->loggedAt) / 3600 : 0, l->money, at);
    for (int k = 0; k < SPEND_KINDS && n > 0 && n < (int)size; k++)
        if (l->total[k] > l->logged[k]) n += snprintf(out + n, size - n, " %s ₽%ld;", KINDS[k], l->total[k] - l->logged[k]);
    long all = 0;
    for (int k = 0; k < SPEND_KINDS; k++) all += l->total[k];
    if (n > 0 && n < (int)size) snprintf(out + n, size - n, " (since this run was picked up: ₽%ld spent, ₽%ld come in)", all, l->gained);
    memcpy(l->logged, l->total, sizeof l->logged), l->loggedAt = f;
    return true;
}
