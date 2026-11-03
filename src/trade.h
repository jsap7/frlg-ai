// trade.h: link-cable trades between two games (link.h), driven from each game's own state, the way the bot plays: from
// both standing on a Pokémon Center's 2F, up to its Cable Club counter, through the Trade Center, and back out.
#pragma once
#include "fr.h"
#include <stddef.h>

typedef struct Trade Trade;
enum { TRADE_GOING, TRADE_DONE, TRADE_FAILED };

/* Plugs the cable into two games free to walk on a Pokémon Center's 2F (the leader is player 1) and sets them to trade
   the party slot each offers, `swaps` times over: 2 trades back, so each gets its own Pokémon back (evolved, if it was
   a trade evolution) and each Pokédex has the other's. From here till tradeClose, step them only with tradeRun. */
Trade *tradeOpen(FR *leader, FR *follower, int leaderSlot, int followerSlot, int swaps);
int tradeRun(Trade *t, int frames);              /* that many frames of both, linked; TRADE_GOING till it's over either way */
void tradeClose(Trade *t);                       /* unplugs: both carry on alone (after a failure, load the saves from before) */
const char *tradeStage(const Trade *t, int side); /* what a side's doing, for showing: "to the counter", "trading"... */
const char *tradeWhy(const Trade *t);            /* why it failed */
long tradeFrames(const Trade *t);                /* run so far, linked */
void tradeDescribe(const Trade *t, int side, char *out, size_t size); /* a side's screen, tasks and trade menu, for logs */

bool tradeFloor(FR *fr); /* free to walk on a Pokémon Center's 2F: where a trade can start */
