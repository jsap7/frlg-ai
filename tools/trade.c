// trade leader.state follower.state slot slot leader-out.state follower-out.state: one link-cable trade between two
// saves (FireRed or LeafGreen, told apart by which ROM takes the save) standing on a Pokémon Center's 2F. Each walks to
// the Direct Corner, then the cable goes in and both go through the Cable Club: TRADE CENTER, the save, the linkup, a
// seat each, the party slot each offers, the trade (and any trade evolution), then out of the room and unplugged. Logs
// each game's screen as it changes, checks the result, and saves both.
//    trade show a.state ...: the party, its trainers and the Pokédex count, to compare
#include "link.h"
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

/* frSym reads through the whole symbol file; these are asked for every frame, so each game's are kept. */
static uint32_t sym(FR *fr, const char *name) {
    static struct { FR *fr; const char *name; uint32_t address; } known[128];
    static int count;
    for (int i = 0; i < count; i++)
        if (known[i].fr == fr && known[i].name == name) return known[i].address;
    uint32_t address = frSym(fr, name);
    if (count < 128) known[count].fr = fr, known[count].name = name, known[count++].address = address;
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

/* SaveBlock2: the player's name (7 letters and an end), then the trainer ID at 0xA. A Pokémon: its original trainer's ID
   at 4 and name at 0x14. */
static uint32_t trainerId(FR *fr) { return frRead(fr, frRead(fr, sym(fr, "gSaveBlock2Ptr"), 4) + 0xA, 4); }
static uint32_t monOT(FR *fr, int slot) { return frRead(fr, sym(fr, "gPlayerParty") + 100 * slot + 4, 4); }
/* The player's object (gPlayerAvatar.objectEventId, at 5): which way it faces, the low half of 0x18 (2: up). */
static int facing(FR *fr) { return frRead(fr, sym(fr, "gObjectEvents") + 0x24 * frRead(fr, sym(fr, "gPlayerAvatar") + 5, 1) + 0x18, 1) & 15; }

static void show(FR *fr, const char *label) {
    FRState s;
    frState(fr, &s);
    int owned = 0;
    for (int n = 1; n <= 151; n++) owned += frOwned(fr, n);
    printf("%s: %s, ID %05u, %d owned, %s (%d,%d)\n", label, s.player, trainerId(fr) & 0xFFFF, owned, frMapLabel(fr, s.mapGroup, s.mapNum), s.x, s.y);
    for (int i = 0; i < s.partyCount; i++)
        printf("  %d %-10s Lv %-3d OT %05u%s\n", i, s.party[i].species, s.party[i].level, monOT(fr, i) & 0xFFFF, monOT(fr, i) == trainerId(fr) ? "" : " (traded)");
}

enum { WALK, TALK, CLUB, SEAT, MENU, TRADE, LEAVE, BACK, DONE };
static const char *PHASE[] = {"walk", "talk", "club", "seat", "menu", "trade", "leave", "back", "done"};

typedef struct {
    FR *fr;
    int game, id, slot; /* id: 0 the leader, 1 the follower */
    int phase;
    bool traded;
    uint32_t keys;      /* the press in progress, as the bot does it: held for `hold` frames, then nothing for `rest` */
    int hold, rest;
    int species, evolved; /* the one offered, and what came back (after any evolution) */
    char seen[512];
} Side;

static uint32_t press(Side *s, uint32_t keys, int hold, int rest) {
    s->keys = keys, s->hold = hold, s->rest = rest;
    return 0;
}

/* The way to (tx, ty) on the current map, a breadth-first search over its walls and whoever's standing about: the first
   step's direction (0 down, 1 up, 2 left, 3 right), -1 if there's none or it's here. */
static int firstStep(FR *fr, int tx, int ty) {
    static FRMap m;
    FRState s;
    frState(fr, &s);
    if (!frMap(fr, &m) || (s.x == tx && s.y == ty)) return -1;
    static const int DX[4] = {0, 0, -1, 1}, DY[4] = {1, -1, 0, 0};
    static int from[128 * 128], queue[128 * 128];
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

static void describe(Side *s, char *out, size_t size) {
    FR *fr = s->fr;
    FRState st;
    frState(fr, &st);
    const char *cb2 = frSymName(fr, callback2(fr));
    int n = snprintf(out, size, "%s %s (%d,%d)%s%s %s |", PHASE[s->phase], frMapLabel(fr, st.mapGroup, st.mapNum), st.x, st.y,
                     st.overworld ? " field" : "", st.locked ? " locked" : "", cb2 ? cb2 : "?");
    for (int i = 0; i < 16 && n < (int)size; i++) {
        const char *t = frSymName(fr, taskFunc(fr, i));
        if (t && strcmp(t, "TaskDummy")) n += snprintf(out + n, size - n, " %s", t);
    }
    uint32_t menu = frRead(fr, sym(fr, "sTradeMenu"), 4);
    if (n < (int)size && screen(fr, "CB2_TradeMenu") && menu)
        n += snprintf(out + n, size - n, " | menu %d cursor %d", frRead(fr, menu + 0x6F, 1), frRead(fr, menu + 0x35, 1));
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
        if (free) return s->phase = WALK, 0; /* she isn't talking: the A missed, or the link didn't happen */
        return press(s, FR_A, 4, 12);
    case SEAT: { /* the leader's chair is on the left of the table, the follower's on the right */
        if (screen(fr, "CB2_TradeMenu")) return s->phase = MENU, 0;
        int d = free ? firstStep(fr, s->id ? 7 : 4, 5) : -1;
        return d >= 0 ? press(s, KEY[d], 16, 0) : press(s, 0, 1, 0);
    }
    case MENU: {
        uint32_t menu = frRead(fr, sym(fr, "sTradeMenu"), 4);
        if (!screen(fr, "CB2_TradeMenu") || !menu) {
            if (s->traded && inRoom) return s->phase = LEAVE, 0;
            if (!s->traded && !screen(fr, "CB2_StartCreateTradeMenu") && !screen(fr, "CB2_CreateTradeMenu")) return s->phase = TRADE, 0;
            return press(s, 0, 1, 0);
        }
        int cb = frRead(fr, menu + 0x6F, 1), cursor = frRead(fr, menu + 0x35, 1), want = s->traded ? 12 : s->slot;
        if (cb == CB_MAIN_MENU) {
            int d = menuStep(fr, menu, cursor, want);
            return d >= 0 ? press(s, KEY[d], 4, 8) : press(s, FR_A, 4, 12);
        }
        if (cb == CB_SELECTED_MON) { /* SUMMARY, TRADE */
            int row, rows;
            frMenuCursor(fr, &row, &rows);
            return press(s, row == 1 ? FR_A : FR_DOWN, 4, 12);
        }
        if (cb == CB_CONFIRM_TRADE_PROMPT || cb == CB_CANCEL_TRADE_PROMPT) return press(s, FR_A, 4, 12); /* YES */
        if (cb == CB_HANDLE_TRADE_CANCELED) return press(s, FR_A, 4, 12);
        return press(s, 0, 1, 0);
    }
    case TRADE: { /* the animation, the evolution, saving: A for the messages (never B, which could stop an evolution) */
        if (screen(fr, "CB2_TradeMenu")) {
            s->traded = true;
            return s->phase = MENU, 0;
        }
        int evo = findTask(fr, "Task_TradeEvolutionScene");
        if (evo >= 0 && taskData(fr, evo, 0) == 20 /* T_EVOSTATE_REPLACE_MOVE */ && taskData(fr, evo, 6) == 4 /* HANDLE_YES_NO */)
            return press(s, taskData(fr, evo, 7) == 5 /* "Delete a move?" */ ? FR_B : FR_A, 4, 12); /* no, then stop learning it */
        return press(s, FR_A, 4, 12);
    }
    case LEAVE: /* the leader walks out the door (a south arrow), and both go: "Terminate the link?" YES */
        if (!inRoom) return s->phase = BACK, 0;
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

static void watch(Side *s, long frame) {
    char now[512];
    describe(s, now, sizeof now);
    if (strcmp(now, s->seen)) printf("%6ld %s%d %s\n", frame, GAME[s->game], s->id + 1, now), strcpy(s->seen, now);
}

int main(int argc, char **argv) {
    if (argc > 1 && (!strcmp(argv[1], "show") || !strcmp(argv[1], "reload"))) {
        for (int i = 2; i < argc; i++) {
            int game;
            FR *fr = openSave(argv[i], &game);
            if (!fr) continue;
            if (argv[1][0] == 'r') { /* off and on, then CONTINUE: what the cartridge's own save holds */
                frReset(fr);
                for (int tap = 0; tap < 400 && !screen(fr, "CB2_Overworld"); tap++) frTap(fr, FR_A);
                frRun(fr, 0, 600);
            }
            show(fr, argv[i]), frClose(fr);
        }
        return 0;
    }
    if (argc < 7) {
        fprintf(stderr, "trade leader.state follower.state leader-slot follower-slot leader-out.state follower-out.state\n");
        return 1;
    }
    Side sides[2] = {{.id = 0, .slot = atoi(argv[3])}, {.id = 1, .slot = atoi(argv[4])}};
    for (int i = 0; i < 2; i++) {
        Side *s = &sides[i];
        if (!(s->fr = openSave(argv[1 + i], &s->game))) return fprintf(stderr, "%s: no game takes it\n", argv[1 + i]), 1;
        FRState st;
        frState(s->fr, &st);
        s->species = st.party[s->slot].speciesId;
        show(s->fr, GAME[s->game]);
    }
    /* Each walks over on its own; the cable goes in once both stand at the counter. */
    long frame = 0;
    for (int i = 0; i < 2; i++)
        for (Side *s = &sides[i]; s->phase == WALK && frame < 20000; frame++) frRun(s->fr, step(s), 1), watch(s, frame);
    Link *link = linkOpen(sides[0].fr, sides[1].fr);
    long start = frame;
    clock_t began = clock();
    for (; frame - start < 60 * 60 * 20 && (sides[0].phase != DONE || sides[1].phase != DONE); frame++) {
        uint32_t keys[2] = {step(&sides[0]), step(&sides[1])};
        if (!linkRun(link, keys[0], keys[1], 1)) {
            printf("the link got stuck\n");
            break;
        }
        watch(&sides[0], frame), watch(&sides[1], frame);
    }
    linkClose(link);
    for (int i = 0; i < 2; i++) frRun(sides[i].fr, 0, 60);

    bool ok = sides[0].phase == DONE && sides[1].phase == DONE;
    printf("\n%s after %ld frames, %ld of them linked (%.1f s)\n", ok ? "Traded" : "Didn't finish", frame, frame - start,
           (double)(clock() - began) / CLOCKS_PER_SEC);
    for (int i = 0; i < 2; i++) {
        Side *s = &sides[i], *o = &sides[1 - i];
        show(s->fr, GAME[s->game]);
        FRState st;
        frState(s->fr, &st);
        int got = st.party[s->slot].speciesId;
        char sent[13], came[13];
        frSpeciesName(s->fr, s->species, sent);
        frSpeciesName(s->fr, got, came);
        bool fromThem = monOT(s->fr, s->slot) == trainerId(o->fr), dex = frOwned(s->fr, frNational(s->fr, got));
        printf("  sent %s, got %s from %s %05u (%s), Pokédex: %s\n", sent, came, GAME[o->game], monOT(s->fr, s->slot) & 0xFFFF,
               fromThem ? "their trainer ID" : "NOT their ID", dex ? "owned" : "NOT owned");
        ok &= fromThem && dex && got != s->species;
    }
    for (int i = 0; i < 2; i++)
        if (!frSaveState(sides[i].fr, argv[5 + i])) ok = false;
    printf("%s\n", ok ? "OK" : "FAILED");
    return ok ? 0 : 1;
}
