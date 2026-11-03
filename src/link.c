// link.c: two cores on one cable. See link.h.
//
// mGBA's lockstep (src/gba/sio/lockstep.c) expects each core on a thread of its own, and a frontend that parks a
// core's thread while it waits for the other: the leader waits for the follower to catch up to a transfer, and the
// follower may only run as far as the leader has let it. The callbacks below are the Qt frontend's
// (MultiplayerController.cpp) with "park the thread" as "don't run that core until it's woken"; linkRun takes turns
// between the two, the one that's behind first.

// libmgba.a is a release build, and its lockstep structs are a different shape without NDEBUG.
#define NDEBUG
#include "link.h"
#include <mgba/core/core.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/sio/lockstep.h>
#include <stdlib.h>

struct Link {
    struct GBASIOLockstep lockstep; /* first: the callbacks get its mLockstep */
    struct GBASIOLockstepNode nodes[2];
    FR *games[2];
    struct {
        bool awake;        /* free to run: not waiting on the other */
        int32_t posted;    /* the follower's: cycles the leader has let it run and it hasn't yet */
        unsigned waitMask; /* the leader's: followers it's waiting for */
        int64_t cycles;    /* run since linking */
    } players[2];
};

static bool lockSignal(struct mLockstep *lockstep, unsigned mask) {
    Link *link = lockstep->context;
    link->players[0].waitMask &= ~mask;
    if (link->players[0].waitMask || link->players[0].awake) return false;
    return link->players[0].awake = true;
}

static bool lockWait(struct mLockstep *lockstep, unsigned mask) {
    Link *link = lockstep->context;
    link->players[0].waitMask |= mask;
    if (!link->players[0].awake) return false;
    link->players[0].awake = false;
    return true;
}

static void lockAddCycles(struct mLockstep *lockstep, int id, int32_t cycles) {
    Link *link = lockstep->context;
    if (cycles < 0) abort();
    if (id) {
        link->players[id].posted += cycles;
        return;
    }
    /* The leader lets the follower run up to where it is, unless the follower isn't using the cable at all. */
    if (link->nodes[1].d.p->mode > SIO_MULTI) return;
    link->players[1].posted += cycles;
    if (!link->players[1].awake) link->nodes[1].nextEvent += link->players[1].posted;
    link->players[1].awake = true;
}

static int32_t lockUseCycles(struct mLockstep *lockstep, int id, int32_t cycles) {
    Link *link = lockstep->context;
    link->players[id].posted -= cycles;
    if (link->players[id].posted <= 0) link->players[id].awake = false;
    return link->players[id].posted;
}

static int32_t lockUnusedCycles(struct mLockstep *lockstep, int id) {
    Link *link = lockstep->context;
    return link->players[id].posted;
}

static void lockUnload(struct mLockstep *lockstep, int id) {
    Link *link = lockstep->context;
    if (id) { /* the follower leaves the link mode: the leader stops waiting for it */
        link->players[id].posted = 0;
        lockSignal(lockstep, 1 << id);
        return;
    }
    link->players[1].posted += link->nodes[0].eventDiff;
    if (!link->players[1].awake) link->nodes[1].nextEvent += link->players[1].posted;
    link->players[1].awake = true;
}

Link *linkOpen(FR *leader, FR *follower) {
    Link *link = calloc(1, sizeof *link);
    mLockstepInit(&link->lockstep.d);
    GBASIOLockstepInit(&link->lockstep);
    link->lockstep.d.context = link;
    link->lockstep.d.signal = lockSignal;
    link->lockstep.d.wait = lockWait;
    link->lockstep.d.addCycles = lockAddCycles;
    link->lockstep.d.useCycles = lockUseCycles;
    link->lockstep.d.unusedCycles = lockUnusedCycles;
    link->lockstep.d.unload = lockUnload;
    link->games[0] = leader, link->games[1] = follower;
    for (int i = 0; i < 2; i++) {
        struct GBA *gba = frCore(link->games[i])->board;
        link->players[i].awake = true;
        GBASIOLockstepNodeCreate(&link->nodes[i]);
        GBASIOLockstepAttachNode(&link->lockstep, &link->nodes[i]);
        GBASIOSetDriver(&gba->sio, &link->nodes[i].d, SIO_MULTI);
        GBASIOSetDriver(&gba->sio, &link->nodes[i].d, SIO_NORMAL_32);
    }
    return link;
}

void linkClose(Link *link) {
    if (!link) return;
    for (int i = 1; i >= 0; i--) { /* the follower first, so the leader keeps its place as player 1 meanwhile */
        struct GBA *gba = frCore(link->games[i])->board;
        GBASIOSetDriver(&gba->sio, NULL, SIO_MULTI);
        GBASIOSetDriver(&gba->sio, NULL, SIO_NORMAL_32);
        GBASIOLockstepDetachNode(&link->lockstep, &link->nodes[i]);
    }
    free(link);
}

bool linkRun(Link *link, uint32_t leaderKeys, uint32_t followerKeys, int frames) {
    struct mCore *cores[2] = {frCore(link->games[0]), frCore(link->games[1])};
    cores[0]->setKeys(cores[0], leaderKeys);
    cores[1]->setKeys(cores[1], followerKeys);
    uint32_t until[2] = {cores[0]->frameCounter(cores[0]) + frames, cores[1]->frameCounter(cores[1]) + frames};
    for (;;) {
        bool need[2], awake[2] = {link->players[0].awake, link->players[1].awake};
        for (int i = 0; i < 2; i++) need[i] = (int32_t)(cores[i]->frameCounter(cores[i]) - until[i]) < 0;
        if (!need[0] && !need[1]) return frRan(link->games[0], frames), frRan(link->games[1], frames), true;
        /* Whichever is behind, so neither gets far ahead. One that's done its frames still runs while the other waits
           on it. */
        int i;
        if (awake[0] && awake[1]) i = need[0] && need[1] ? link->players[1].cycles < link->players[0].cycles : need[1];
        else if (awake[0] || awake[1]) i = awake[1];
        else return false; /* each waiting on the other: the lockstep's bookkeeping is broken */
        struct GBA *gba = cores[i]->board;
        int32_t before = mTimingCurrentTime(&gba->timing);
        cores[i]->runLoop(cores[i]);
        link->players[i].cycles += (int32_t)(mTimingCurrentTime(&gba->timing) - before);
    }
}
