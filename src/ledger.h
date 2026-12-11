// ledger.h: where a run's money goes. Every money drop is matched to what the bag gained for it (the item's Mart price times how many), and
// what's left over is booked by where it was paid (the Game Corner: coins; the Safari Zone's desk; the Day Care), then said in the log every ten
// game minutes it changes: "Run 3 spent ₽46800 in the last 12 game minutes (₽95688 left, 21:38): balls ₽46800; (since this run was picked up: ...)". The stats'
// own wallet can't say it: it reads ₽0 for a moment at the Hall of Fame save and in link trades (booking phantom spends of ₽25,000 to ₽155,000), a
// 50-ball stock is fifty single purchases ₽1,200 apart, and the game clock it keys by stops at 999:59:59. It's the run's own (fleet.c's Run), not in
// the Bot, the RunView or a StatsGame (which go over the wire or to disk); a restart begins it afresh, the log lines being what lasts.
#pragma once
#include "fr.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SPEND_BALLS, SPEND_HEALS, SPEND_REVIVES, SPEND_STONES, SPEND_COINS, SPEND_SAFARI, SPEND_DAYCARE, SPEND_OTHER, SPEND_KINDS };

typedef struct {
    int money, pending;        /* the last settled amount (-1: none read yet), and a new one seen, held 30 frames before it counts */
    long seenAt, loggedAt;     /* when the pending one was first seen, and the last line's frame */
    uint16_t bag[400];         /* the bag as last looked at */
    long gain[SPEND_KINDS];    /* what the bag has gained in ₽ at Mart prices, by kind, not yet matched to a payment */
    long gainAt, owed, owedAt; /* when it last gained, ₽ paid with nothing yet bought for it, since when */
    int owedKind;              /* ...and by where it was paid, for when nothing comes */
    long total[SPEND_KINDS], gained, logged[SPEND_KINDS]; /* this game's spend by kind, its money come in, and the spend already said */
} Ledger;

void ledgerReset(Ledger *l);          /* a game begins (or is picked up again): nothing booked */
void ledgerFrame(Ledger *l, FR *fr);  /* after every frame (it looks once in ten) */
/* The line to say, if there's one (something spent since the last, and ten game minutes since it, or `force`). */
bool ledgerLine(Ledger *l, FR *fr, int run, char *out, size_t size, bool force);
