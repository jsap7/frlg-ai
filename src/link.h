// link.h: two games joined by a link cable, as mGBA's lockstep emulates one (GBASIOLockstep), stepped together on
// one thread. No sockets and no frontend: the same inputs from the same two saves give the same result every time.
#pragma once
#include "fr.h"

typedef struct Link Link;

/* Plugs the cable into both. The first is player 1, the link's leader (the master in a multiplayer link). Load their
   saves first: loading a state into a linked game isn't supported. While linked, step them only with linkRun. */
Link *linkOpen(FR *leader, FR *follower);
void linkClose(Link *link); /* unplugs it; both games carry on alone */

/* Holds each game's keys while both run that many frames, in step. False if the two got stuck waiting on each other
   (a bug, not something a game can do). */
bool linkRun(Link *link, uint32_t leaderKeys, uint32_t followerKeys, int frames);
