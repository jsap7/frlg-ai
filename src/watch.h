// watch.h: ./fr watch, the window: every run of a fleet at a glance, and any one of them up close.
#pragma once
#include "fr.h"

/* Runs until the window closes. roms: the FireRed and LeafGreen ROM files (LeafGreen's may be NULL), for the runs and
   for the window's own lookups (names, icons, encounter tables). from: where each run's first game starts (NULL: its
   game's bedroom). remote: a Mac running ./fr serve to watch instead of playing here (its socket at `socket`, relative
   to its home folder). */
int frWatch(const char *roms[2], int runs, const char *from, const char *lessons, const char *remote, const char *socket);
