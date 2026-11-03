// trade.c: see trade.h. Each side is a little bot of its own, pressing what its screen calls for: to the counter, A at
// the attendant (TRADE CENTER, YES to saving; the leader confirms the linkup), into the room and its chair, the trade
// menu (the slot, TRADE, YES), A through the animation and any evolution, then CANCEL and out of the room, where the
// leader ends the link. The cable's in from the start; the overworld doesn't touch it.
#include "trade.h"
#include "link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WALK, TALK, CLUB, SEAT, MENU, TRADE, LEAVE, BACK, DONE };
static const char *STAGE[] = {"to the counter", "talking to the attendant", "the Cable Club", "to a seat", "choosing", "trading",
                              "leaving the room", "back out", "done"};
enum { LIMIT = 60 * 60 * 20 }; /* 20 game minutes: one goes about 2 */

typedef struct {
    FR *fr;
    int id, slot, phase, done, swaps; /* id: 0 the leader, 1 the follower; done: trades so far, of swaps */
    int retries;                      /* back to the counter after the attendant didn't link */
    uint32_t keys;                    /* the press in progress, as the bot does it: held for `hold` frames, then nothing for `rest` */
    int hold, rest;
} Side;

struct Trade {
    Link *link;
    Side sides[2];
    long frames;
    int state;
    char why[96];
};

/* frSym reads through the whole symbol file; these are asked for every frame, so each game's are kept (per thread: runs
   step their own games apart from trades). */
static uint32_t sym(FR *fr, const char *name) {
    static _Thread_local struct { FR *fr; const char *name; uint32_t address; } known[64];
    static _Thread_local int count;
    for (int i = 0; i < count; i++)
        if (known[i].fr == fr && known[i].name == name) return known[i].address;
    uint32_t address = frSym(fr, name);
    if (count < 64) known[count].fr = fr, known[count].name = name, known[count++].address = address;
    return address;
}

static uint32_t taskFunc(FR *fr, int i) { /* gTasks: 16 of 0x28 bytes, the function first, active at 4 */
    uint32_t t = sym(fr, "gTasks") + 0x28 * i;
    return frRead(fr, t + 4, 1) ? frRead(fr, t, 4) & ~1u : 0;
}
static int findTask(FR *fr, const char *name) {
    uint32_t f = sym(fr, name);
    for (int i = 0; f && i < 16; i++)
        if (taskFunc(fr, i) == f) return i;
    return -1;
}
static int taskData(FR *fr, int task, int i) { return (int16_t)frRead(fr, sym(fr, "gTasks") + 0x28 * task + 8 + 2 * i, 2); }
static uint32_t callback2(FR *fr) { return frRead(fr, sym(fr, "gMain") + 4, 4) & ~1u; }
static bool screen(FR *fr, const char *name) { return callback2(fr) == sym(fr, name); }
/* The player's object (gPlayerAvatar.objectEventId, at 5): which way it faces, the low half of 0x18 (2: up). */
static int facing(FR *fr) { return frRead(fr, sym(fr, "gObjectEvents") + 0x24 * frRead(fr, sym(fr, "gPlayerAvatar") + 5, 1) + 0x18, 1) & 15; }

static bool endsWith(const char *s, const char *suffix) {
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && !strcmp(s + n - k, suffix);
}

bool tradeFloor(FR *fr) {
    FRState s;
    frState(fr, &s);
    return s.overworld && !s.locked && endsWith(frMapLabel(fr, s.mapGroup, s.mapNum), "_PokemonCenter_2F");
}

static uint32_t press(Side *s, uint32_t keys, int hold, int rest) {
    s->keys = keys, s->hold = hold, s->rest = rest;
    return 0;
}

/* The way to (tx, ty) on the current map, a breadth-first search over its walls and whoever's standing about: the first
   step's direction (0 down, 1 up, 2 left, 3 right), -1 if there's none or it's here. */
static int firstStep(FR *fr, int tx, int ty) {
    static _Thread_local FRMap m;
    static _Thread_local int from[128 * 128], queue[128 * 128];
    FRState s;
    frState(fr, &s);
    if (!frMap(fr, &m) || (s.x == tx && s.y == ty)) return -1;
    static const int DX[4] = {0, 0, -1, 1}, DY[4] = {1, -1, 0, 0};
    int w = m.width, h = m.height, head = 0, tail = 0;
    for (int i = 0; i < w * h; i++) from[i] = -1;
    for (int i = 0; i < m.liveCount; i++)
        if (m.live[i].x >= 0 && m.live[i].y >= 0 && m.live[i].x < w && m.live[i].y < h) from[m.live[i].y * w + m.live[i].x] = -2;
    from[s.y * w + s.x] = 4;
    queue[tail++] = s.y * w + s.x;
    while (head < tail) {
        int at = queue[head++], x = at % w, y = at / w;
        if (x == tx && y == ty) {
            while (from[at] != 4) {
                int d = from[at], back = (y - DY[d]) * w + (x - DX[d]);
                if (from[back] == 4) return d;
                at = back, x = at % w, y = at / w;
            }
            return -1;
        }
        for (int d = 0; d < 4; d++) {
            int nx = x + DX[d], ny = y + DY[d], n = ny * w + nx;
            if (nx < 0 || ny < 0 || nx >= w || ny >= h || from[n] != -1 || m.wall[n]) continue;
            if (!frLevels(m.elevation[at], m.elevation[n]) || !frCanStep(m.behavior[at], m.behavior[n], d)) continue;
            from[n] = d;
            queue[tail++] = n;
        }
    }
    return -1;
}

static const uint32_t KEY[4] = {FR_DOWN, FR_UP, FR_LEFT, FR_RIGHT};

/* The trade menu (sTradeMenu): the cursor at 0x35 (0-5 yours, 6-11 theirs, 12 CANCEL), which spots are there at 0x38,
   and what it's waiting for at 0x6F (CB_MAIN_MENU...). The cursor moves to the first spot there in the direction's list
   (sCursorMoveDestinations, 13 x 4 x 6 in ROM); this finds the first press on the way to a spot. */
enum { CB_MAIN_MENU, CB_SELECTED_MON, CB_SHOW_MON_SUMMARY, CB_CONFIRM_TRADE_PROMPT, CB_CANCEL_TRADE_PROMPT, CB_READY_WAIT,
       CB_HANDLE_TRADE_CANCELED = 8 };
static int menuStep(FR *fr, uint32_t menu, int from, int to) {
    uint32_t table = sym(fr, "sCursorMoveDestinations");
    static const int ORDER[4] = {1, 0, 2, 3}; /* the table's: up, down, left, right */
    int first[13], queue[13], head = 0, tail = 0;
    for (int i = 0; i < 13; i++) first[i] = -1;
    first[from] = 4, queue[tail++] = from;
    while (head < tail) {
        int at = queue[head++];
        if (at == to) return at == from ? -1 : first[at];
        for (int k = 0; k < 4; k++) {
            int next = 0;
            for (int i = 0; i < 6; i++) {
                int spot = frRead(fr, table + (at * 4 + k) * 6 + i, 1);
                if (frRead(fr, menu + 0x38 + spot, 1)) { next = spot; break; }
            }
            if (first[next] != -1) continue;
            first[next] = at == from ? ORDER[k] : first[at];
            queue[tail++] = next;
        }
    }
    return -1;
}

/* The keys for the next frame. */
static uint32_t step(Side *s) {
    if (s->hold > 0) return s->hold--, s->keys;
    if (s->rest > 0) return s->rest--, 0;
    FR *fr = s->fr;
    FRState st;
    frState(fr, &st);
    const char *map = frMapLabel(fr, st.mapGroup, st.mapNum);
    bool inRoom = !strcmp(map, "TradeCenter"), free = st.overworld && !st.locked;
    switch (s->phase) {
    case WALK: { /* to the Direct Corner's counter: its attendant stands at (10, 2), across it */
        int d = free ? firstStep(fr, 10, 4) : -1;
        if (d >= 0) return press(s, KEY[d], 16, 0);
        if (free && st.x == 10 && st.y == 4) return facing(fr) == 2 ? (s->phase = TALK, 0) : press(s, FR_UP, 2, 10); /* face her */
        return press(s, FR_B, 4, 8); /* whatever's in the way (an arrival scene, the tutorial on a first visit) */
    }
    case TALK:
        s->phase = CLUB;
        return press(s, FR_A, 4, 12);
    case CLUB: /* her questions (TRADE CENTER, saving first: YES), the linkup (the leader confirms with A), in */
        if (inRoom && free) return s->phase = SEAT, 0;
        if (free) return s->retries++, s->phase = WALK, 0; /* she isn't talking: the A missed, or the link didn't happen */
        return press(s, FR_A, 4, 12);
    case SEAT: { /* the leader's chair is on the left of the table, the follower's on the right */
        if (screen(fr, "CB2_TradeMenu")) return s->phase = MENU, 0;
        int d = free ? firstStep(fr, s->id ? 7 : 4, 5) : -1;
        return d >= 0 ? press(s, KEY[d], 16, 0) : press(s, 0, 1, 0);
    }
    case MENU: {
        uint32_t menu = frRead(fr, sym(fr, "sTradeMenu"), 4);
        if (!screen(fr, "CB2_TradeMenu") || !menu) {
            if (s->done == s->swaps && inRoom) return s->phase = LEAVE, 0;
            if (s->done < s->swaps && !screen(fr, "CB2_StartCreateTradeMenu") && !screen(fr, "CB2_CreateTradeMenu")) return s->phase = TRADE, 0;
            return press(s, 0, 1, 0);
        }
        int cb = frRead(fr, menu + 0x6F, 1), cursor = frRead(fr, menu + 0x35, 1), want = s->done < s->swaps ? s->slot : 12;
        if (cb == CB_MAIN_MENU) {
            int d = menuStep(fr, menu, cursor, want);
            return d >= 0 ? press(s, KEY[d], 4, 8) : press(s, FR_A, 4, 12);
        }
        if (cb == CB_SELECTED_MON) { /* SUMMARY, TRADE: only for the one it means to trade (an A meant for a message can land
                                        on the menu as it comes back, picking whoever the cursor's on): else back out */
            int row, rows;
            frMenuCursor(fr, &row, &rows);
            if (cursor != want || want == 12) return press(s, FR_B, 4, 12);
            return press(s, row == 1 ? FR_A : FR_DOWN, 4, 12);
        }
        if (cb == CB_CANCEL_TRADE_PROMPT) return press(s, want == 12 ? FR_A : FR_B, 4, 12); /* "Cancel trading?" YES, if done */
        if (cb == CB_CONFIRM_TRADE_PROMPT) return press(s, FR_A, 4, 12); /* YES */
        if (cb == CB_HANDLE_TRADE_CANCELED) return press(s, FR_A, 4, 12);
        return press(s, 0, 1, 0);
    }
    case TRADE: { /* the animation, the evolution, saving: A for the messages (never B, which could stop an evolution) */
        if (screen(fr, "CB2_TradeMenu")) {
            s->done++;
            return s->phase = MENU, 0;
        }
        if (screen(fr, "CB2_FreeTradeAnim") || screen(fr, "CB2_StartCreateTradeMenu") || screen(fr, "CB2_CreateTradeMenu"))
            return press(s, 0, 1, 0); /* the menu's coming back: nothing to press, nothing to land on it */
        int evo = findTask(fr, "Task_TradeEvolutionScene");
        if (evo >= 0 && taskData(fr, evo, 0) == 20 /* T_EVOSTATE_REPLACE_MOVE */ && taskData(fr, evo, 6) == 4 /* HANDLE_YES_NO */)
            return press(s, taskData(fr, evo, 7) == 5 /* "Delete a move?" */ ? FR_B : FR_A, 4, 12); /* no, then stop learning it */
        return press(s, FR_A, 4, 12);
    }
    case LEAVE: /* the leader walks out the door (a south arrow), and both go: "Terminate the link?" YES */
        if (!inRoom) return s->phase = BACK, 0;
        if (screen(fr, "CB2_TradeMenu")) return s->phase = MENU, 0; /* (back in the menu after all: CANCEL first) */
        if (s->id == 0 && free) {
            int d = firstStep(fr, 5, 8);
            return press(s, d >= 0 ? KEY[d] : FR_DOWN, 16, 0);
        }
        return free ? press(s, 0, 1, 0) : press(s, FR_A, 4, 12);
    case BACK: /* the attendant on the way out: the TRAINER CARD message */
        if (free && !strstr(map, "TradeCenter") && frVar(fr, 0x406F /* VAR_CABLE_CLUB_STATE */) == 0) return s->phase = DONE, 0;
        return press(s, FR_A, 4, 12);
    }
    return 0;
}

Trade *tradeOpen(FR *leader, FR *follower, int leaderSlot, int followerSlot, int swaps) {
    Trade *t = calloc(1, sizeof *t);
    t->sides[0] = (Side){leader, 0, leaderSlot, WALK, 0, swaps};
    t->sides[1] = (Side){follower, 1, followerSlot, WALK, 0, swaps};
    t->link = linkOpen(leader, follower);
    return t;
}

int tradeRun(Trade *t, int frames) {
    Side *a = &t->sides[0], *b = &t->sides[1];
    for (int i = 0; i < frames && t->state == TRADE_GOING; i++) {
        if (a->phase == DONE && b->phase == DONE) t->state = TRADE_DONE;
        else if (a->retries > 3 || b->retries > 3) t->state = TRADE_FAILED, snprintf(t->why, sizeof t->why, "the attendant wouldn't link");
        else if (screen(a->fr, "CB2_LinkError") || screen(b->fr, "CB2_LinkError"))
            t->state = TRADE_FAILED, snprintf(t->why, sizeof t->why, "a link error (%s)", STAGE[a->phase]);
        else if (t->frames >= LIMIT) t->state = TRADE_FAILED, snprintf(t->why, sizeof t->why, "out of time: %s, %s", STAGE[a->phase], STAGE[b->phase]);
        else {
            uint32_t keys[2] = {step(a), step(b)};
            if (!linkRun(t->link, keys[0], keys[1], 1)) t->state = TRADE_FAILED, snprintf(t->why, sizeof t->why, "the link got stuck (%s)", STAGE[a->phase]);
            else t->frames++;
        }
    }
    return t->state;
}

void tradeClose(Trade *t) {
    if (!t) return;
    linkClose(t->link);
    free(t);
}

const char *tradeStage(const Trade *t, int side) { return STAGE[t->sides[side].phase]; }
const char *tradeWhy(const Trade *t) { return t->why; }
long tradeFrames(const Trade *t) { return t->frames; }

void tradeDescribe(const Trade *t, int side, char *out, size_t size) {
    const Side *s = &t->sides[side];
    FR *fr = s->fr;
    FRState st;
    frState(fr, &st);
    const char *cb2 = frSymName(fr, callback2(fr));
    int n = snprintf(out, size, "%s %s (%d,%d)%s%s %s |", STAGE[s->phase], frMapLabel(fr, st.mapGroup, st.mapNum), st.x, st.y,
                     st.overworld ? " field" : "", st.locked ? " locked" : "", cb2 ? cb2 : "?");
    for (int i = 0; i < 16 && n < (int)size; i++) {
        const char *task = frSymName(fr, taskFunc(fr, i));
        if (task && strcmp(task, "TaskDummy")) n += snprintf(out + n, size - n, " %s", task);
    }
    uint32_t menu = frRead(fr, sym(fr, "sTradeMenu"), 4);
    if (n < (int)size && screen(fr, "CB2_TradeMenu") && menu)
        snprintf(out + n, size - n, " | menu %d cursor %d", frRead(fr, menu + 0x6F, 1), frRead(fr, menu + 0x35, 1));
}
