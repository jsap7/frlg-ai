// fr.c: Pokémon FireRed in a headless mGBA core. See fr.h.
//
// Memory layouts below are from the pret/pokefirered decomp (include/global.h, include/pokemon.h);
// addresses come from its symbol file, so nothing here hard-codes where the game keeps things.
#include "fr.h"
#include <mgba/core/core.h>
#include <mgba/core/log.h>
#include <mgba/core/serialize.h>
#include <mgba/gba/core.h>
#include <mgba-util/vfs.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 240, HEIGHT = 160, MON_SIZE = 100, NAME_SIZE = 11 };

typedef struct {
    uint32_t address, size;
    char name[64];
} Symbol;

struct FR {
    struct mCore *core;
    uint8_t *encounters[43][256]; /* frEncounterType's, per map, read from the ROM once (it never changes) */
    int encounterW[43][256], encounterH[43][256];
    color_t *video;
    Symbol *symbols;
    int symbolCount;
    long frames;
    uint32_t saveBlock1, saveBlock2, main, party, partyCount, overworld, speciesNames;
    uint32_t vmap, mapHeader, objectEvents, playerAvatar, lockControls, battle, mapNames;
    uint32_t battleMons, controllerFuncs, chooseAction[4], chooseMove[4], chooseTarget, actionCursor, moveCursor, outcome, battleType, moveData, moveNames;
    int typeTable[18][18]; /* move type x defending type, effectiveness x 10 */
    uint32_t surfTable;    /* per behavior, bit 0: surfable */
    int counter;           /* the counter behavior */
    int *byAddress;        /* symbol indices sorted by address, for frSymName */
    uint32_t mapGroups, bagPockets, items, bagMenu, bagCallback, buyCallback, nationalTable, wildHeaders, saveBlock2Key;
    uint32_t tasks, shopData, shopTasks[3]; /* the shop's menu, list and quantity box */
    uint32_t sellTasks[4], itemId;            /* selling, in the bag: the list, how many, YES / NO, sold; gSpecialVar_ItemId */
    uint32_t tmCallback, tmTasks[4];          /* selling TMs, in the TM Case (CB2_Idle is its callback): the list, how many, YES / NO, sold */
    uint32_t iconTable, iconPaletteIndices, iconPalettes;
    uint32_t partyMenuCallback, partyMenuInit, partyMenu, evolutionCallback, scriptInstr, whiteoutCallback, namingCallback;
    uint32_t enemyParty, trainers, trainerClassNames, opponent, rng;
    uint32_t speciesInfo, learnsets, evolutions, experience, storage, startCursor, startCount, startOrder, menu, partyInternal;
    uint32_t boxArea, boxSlot, forgetCursor, menuTasks[17], optionMenu, listMenuTask, tmhm, moveToLearn, battleStruct, battlerParty, disableStructs;
    uint32_t battleResults, attacker, failedToRun; /* the stats recorder's */
    int pc; /* the PC's behavior */
    int learnMoveOp, stopLearningOp, yesNoOp; /* the battle script commands that ask about a new move, and YES / NO ("Will you
                                                 change POKéMON?") */
    char typeNames[18][7];
};

static void quiet(struct mLogger *logger, int category, enum mLogLevel level, const char *format, va_list args) {}
static struct mLogger silent = {.log = quiet};

static bool loadSymbols(FR *fr, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[256], type[8], name[128];
    unsigned address, size;
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%x %7s %x %127s", &address, type, &size, name) != 4) continue;
        if (fr->symbolCount == cap) fr->symbols = realloc(fr->symbols, (cap = cap ? cap * 2 : 4096) * sizeof *fr->symbols);
        fr->symbols[fr->symbolCount].address = address;
        fr->symbols[fr->symbolCount].size = size;
        snprintf(fr->symbols[fr->symbolCount++].name, sizeof fr->symbols->name, "%s", name);
    }
    fclose(f);
    return fr->symbolCount > 0;
}

uint32_t frSym(FR *fr, const char *name) {
    for (int i = 0; i < fr->symbolCount; i++)
        if (!strcmp(fr->symbols[i].name, name)) return fr->symbols[i].address;
    return 0;
}

static FR *sorting;
static int byAddress(const void *a, const void *b) {
    uint32_t x = sorting->symbols[*(const int *)a].address, y = sorting->symbols[*(const int *)b].address;
    return x < y ? -1 : x > y;
}

const char *frSymName(FR *fr, uint32_t address) {
    int lo = 0, hi = fr->symbolCount - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t a = fr->symbols[fr->byAddress[mid]].address;
        if (a == address) return fr->symbols[fr->byAddress[mid]].name;
        if (a < address) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

/* The first "cmp rN, #imm" in a short THUMB function: how MetatileBehavior_Is... functions name their code. */
static int compareConstant(FR *fr, const char *function) {
    uint32_t f = frSym(fr, function);
    for (int i = 0; f && i < 12; i++) {
        uint16_t op = frRead(fr, f + 2 * i, 2);
        if ((op & 0xF800) == 0x2800) return op & 0xFF;
    }
    return -1;
}

/* A static that shares its name with others, told apart by its size. */
static uint32_t symSized(FR *fr, const char *name, uint32_t size) {
    for (int i = 0; i < fr->symbolCount; i++)
        if (fr->symbols[i].size == size && !strcmp(fr->symbols[i].name, name)) return fr->symbols[i].address;
    return 0;
}

/* Static functions can share a name across files; this collects up to max of them. */
static void symAll(FR *fr, const char *name, uint32_t *out, int max) {
    for (int i = 0, n = 0; i < fr->symbolCount && n < max; i++)
        if (!strcmp(fr->symbols[i].name, name)) out[n++] = fr->symbols[i].address;
}

void frClose(FR *fr) {
    if (!fr) return;
    if (fr->core) {
        mCoreConfigDeinit(&fr->core->config);
        fr->core->deinit(fr->core);
    }
    free(fr->video);
    for (int g = 0; g < 43; g++)
        for (int n = 0; n < 256; n++) free(fr->encounters[g][n]);
    free(fr->symbols);
    free(fr->byAddress);
    free(fr);
}

/* The game's own text encoding: letters, digits and the punctuation names use (é as UTF-8, for POKé BALL);
   0xFF ends a string. out needs room for max + 2 characters. */
static void decode(FR *fr, uint32_t a, int max, char *out) {
    int n = 0;
    for (int i = 0; i < max; i++) {
        uint8_t c = frRead(fr, a + i, 1);
        if (c == 0xFF) break;
        if (c == 0x1B) {
            out[n++] = (char)0xC3, out[n++] = (char)0xA9;
            continue;
        }
        if (c == 0xB5 || c == 0xB6) { /* ♂ and ♀ */
            out[n++] = (char)0xE2, out[n++] = (char)0x99, out[n++] = (char)(c == 0xB5 ? 0x82 : 0x80);
            continue;
        }
        out[n++] = c >= 0xBB && c <= 0xD4 ? 'A' + c - 0xBB : c >= 0xD5 && c <= 0xEE ? 'a' + c - 0xD5 : c >= 0xA1 && c <= 0xAA ? '0' + c - 0xA1
                 : c == 0x00 ? ' ' : c == 0xAB ? '!' : c == 0xAC ? '?' : c == 0xAD ? '.' : c == 0xAE ? '-' : c == 0xB4 ? '\'' : c == 0xB8 ? ',' : '?';
    }
    out[n] = 0;
}

FR *frOpen(const char *rom, const char *symbols) {
    FR *fr = calloc(1, sizeof *fr);
    mLogSetDefaultLogger(&silent);
    struct mCore *core = loadSymbols(fr, symbols) ? GBACoreCreate() : NULL;
    if (!core || !core->init(core)) {
        free(core);
        frClose(fr);
        return NULL;
    }
    fr->core = core;
    mCoreInitConfig(fr->core, NULL);
    unsigned w, h;
    fr->core->desiredVideoDimensions(fr->core, &w, &h);
    fr->video = calloc(w * h, BYTES_PER_PIXEL);
    fr->core->setVideoBuffer(fr->core, fr->video, w);
    fr->saveBlock1 = frSym(fr, "gSaveBlock1Ptr");
    fr->saveBlock2 = frSym(fr, "gSaveBlock2Ptr");
    fr->main = frSym(fr, "gMain");
    fr->party = frSym(fr, "gPlayerParty");
    fr->partyCount = frSym(fr, "gPlayerPartyCount");
    fr->overworld = frSym(fr, "CB2_Overworld");
    fr->speciesNames = frSym(fr, "gSpeciesNames");
    fr->vmap = frSym(fr, "VMap");
    fr->mapHeader = frSym(fr, "gMapHeader");
    fr->objectEvents = frSym(fr, "gObjectEvents");
    fr->playerAvatar = frSym(fr, "gPlayerAvatar");
    fr->lockControls = frSym(fr, "sLockFieldControls");
    fr->battle = frSym(fr, "BattleMainCB2");
    fr->mapNames = frSym(fr, "sMapNames");
    fr->battleMons = frSym(fr, "gBattleMons");
    fr->controllerFuncs = frSym(fr, "gBattlerControllerFuncs");
    /* Each battle controller has its own: the player's, and others such as the one Oak's tutorial battles use. */
    symAll(fr, "HandleInputChooseAction", fr->chooseAction, 4);
    symAll(fr, "HandleInputChooseMove", fr->chooseMove, 3);
    fr->chooseMove[3] = frSym(fr, "OakOldManHandleInputChooseMove");
    fr->chooseTarget = frSym(fr, "HandleInputChooseTarget");
    fr->actionCursor = frSym(fr, "gActionSelectionCursor");
    fr->moveCursor = frSym(fr, "gMoveSelectionCursor");
    fr->outcome = frSym(fr, "gBattleOutcome");
    fr->battleType = frSym(fr, "gBattleTypeFlags");
    fr->moveData = frSym(fr, "gBattleMoves");
    fr->moveNames = frSym(fr, "gMoveNames");
    if (!mCoreLoadFile(fr->core, rom) || !fr->saveBlock1 || !fr->saveBlock2 || !fr->main || !fr->party || !fr->overworld || !fr->speciesNames) {
        frClose(fr);
        return NULL;
    }
    fr->core->reset(fr->core);
    /* Type matchups: (move type, defending type, x10) triples ending at 0xFF; 0xFE marks where Foresight's ghost
       exceptions start. Anything unlisted is x1. Type names are 7 bytes each. */
    for (int a = 0; a < 18; a++)
        for (int d = 0; d < 18; d++) fr->typeTable[a][d] = 10;
    for (uint32_t e = frSym(fr, "gTypeEffectiveness"); e && frRead(fr, e, 1) != 0xFF; e += 3) {
        int a = frRead(fr, e, 1), d = frRead(fr, e + 1, 1);
        if (a < 18 && d < 18) fr->typeTable[a][d] = frRead(fr, e + 2, 1);
    }
    /* MetatileBehavior_IsSurfable looks the behavior up in a table and tests bit 0; the table's address is the
       constant its "ldr r1, [pc, #n]" loads. */
    uint32_t surf = frSym(fr, "MetatileBehavior_IsSurfable");
    for (int i = 0; surf && i < 8; i++) {
        uint16_t op = frRead(fr, surf + 2 * i, 2);
        if ((op & 0xFF00) == 0x4900) {
            fr->surfTable = frRead(fr, ((surf + 2 * i + 4) & ~3u) + 4 * (op & 0xFF), 4);
            break;
        }
    }
    fr->counter = compareConstant(fr, "MetatileBehavior_IsCounter");
    fr->mapGroups = frSym(fr, "gMapGroups");
    fr->bagPockets = frSym(fr, "gBagPockets");
    fr->items = frSym(fr, "gItems");
    fr->bagMenu = frSym(fr, "gBagMenuState");
    fr->bagCallback = frSym(fr, "CB2_BagMenuRun");
    fr->buyCallback = frSym(fr, "CB2_BuyMenu");
    fr->tasks = frSym(fr, "gTasks");
    fr->partyMenuCallback = frSym(fr, "CB2_UpdatePartyMenu");
    fr->namingCallback = frSym(fr, "CB2_NamingScreen");
    fr->partyMenuInit = frSym(fr, "CB2_InitPartyMenu");
    fr->partyMenu = frSym(fr, "gPartyMenu");
    fr->evolutionCallback = frSym(fr, "CB2_EvolutionSceneUpdate");
    fr->whiteoutCallback = frSym(fr, "CB2_WhiteOut");
    fr->enemyParty = frSym(fr, "gEnemyParty");
    fr->trainers = frSym(fr, "gTrainers");
    fr->trainerClassNames = frSym(fr, "gTrainerClassNames");
    fr->opponent = frSym(fr, "gTrainerBattleOpponent_A");
    fr->rng = frSym(fr, "gRngValue");
    fr->scriptInstr = frSym(fr, "gBattlescriptCurrInstr");
    fr->learnMoveOp = fr->stopLearningOp = fr->yesNoOp = -1;
    uint32_t commands = frSym(fr, "gBattleScriptingCommandsTable"), learn = frSym(fr, "Cmd_yesnoboxlearnmove"), stop = frSym(fr, "Cmd_yesnoboxstoplearningmove"),
             yesNo = frSym(fr, "Cmd_yesnobox");
    for (int i = 0; commands && i < 0xF8; i++) { /* each command is its function's index in the table */
        uint32_t f = frRead(fr, commands + 4 * i, 4) & ~1u;
        if (f == learn) fr->learnMoveOp = i;
        if (f == stop) fr->stopLearningOp = i;
        if (f == yesNo) fr->yesNoOp = i;
    }
    fr->iconTable = frSym(fr, "gMonIconTable");
    fr->iconPaletteIndices = frSym(fr, "gMonIconPaletteIndices");
    fr->iconPalettes = frSym(fr, "gMonIconPalettes");
    fr->shopData = frSym(fr, "sShopData");
    fr->shopTasks[0] = frSym(fr, "Task_ShopMenu");
    fr->shopTasks[1] = frSym(fr, "Task_BuyMenu");
    fr->shopTasks[2] = frSym(fr, "Task_BuyHowManyDialogueHandleInput");
    fr->sellTasks[0] = frSym(fr, "Task_BagMenu_HandleInput");
    fr->sellTasks[1] = frSym(fr, "Task_SelectQuantityToSell");
    fr->sellTasks[2] = frSym(fr, "Task_CallYesOrNoCallback");
    fr->sellTasks[3] = frSym(fr, "Task_WaitPressAB_AfterSell");
    fr->tmCallback = frSym(fr, "CB2_Idle");
    fr->tmTasks[0] = frSym(fr, "Task_HandleListInput");
    fr->tmTasks[1] = frSym(fr, "Task_QuantitySelect_HandleInput");
    fr->tmTasks[2] = fr->sellTasks[2]; /* (the same YES / NO task as the bag's) */
    fr->tmTasks[3] = frSym(fr, "Task_AfterSale_ReturnToList");
    fr->itemId = frSym(fr, "gSpecialVar_ItemId");
    fr->nationalTable = frSym(fr, "sSpeciesToNationalPokedexNum");
    fr->wildHeaders = frSym(fr, "gWildMonHeaders");
    fr->speciesInfo = frSym(fr, "gSpeciesInfo");
    fr->learnsets = frSym(fr, "gLevelUpLearnsets");
    fr->evolutions = frSym(fr, "gEvolutionTable");
    fr->experience = frSym(fr, "gExperienceTables");
    fr->storage = frSym(fr, "gPokemonStoragePtr");
    fr->startCursor = frSym(fr, "sStartMenuCursorPos");
    fr->startCount = frSym(fr, "sNumStartMenuItems");
    fr->startOrder = frSym(fr, "sStartMenuOrder");
    fr->menu = symSized(fr, "sMenu", 12); /* menu.c's; another file has a 4-byte one */
    fr->partyInternal = frSym(fr, "sPartyMenuInternal");
    fr->boxArea = frSym(fr, "sCursorArea");
    fr->boxSlot = frSym(fr, "sCursorPosition");
    fr->forgetCursor = frSym(fr, "sMoveSelectionCursorPos");
    fr->moveToLearn = frSym(fr, "gMoveToLearn");
    fr->battleStruct = frSym(fr, "gBattleStruct");
    fr->battlerParty = frSym(fr, "gBattlerPartyIndexes");
    fr->disableStructs = frSym(fr, "gDisableStructs");
    fr->battleResults = frSym(fr, "gBattleResults");
    fr->attacker = frSym(fr, "gBattlerAttacker");
    fr->failedToRun = frSym(fr, "BattleScript_PrintFailedToRunString");
    static const char *menuTasks[17] = {NULL, "Task_StartMenuHandleInput", "Task_HandleChooseMonInput", "Task_HandleSelectionMenuInput",
                                        "Task_MultichoiceMenu_HandleInput", "Task_PCMainMenu", "Task_PokeStorageMain", "Task_OnSelectedMon",
                                        "Task_DepositMenu", "Task_OnBPressed", "Task_InputHandler_SelectOrForgetMove", "Task_BagMenu_HandleInput",
                                        "Task_FieldItemContextMenuHandleInput", "Task_HandleListInput", "Task_ContextMenu_HandleInput",
                                        "Task_ReplaceMoveYesNo", "Task_OptionMenu"};
    for (int i = 1; i < 17; i++) fr->menuTasks[i] = frSym(fr, menuTasks[i]);
    fr->optionMenu = frSym(fr, "sOptionMenuPtr");
    fr->listMenuTask = frSym(fr, "ListMenuDummyTask");
    fr->tmhm = frSym(fr, "sTMHMLearnsets");
    fr->pc = compareConstant(fr, "MetatileBehavior_IsPC");
    fr->byAddress = malloc(fr->symbolCount * sizeof *fr->byAddress);
    for (int i = 0; i < fr->symbolCount; i++) fr->byAddress[i] = i;
    sorting = fr;
    qsort(fr->byAddress, fr->symbolCount, sizeof *fr->byAddress, byAddress);
    uint32_t typeNames = frSym(fr, "gTypeNames");
    for (int t = 0; t < 18 && typeNames; t++) decode(fr, typeNames + 7 * t, 6, fr->typeNames[t]);
    return fr;
}

uint32_t frRead(FR *fr, uint32_t a, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) v |= fr->core->busRead8(fr->core, a + i) << 8 * i; /* bytewise: fields can be unaligned */
    return v;
}

void frWrite(FR *fr, uint32_t a, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; i++) fr->core->busWrite8(fr->core, a + i, value >> 8 * i & 255);
}

void frReset(FR *fr) {
    fr->core->reset(fr->core);
    fr->frames = 0;
}

const uint32_t *frPixels(FR *fr) { return (const uint32_t *)fr->video; }

void frRun(FR *fr, uint32_t keys, int frames) {
    fr->core->setKeys(fr->core, keys);
    for (int i = 0; i < frames; i++) fr->core->runFrame(fr->core);
    fr->frames += frames;
}

void frTap(FR *fr, uint32_t keys) {
    frRun(fr, keys, 4);
    frRun(fr, 0, 8);
}

long frFrames(FR *fr) { return fr->frames; }

struct mCore *frCore(FR *fr) { return fr->core; }
void frRan(FR *fr, int frames) { fr->frames += frames; }


/* A Pokémon's data sits in four 12-byte substructures (G growth: species, then EXP at 4; A attacks: moves; E EVs; M
   misc), encrypted (XOR with personality ^ trainer ID) and shuffled into one of 24 orders picked by personality % 24.
   This reads one decrypted word of one. */
static uint32_t substruct(FR *fr, uint32_t mon, char which, int offset) {
    static const char *orders[24] = {"GAEM", "GAME", "GEAM", "GEMA", "GMAE", "GMEA", "AGEM", "AGME", "AEGM", "AEMG", "AMGE", "AMEG",
                                     "EGAM", "EGMA", "EAGM", "EAMG", "EMGA", "EMAG", "MGAE", "MGEA", "MAGE", "MAEG", "MEGA", "MEAG"};
    uint32_t personality = frRead(fr, mon, 4), key = personality ^ frRead(fr, mon + 4, 4);
    const char *order = orders[personality % 24];
    int at = (int)(strchr(order, which) - order);
    return frRead(fr, mon + 32 + at * 12 + offset, 4) ^ key;
}

static int speciesOf(FR *fr, uint32_t mon) { return substruct(fr, mon, 'G', 0) & 0xFFFF; }

static void movesOf(FR *fr, uint32_t mon, int moves[4]) {
    for (int i = 0; i < 4; i += 2) {
        uint32_t two = substruct(fr, mon, 'A', 2 * i);
        moves[i] = two & 0xFFFF, moves[i + 1] = two >> 16;
    }
}

static bool inRAM(uint32_t a) { return a >= 0x02000000 && a < 0x02040000; }

static void readMon(FR *fr, uint32_t mon, FRMon *m) { /* a 100-byte party Pokémon: name at 8, level, HP and max HP at 84 on */
    memset(m, 0, sizeof *m);
    decode(fr, mon + 8, 10, m->nickname);
    m->speciesId = speciesOf(fr, mon);
    if (m->speciesId > 0 && m->speciesId < 440) decode(fr, fr->speciesNames + m->speciesId * NAME_SIZE, NAME_SIZE - 1, m->species);
    m->level = frRead(fr, mon + 84, 1);
    m->hp = frRead(fr, mon + 86, 2);
    m->maxHp = frRead(fr, mon + 88, 2);
    if (m->speciesId) movesOf(fr, mon, m->moves);
    uint32_t pp = m->speciesId ? substruct(fr, mon, 'A', 8) : 0;
    for (int k = 0; k < 4; k++) m->pp[k] = pp >> 8 * k & 255;
    m->status = frRead(fr, mon + 80, 4);
    int *stats[5] = {&m->attack, &m->defense, &m->speed, &m->spAttack, &m->spDefense};
    for (int i = 0; i < 5; i++) *stats[i] = frRead(fr, mon + 90 + 2 * i, 2);
    FRSpecies sp; /* which of its species' two: bit 31 of the IVs (M's second word) */
    if (m->speciesId && frSpeciesInfo(fr, m->speciesId, &sp)) m->ability = sp.abilities[substruct(fr, mon, 'M', 4) >> 31 && sp.abilities[1] ? 1 : 0];
}

void frState(FR *fr, FRState *s) {
    memset(s, 0, sizeof *s);
    uint32_t callback2 = frRead(fr, fr->main + 4, 4) & ~1u; /* gMain.callback2: which screen the game is on */
    s->overworld = callback2 == fr->overworld;
    s->battle = callback2 == fr->battle;
    s->bag = callback2 == fr->bagCallback;
    s->partyMenu = callback2 == fr->partyMenuCallback;
    s->naming = fr->namingCallback && callback2 == fr->namingCallback;
    s->surfing = frRead(fr, fr->playerAvatar, 1) & 8;
    s->forced = frRead(fr, fr->playerAvatar, 1) & 0x40;
    s->evolving = callback2 == fr->evolutionCallback;
    s->whiteout = callback2 == fr->whiteoutCallback;
    s->locked = frRead(fr, fr->lockControls, 1) != 0;
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4), sb2 = frRead(fr, fr->saveBlock2, 4);
    if (inRAM(sb1)) {
        s->x = (int16_t)frRead(fr, sb1, 2); /* SaveBlock1.pos, then .location's map group and number */
        s->y = (int16_t)frRead(fr, sb1 + 2, 2);
        s->mapGroup = (int8_t)frRead(fr, sb1 + 4, 1);
        s->mapNum = (int8_t)frRead(fr, sb1 + 5, 1);
        for (int i = 0; i < 8; i++) { /* FLAG_BADGE01_GET (0x820) onward, in SaveBlock1.flags at 0xEE0 */
            int flag = 0x820 + i;
            if (frRead(fr, sb1 + 0xEE0 + flag / 8, 1) >> (flag % 8) & 1) s->badges |= 1 << i;
        }
    }
    if (inRAM(sb2)) {
        decode(fr, sb2, 7, s->player); /* SaveBlock2.playerName, then playTime at 0xE */
        s->hours = frRead(fr, sb2 + 0xE, 2);
        s->minutes = frRead(fr, sb2 + 0x10, 1);
        s->seconds = frRead(fr, sb2 + 0x11, 1);
    }
    s->partyCount = frRead(fr, fr->partyCount, 1);
    if (s->partyCount > 6) s->partyCount = 0;
    for (int i = 0; i < s->partyCount; i++) readMon(fr, fr->party + i * MON_SIZE, &s->party[i]);
}

static bool inROM(uint32_t a) { return a >= 0x08000000 && a < 0x0A000000; }
bool frSurfable(FR *fr, int behavior);

int frVar(FR *fr, int var);

/* A map from its MapHeader (layout at 0x0, events at 0x4, map section at 0x14) and its grid of tiles, one u16 each,
   `stride` tiles wide and starting `margin` tiles in: bits 10-11 are collision. */
static bool readMap(FR *fr, FRMap *m, uint32_t header, uint32_t grid, int stride, int margin) {
    uint32_t layout = frRead(fr, header, 4), events = frRead(fr, header + 4, 4);
    if (!inROM(layout) || !inROM(events)) return false;
    m->width = frRead(fr, layout, 4);
    m->height = frRead(fr, layout + 4, 4);
    if (m->width <= 0 || m->height <= 0 || m->width * m->height > 128 * 128) return false; /* Cycling Road's 24 x 160 fits */
    int section = frRead(fr, header + 0x14, 1) - 0x58; /* Kanto's names start at MAPSEC_PALLET_TOWN */
    if (fr->mapNames && section >= 0 && section < 109) decode(fr, frRead(fr, fr->mapNames + 4 * section, 4), 20, m->name);

    /* Each grid entry's low 10 bits pick a metatile: the first 640 from the layout's primary tileset (at 0x10), the
       rest from its secondary (0x14). A tileset's attributes, one u32 per metatile, are at 0x14; the behavior is
       the low 9 bits, the terrain the 5 above. The grid entry's top 4 bits are the tile's elevation. */
    uint32_t attributes[2] = {frRead(fr, frRead(fr, layout + 16, 4) + 0x14, 4), frRead(fr, frRead(fr, layout + 20, 4) + 0x14, 4)};
    for (int y = 0; y < m->height; y++)
        for (int x = 0; x < m->width; x++) {
            int cell = frRead(fr, grid + 2 * ((x + margin) + (y + margin) * stride), 2), metatile = cell & 0x3FF, secondary = metatile >= 640;
            uint32_t attribute = inROM(attributes[secondary]) ? frRead(fr, attributes[secondary] + 4 * (metatile - 640 * secondary), 4) : 0;
            m->wall[y * m->width + x] = (cell & 0x0C00) != 0;
            m->elevation[y * m->width + x] = cell >> 12;
            m->behavior[y * m->width + x] = attribute & 0x1FF;
            m->terrain[y * m->width + x] = attribute >> 9 & 0x1F;
            m->water[y * m->width + x] = frSurfable(fr, m->behavior[y * m->width + x]);
        }

    /* MapEvents: counts (objects, warps, coord events) then pointers. WarpEvent is 8 bytes; CoordEvent 16, whose
       script (at 0xC) runs while the variable at 6 equals the value at 8 (variable 0: never, it only changes the weather);
       ObjectEventTemplate 24: trainer type at 0xC, script at 0x10, flag at 0x14; BgEvent 12: kind at 5, script at 8. */
    int objects = frRead(fr, events, 1), warps = frRead(fr, events + 1, 1), coords = frRead(fr, events + 2, 1), signs = frRead(fr, events + 3, 1);
    uint32_t objectTable = frRead(fr, events + 4, 4), warpTable = frRead(fr, events + 8, 4), coordTable = frRead(fr, events + 12, 4), signTable = frRead(fr, events + 16, 4);
    for (int i = 0; i < signs && m->signCount < FR_MAX_EVENTS; i++) {
        uint32_t b = signTable + 12 * i;
        m->signs[m->signCount++] = (typeof(m->signs[0])){(int16_t)frRead(fr, b, 2), (int16_t)frRead(fr, b + 2, 2), frRead(fr, b + 5, 1), frRead(fr, b + 8, 4)};
    }
    for (int i = 0; i < warps && m->warpCount < FR_MAX_EVENTS; i++) {
        uint32_t w = warpTable + 8 * i;
        m->warps[m->warpCount++] = (typeof(m->warps[0])){(int16_t)frRead(fr, w, 2), (int16_t)frRead(fr, w + 2, 2), (int8_t)frRead(fr, w + 7, 1), (int8_t)frRead(fr, w + 6, 1),
                                                         frRead(fr, w + 5, 1)};
    }
    for (int i = 0; i < coords && m->coordCount < FR_MAX_EVENTS; i++) {
        uint32_t c = coordTable + 16 * i;
        int var = frRead(fr, c + 6, 2);
        m->coords[m->coordCount++] =
            (typeof(m->coords[0])){(int16_t)frRead(fr, c, 2), (int16_t)frRead(fr, c + 2, 2), var && frVar(fr, var) == (int)frRead(fr, c + 8, 2), frRead(fr, c + 12, 4)};
    }
    for (int i = 0; i < objects && m->templateCount < FR_MAX_EVENTS; i++) {
        uint32_t o = objectTable + 24 * i;
        m->templates[m->templateCount++] =
            (typeof(m->templates[0])){(int16_t)frRead(fr, o + 4, 2), (int16_t)frRead(fr, o + 6, 2), frRead(fr, o, 1), frRead(fr, o + 0x14, 2), frRead(fr, o + 0x10, 4),
                                      frRead(fr, o + 0xC, 2), frRead(fr, o + 9, 1)};
    }
    return true;
}

/* gMapHeader is a copy of the current map's header. The live grid (VMap) is the layout plus a 7-tile margin each
   side, and reflects anything the game has changed. */
bool frMap(FR *fr, FRMap *m) {
    memset(m, 0, sizeof *m);
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    if (!inRAM(sb1)) return false;
    m->group = (int8_t)frRead(fr, sb1 + 4, 1);
    m->num = (int8_t)frRead(fr, sb1 + 5, 1);
    if (!readMap(fr, m, fr->mapHeader, frRead(fr, fr->vmap + 8, 4), frRead(fr, fr->vmap, 4), 7)) return false;

    /* gObjectEvents: 16 slots of 0x24 bytes; bit 0 is "active", localId at 0x8, current tile at 0x10 (with the
       7-tile margin). gPlayerAvatar.objectEventId (at 0x5) is the player's own slot. */
    int player = frRead(fr, fr->playerAvatar + 5, 1);
    for (int i = 0; i < 16; i++) {
        uint32_t o = fr->objectEvents + 0x24 * i;
        if (i == player || !(frRead(fr, o, 1) & 1)) continue;
        m->live[m->liveCount++] = (typeof(m->live[0])){(int16_t)frRead(fr, o + 0x10, 2) - 7, (int16_t)frRead(fr, o + 0x12, 2) - 7, frRead(fr, o + 8, 1)};
    }
    return true;
}

bool frSomeoneAt(FR *fr, int group, int num, int x, int y) { /* (frMap's live objects, for one tile, without the whole map) */
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    if (!inRAM(sb1) || frRead(fr, sb1 + 4, 1) != (uint32_t)(group & 255) || frRead(fr, sb1 + 5, 1) != (uint32_t)(num & 255)) return false;
    int player = frRead(fr, fr->playerAvatar + 5, 1);
    for (int i = 0; i < 16; i++) {
        uint32_t o = fr->objectEvents + 0x24 * i;
        if (i != player && (frRead(fr, o, 1) & 1) && (int16_t)frRead(fr, o + 0x10, 2) - 7 == x && (int16_t)frRead(fr, o + 0x12, 2) - 7 == y) return true;
    }
    return false;
}

static uint32_t headerOf(FR *fr, int group, int num);

/* A layout's own grid (at 0xC) has no margin. */
bool frMapAt(FR *fr, int group, int num, FRMap *m) {
    memset(m, 0, sizeof *m);
    uint32_t header = headerOf(fr, group, num), layout = header ? frRead(fr, header, 4) : 0;
    if (!inROM(layout)) return false;
    m->group = group, m->num = num;
    return readMap(fr, m, header, frRead(fr, layout + 12, 4), frRead(fr, layout, 4), 0);
}

bool frCounter(FR *fr, int behavior) { return behavior == fr->counter; }
bool frIsPC(FR *fr, int behavior) { return behavior == fr->pc; }

/* gMapGroups lists each group's array of MapHeader pointers; the arrays sit one after another in ROM. */
static uint32_t headerOf(FR *fr, int group, int num) {
    if (group < 0 || group >= 43 || num < 0) return 0;
    uint32_t list = frRead(fr, fr->mapGroups + 4 * group, 4), next = group < 42 ? frRead(fr, fr->mapGroups + 4 * (group + 1), 4) : list + 4 * 256;
    if (!inROM(list) || (next > list && list + 4 * num >= next)) return 0;
    uint32_t header = frRead(fr, list + 4 * num, 4);
    return inROM(header) ? header : 0;
}

int frMapSection(FR *fr, int group, int num) {
    uint32_t header = headerOf(fr, group, num);
    return header ? (int)frRead(fr, header + 0x14, 1) : -1; /* MapHeader.regionMapSectionId */
}

int frMapType(FR *fr, int group, int num) {
    uint32_t header = headerOf(fr, group, num);
    return header ? (int)frRead(fr, header + 0x17, 1) : -1; /* MapHeader.mapType */
}

bool frRegionCell(FR *fr, int section, int *x, int *y) {
    uint32_t grid = frSym(fr, "sRegionMapSections_Kanto"); /* [layer][15][22], layer 0: the map */
    for (int i = 0; grid && i < 15 * 22; i++)
        if ((int)frRead(fr, grid + i, 1) == section) return *x = i % 22, *y = i / 22, true;
    return false;
}

bool frFlyCursor(FR *fr, int *x, int *y) {
    uint32_t fly = frRead(fr, frSym(fr, "sFlyMap"), 4), cursor = frRead(fr, frSym(fr, "sMapCursor"), 4);
    if (!inRAM(fly) || !inRAM(cursor)) return false;
    *x = (int16_t)frRead(fr, cursor, 2), *y = (int16_t)frRead(fr, cursor + 2, 2); /* struct MapCursor: x, y first */
    return true;
}

int frWorldMapFlag(FR *fr, int group, int num) {
    uint32_t scripts[16];
    __block int flag = -1;
    int n = frMapScripts(fr, group, num, scripts, 16);
    for (int i = 0; i < n && flag < 0; i++)
        frScriptEach(fr, scripts[i], ^(uint32_t a, int op) {
            if (op == 0xD0 && flag < 0) flag = frRead(fr, a + 1, 2); /* setworldmapflag */
        });
    return flag;
}

bool frMapSize(FR *fr, int group, int num, int *w, int *h) {
    uint32_t header = headerOf(fr, group, num), layout = header ? frRead(fr, header, 4) : 0;
    if (!inROM(layout)) return false;
    *w = frRead(fr, layout, 4);
    *h = frRead(fr, layout + 4, 4);
    return true;
}

static int encounterAt(FR *fr, uint32_t layout, int w, int x, int y) {
    int metatile = frRead(fr, frRead(fr, layout + 12, 4) + 2 * (x + y * w), 2) & 0x3FF, secondary = metatile >= 640;
    uint32_t table = frRead(fr, frRead(fr, layout + 16 + 4 * secondary, 4) + 0x14, 4);
    return inROM(table) ? frRead(fr, table + 4 * (metatile - 640 * secondary), 4) >> 24 & 7 : 0;
}

/* (A map's whole table, read once: the world planner asks for every tile of a map each time it rebuilds, and reading
   the ROM a byte at a time through the emulator was half of the bot's thinking time.) */
int frEncounterType(FR *fr, int group, int num, int x, int y) {
    if (group < 0 || group >= 43 || num < 0 || num >= 256) return 0;
    uint8_t *t = fr->encounters[group][num];
    if (!t) {
        uint32_t header = headerOf(fr, group, num), layout = header ? frRead(fr, header, 4) : 0;
        int w = inROM(layout) ? frRead(fr, layout, 4) : 0, h = inROM(layout) ? frRead(fr, layout + 4, 4) : 0;
        if (w <= 0 || h <= 0 || w * h > 128 * 128) w = h = 0;
        t = fr->encounters[group][num] = calloc(w * h + 1, 1);
        fr->encounterW[group][num] = w, fr->encounterH[group][num] = h;
        for (int i = 0; i < w * h; i++) t[i] = encounterAt(fr, layout, w, i % w, i / w);
    }
    int w = fr->encounterW[group][num], h = fr->encounterH[group][num];
    return x < 0 || y < 0 || x >= w || y >= h ? 0 : t[y * w + x];
}

const char *frMapLabel(FR *fr, int group, int num) {
    uint32_t header = headerOf(fr, group, num);
    const char *name = header ? frSymName(fr, header) : NULL;
    return name ? name : "";
}

bool frFindMap(FR *fr, const char *label, int *group, int *num) {
    uint32_t header = frSym(fr, label);
    for (int g = 0; header && g < 43; g++)
        for (int n = 0; n < 256 && headerOf(fr, g, n); n++)
            if (headerOf(fr, g, n) == header) return *group = g, *num = n, true;
    return false;
}

/* MapHeader: events at 0x4 (warps: count at byte 1, list at 0x8; each 8 bytes, the destination's door, num and group at
   5, 6 and 7)
   and connections at 0xC (count, then a list of 12-byte entries: direction, offset at 4, group and num at 8 and 9). */
int frExits(FR *fr, int group, int num, FRExit *out, int max) {
    uint32_t header = headerOf(fr, group, num);
    if (!header) return 0;
    int n = 0;
    uint32_t events = frRead(fr, header + 4, 4), connections = frRead(fr, header + 12, 4);
    if (inROM(events)) {
        int warps = frRead(fr, events + 1, 1);
        uint32_t list = frRead(fr, events + 8, 4);
        for (int i = 0; i < warps && n < max && inROM(list); i++) {
            uint32_t w = list + 8 * i;
            int g = frRead(fr, w + 7, 1), m = frRead(fr, w + 6, 1);
            if (g == 0x7F) g = m = -1; /* "back where you came from" (a building's way out): see frDynamicWarp */
            out[n++] = (FRExit){false, (int16_t)frRead(fr, w, 2), (int16_t)frRead(fr, w + 2, 2), 0, 0, g, m, frRead(fr, w + 5, 1)};
        }
    }
    if (inROM(connections)) {
        int count = frRead(fr, connections, 4);
        uint32_t list = frRead(fr, connections + 4, 4);
        for (int i = 0; i < count && i < 8 && n < max && inROM(list); i++) {
            uint32_t c = list + 12 * i;
            int dir = frRead(fr, c, 1);
            if (dir >= FR_SOUTH && dir <= FR_EAST) out[n++] = (FRExit){true, 0, 0, dir, (int32_t)frRead(fr, c + 4, 4), frRead(fr, c + 8, 1), frRead(fr, c + 9, 1)};
        }
    }
    return n;
}

/* gItems: 44 bytes per item, its name first. */
int frItemId(FR *fr, const char *name) {
    char buffer[16];
    for (int i = 0; fr->items && i < 375; i++) {
        decode(fr, fr->items + 44 * i, 13, buffer);
        if (!strcmp(buffer, name)) return i;
    }
    return -1;
}

int frItemPrice(FR *fr, int item) { return fr->items && item > 0 ? frRead(fr, fr->items + 44 * item + 16, 2) : 0; } /* after the name and id */

/* gTasks: 16 of 0x28 bytes: the function (a Thumb address, so odd), an active flag at 4, then s16 data[16] at 8. */
static int findTask(FR *fr, uint32_t function) {
    for (int i = 0; function && i < 16; i++)
        if (frRead(fr, fr->tasks + 0x28 * i + 4, 1) && (frRead(fr, fr->tasks + 0x28 * i, 4) & ~1u) == function) return i;
    return -1;
}

/* sShopData: the item list at 0x4, the list's cursor row and scroll at 0xC and 0xE, how many items at 0x10. The
   quantity box's task keeps its count in data[1]. */
int frFishing(FR *fr) {
    static _Thread_local FR *at;
    static _Thread_local uint32_t task;
    if (at != fr) at = fr, task = frSym(fr, "Task_Fishing");
    int i = task ? findTask(fr, task) : -1;
    return i < 0 ? -1 : (int16_t)frRead(fr, fr->tasks + 0x28 * i + 8, 2); /* tStep: its data[0] */
}

/* sSlotMachineState (a pointer, NULL when it's shut): the bet a u16 at 0xE, the reel being stopped at 6, the payout still
   counting out at 0x50, and the main task's id a byte at 0x10. That task runs the game: MainTask_SlotsGameLoop's data[0]
   is 0 for the bet (and A to spin), 3 for A to stop a reel; MainTask_ConfirmExitGame's 2 for its YES / NO. */
int frSlots(FR *fr, FRSlots *s) {
    static _Thread_local FR *at;
    static _Thread_local uint32_t state, init, run, loop, quit, help, out;
    if (at != fr)
        at = fr, state = frSym(fr, "sSlotMachineState"), init = frSym(fr, "CB2_InitSlotMachine"), run = frSym(fr, "CB2_RunSlotMachine"),
        loop = frSym(fr, "MainTask_SlotsGameLoop"), quit = frSym(fr, "MainTask_ConfirmExitGame"), help = frSym(fr, "MainTask_ShowHelp"),
        out = frSym(fr, "MainTask_NoCoinsGameOver");
    memset(s, 0, sizeof *s);
    uint32_t callback2 = frRead(fr, fr->main + 4, 4) & ~1u, slots = state ? frRead(fr, state, 4) : 0;
    if (!run || (callback2 != (run & ~1u) && callback2 != (init & ~1u))) return FR_SLOTS_NONE;
    s->phase = FR_SLOTS_BUSY;
    if (!inRAM(slots) || callback2 != (run & ~1u)) return s->phase;
    s->bet = frRead(fr, slots + 0xE, 2), s->reel = frRead(fr, slots + 6, 2), s->payout = frRead(fr, slots + 0x50, 2);
    uint32_t task = fr->tasks + 0x28 * (frRead(fr, slots + 0x10, 1) & 15), function = frRead(fr, task, 4) & ~1u;
    int step = (int16_t)frRead(fr, task + 8, 2);
    if (!frRead(fr, task + 4, 1)) return s->phase;
    if (function == (loop & ~1u)) s->phase = step == 0 ? FR_SLOTS_BET : step == 3 ? FR_SLOTS_REEL : FR_SLOTS_BUSY;
    else if (function == (quit & ~1u) && step == 2) s->phase = FR_SLOTS_QUIT, s->row = (int8_t)frRead(fr, fr->menu + 2, 1);
    else if (function == (help & ~1u)) s->phase = FR_SLOTS_HELP;
    else if (function == (out & ~1u)) s->phase = FR_SLOTS_OUT;
    return s->phase;
}

int frFacing(FR *fr) { /* the player's object event: facingDirection is 0x18's low bits, 1 south, 2 north, 3 west, 4 east */
    int player = frRead(fr, fr->playerAvatar + 5, 1);
    return (frRead(fr, fr->objectEvents + 0x24 * player + 0x18, 1) & 15) - 1;
}

int frShop(FR *fr, FRShop *s) {
    memset(s, 0, sizeof *s);
    int quantity = findTask(fr, fr->shopTasks[2]);
    if (findTask(fr, fr->shopTasks[0]) >= 0) s->phase = FR_SHOP_MENU;
    else if (findTask(fr, fr->shopTasks[1]) >= 0) s->phase = FR_SHOP_LIST;
    else if (quantity >= 0) s->phase = FR_SHOP_QUANTITY, s->quantity = (int16_t)frRead(fr, fr->tasks + 0x28 * quantity + 8 + 2, 2);
    uint32_t callback2 = frRead(fr, fr->main + 4, 4) & ~1u;
    s->buying = fr->buyCallback && callback2 == fr->buyCallback;
    if (!s->phase && callback2 == fr->bagCallback && frRead(fr, fr->bagMenu + 4, 1) == 2) { /* the bag, opened by SELL
                                       (gBagMenuState.location: ITEMMENULOCATION_SHOP): the one task runs it all, each step a function */
        int many = findTask(fr, fr->sellTasks[1]);
        s->phase = findTask(fr, fr->sellTasks[0]) >= 0 ? FR_SHOP_SELL : many >= 0 ? FR_SHOP_SELL_QUANTITY : findTask(fr, fr->sellTasks[2]) >= 0 ? FR_SHOP_SELL_YES_NO
                 : findTask(fr, fr->sellTasks[3]) >= 0 ? FR_SHOP_SOLD : FR_SHOP_SELLING;
        s->item = frRead(fr, fr->itemId, 2);
        if (many >= 0) /* its data[8] the count shown, data[2] the bag's (up to 99) */
            s->quantity = (int16_t)frRead(fr, fr->tasks + 0x28 * many + 8 + 16, 2), s->most = (int16_t)frRead(fr, fr->tasks + 0x28 * many + 8 + 4, 2);
        if (s->phase == FR_SHOP_SELL_YES_NO) s->row = (int8_t)frRead(fr, fr->menu + 2, 1);
        return s->phase;
    }
    if (!s->phase && fr->tmCallback && callback2 == fr->tmCallback && frRead(fr, fr->bagMenu + 4, 1) == 2) { /* the TM Case, opened from that bag (TMs are sold there) */
        int many = findTask(fr, fr->tmTasks[1]);
        s->phase = findTask(fr, fr->tmTasks[0]) >= 0 ? FR_SHOP_TM_LIST : many >= 0 ? FR_SHOP_TM_QUANTITY : findTask(fr, fr->tmTasks[2]) >= 0 ? FR_SHOP_TM_YES_NO
                 : findTask(fr, fr->tmTasks[3]) >= 0 ? FR_SHOP_TM_SOLD : FR_SHOP_TM_BUSY;
        s->item = frRead(fr, fr->itemId, 2);
        if (many >= 0) /* (the same data as the bag's: data[8] the count shown, data[2] the most) */
            s->quantity = (int16_t)frRead(fr, fr->tasks + 0x28 * many + 8 + 16, 2), s->most = (int16_t)frRead(fr, fr->tasks + 0x28 * many + 8 + 4, 2);
        if (s->phase == FR_SHOP_TM_YES_NO) s->row = (int8_t)frRead(fr, fr->menu + 2, 1);
        return s->phase;
    }
    if (s->phase && fr->shopData) {
        uint32_t list = frRead(fr, fr->shopData + 4, 4);
        s->row = frRead(fr, fr->shopData + 0xC, 2) + frRead(fr, fr->shopData + 0xE, 2);
        s->itemCount = frRead(fr, fr->shopData + 0x10, 2);
        if (s->itemCount > 16) s->itemCount = 16;
        for (int i = 0; i < s->itemCount && inROM(list); i++) s->items[i] = frRead(fr, list + 2 * i, 2);
    }
    if (s->phase == FR_SHOP_MENU) s->row = (int8_t)frRead(fr, fr->menu + 2, 1); /* BUY, SELL, SEE YA: sMenu's cursor */
    return s->phase;
}

/* gBagPockets: five pockets of {ItemSlot *slots, u8 capacity}; a slot is {u16 item, u16 quantity}. */
bool frHasItem(FR *fr, int item) {
    for (int p = 0; fr->bagPockets && item > 0 && p < 5; p++) {
        uint32_t slots = frRead(fr, fr->bagPockets + 8 * p, 4);
        int capacity = frRead(fr, fr->bagPockets + 8 * p + 4, 1);
        for (int i = 0; inRAM(slots) && i < capacity; i++)
            if ((int)frRead(fr, slots + 4 * i, 2) == item) return true;
    }
    return false;
}

/* SaveBlock1.dynamicWarp, at 0x14: group, num, a door (-1: none), then x and y at 0x18 and 0x1A. */
bool frDynamicWarp(FR *fr, int *group, int *num, int *x, int *y) {
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    if (!inRAM(sb1)) return false;
    *group = (int8_t)frRead(fr, sb1 + 0x14, 1);
    *num = (int8_t)frRead(fr, sb1 + 0x15, 1);
    int door = (int8_t)frRead(fr, sb1 + 0x16, 1);
    *x = (int16_t)frRead(fr, sb1 + 0x18, 2);
    *y = (int16_t)frRead(fr, sb1 + 0x1A, 2);
    uint32_t header = *group >= 0 ? headerOf(fr, *group, *num) : 0, events = header ? frRead(fr, header + 4, 4) : 0;
    if (door >= 0 && inROM(events) && door < (int)frRead(fr, events + 1, 1)) {
        uint32_t w = frRead(fr, events + 8, 4) + 8 * door;
        *x = (int16_t)frRead(fr, w, 2), *y = (int16_t)frRead(fr, w + 2, 2);
    }
    return *group >= 0;
}

/* Bag quantities and money are XORed with SaveBlock2's encryption key (at 0xF20); quantities with its low half. */
static uint32_t encryptionKey(FR *fr) {
    uint32_t sb2 = frRead(fr, fr->saveBlock2, 4);
    return inRAM(sb2) ? frRead(fr, sb2 + 0xF20, 4) : 0;
}

int frItemCount(FR *fr, int item) {
    int total = 0;
    uint32_t key = encryptionKey(fr) & 0xFFFF;
    for (int p = 0; fr->bagPockets && item > 0 && p < 5; p++) {
        uint32_t slots = frRead(fr, fr->bagPockets + 8 * p, 4);
        int capacity = frRead(fr, fr->bagPockets + 8 * p + 4, 1);
        for (int i = 0; inRAM(slots) && i < capacity; i++)
            if ((int)frRead(fr, slots + 4 * i, 2) == item) total += frRead(fr, slots + 4 * i + 2, 2) ^ key;
    }
    return total;
}

int frMoney(FR *fr) {
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    return inRAM(sb1) ? (int)(frRead(fr, sb1 + 0x290, 4) ^ encryptionKey(fr)) : 0;
}

int frCoins(FR *fr) { /* the Game Corner's: after the money, a u16 under the key's low half */
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    return inRAM(sb1) ? (int)((frRead(fr, sb1 + 0x294, 2) ^ encryptionKey(fr)) & 0xFFFF) : 0;
}

/* gBagMenuState: callback, location, open flag, then the pocket (u16 at 6), each pocket's scroll (u16[3] at 8)
   and cursor (u16[3] at 0xE). */
bool frBagCursor(FR *fr, int *pocket, int *index) {
    if (!fr->bagMenu) return false;
    *pocket = frRead(fr, fr->bagMenu + 6, 2);
    if (*pocket > 2) return false;
    *index = frRead(fr, fr->bagMenu + 8 + 2 * *pocket, 2) + frRead(fr, fr->bagMenu + 0xE + 2 * *pocket, 2);
    return true;
}

int frBagSlot(FR *fr, int pocket, int item) {
    uint32_t slots = frRead(fr, fr->bagPockets + 8 * pocket, 4);
    int capacity = frRead(fr, fr->bagPockets + 8 * pocket + 4, 1);
    for (int i = 0; inRAM(slots) && i < capacity; i++)
        if ((int)frRead(fr, slots + 4 * i, 2) == item) return i;
    return -1;
}

int frNational(FR *fr, int species) { return species > 0 && species < 412 && fr->nationalTable ? frRead(fr, fr->nationalTable + 2 * (species - 1), 2) : 0; }

/* SaveBlock2.pokedex starts at 0x18; its owned bits are at 0x28 and seen bits at 0x5C, one per national number. */
static bool dexBit(FR *fr, int offset, int national) {
    uint32_t sb2 = frRead(fr, fr->saveBlock2, 4);
    return national > 0 && national <= 386 && inRAM(sb2) && frRead(fr, sb2 + offset + (national - 1) / 8, 1) >> ((national - 1) % 8) & 1;
}
bool frOwned(FR *fr, int national) { return dexBit(fr, 0x28, national); }
bool frSeen(FR *fr, int national) { return dexBit(fr, 0x5C, national); }

/* SaveBlock2's options: the button mode at 0x13, then a u16 at 0x14: text speed in bits 0-2, the window frame 3-7, sound 8, battle style
   9 (set), battle scene 10 (off). */
bool frOptions(FR *fr, int *textSpeed, bool *sceneOff, bool *styleSet) {
    uint32_t sb2 = frRead(fr, fr->saveBlock2, 4);
    if (!inRAM(sb2)) return false;
    uint32_t bits = frRead(fr, sb2 + 0x14, 2);
    if (textSpeed) *textSpeed = bits & 7;
    if (sceneOff) *sceneOff = bits >> 10 & 1;
    if (styleSet) *styleSet = bits >> 9 & 1;
    return true;
}

/* The options as the bot sets them in the Options screen (bot.c optionsMenus), written in: for tests that start in front of a fight, where
   there's no field to open START on. */
void frSetOptions(FR *fr, int textSpeed, bool sceneOff) {
    uint32_t sb2 = frRead(fr, fr->saveBlock2, 4);
    if (!inRAM(sb2)) return;
    uint32_t bits = frRead(fr, sb2 + 0x14, 2);
    frWrite(fr, sb2 + 0x14, (bits & ~(7u | 1u << 10)) | (textSpeed & 7) | (sceneOff ? 1u << 10 : 0), 2);
}

void frSpeciesName(FR *fr, int species, char out[13]) {
    out[0] = 0;
    if (species > 0 && species < 440) decode(fr, fr->speciesNames + species * NAME_SIZE, NAME_SIZE - 1, out);
}

/* gMonIconTable: each species' icon, two 32 x 32 frames of 4bpp 8 x 8 tiles (32 bytes each, low nibble first), 4 x 4
   tiles a frame, row by row. gMonIconPaletteIndices picks one of gMonIconPalettes' 16-color BGR555 palettes, whose
   color 0 is see-through. */
bool frMonIcon(FR *fr, int species, int frame, uint32_t out[32 * 32]) {
    uint32_t gfx = fr->iconTable && species > 0 && species < 440 ? frRead(fr, fr->iconTable + 4 * species, 4) : 0;
    if (!inROM(gfx) || !fr->iconPalettes) return false;
    uint32_t palette = fr->iconPalettes + 32 * frRead(fr, fr->iconPaletteIndices + species, 1), colors[16];
    for (int c = 0; c < 16; c++) {
        int bgr = frRead(fr, palette + 2 * c, 2), r = bgr & 31, g = bgr >> 5 & 31, b = bgr >> 10 & 31;
        colors[c] = (r * 255 / 31) | (g * 255 / 31) << 8 | (b * 255 / 31) << 16 | 0xFFu << 24;
    }
    gfx += 512 * (frame & 1);
    for (int tile = 0; tile < 16; tile++)
        for (int i = 0; i < 32; i++) {
            int pair = frRead(fr, gfx + 32 * tile + i, 1), x = tile % 4 * 8 + i % 4 * 2, y = tile / 4 * 8 + i / 4;
            out[y * 32 + x] = pair & 15 ? colors[pair & 15] : 0;
            out[y * 32 + x + 1] = pair >> 4 ? colors[pair >> 4] : 0;
        }
    return true;
}

/* gWildMonHeaders: {map group, map num, then land, water, rock smash and fishing info pointers}, 20 bytes each, ending
   at group 0xFF. An info is {rate, pointer to slots}; a slot is {min level, max level, u16 species}. Each habitat
   has fixed odds per slot; fishing's 10 are the Old Rod's 2, the Good Rod's 3 and the Super Rod's 5. */
int frWild(FR *fr, int group, int num, int habitat, FRWild *out, int max) {
    static const int land[] = {20, 20, 10, 10, 10, 10, 5, 5, 4, 4, 1, 1}, water[] = {60, 30, 5, 4, 1}, fishing[] = {70, 30, 60, 20, 20, 40, 40, 15, 4, 1};
    const int *odds = habitat == FR_LAND ? land : habitat >= FR_FISHING ? fishing : water;
    int slots = habitat == FR_LAND ? 12 : habitat >= FR_FISHING ? 10 : 5, n = 0;
    int first = habitat == FR_GOOD_ROD ? 2 : habitat == FR_SUPER_ROD ? 5 : 0, last = habitat == FR_OLD_ROD ? 2 : habitat == FR_GOOD_ROD ? 5 : slots;
    for (uint32_t h = fr->wildHeaders; h && frRead(fr, h, 1) != 0xFF; h += 20) {
        if ((int)frRead(fr, h, 1) != group || (int)frRead(fr, h + 1, 1) != num) continue;
        uint32_t info = frRead(fr, h + 4 + 4 * (habitat > FR_FISHING ? FR_FISHING : habitat), 4), list = inROM(info) ? frRead(fr, info + 4, 4) : 0;
        for (int i = first; inROM(list) && i < last; i++) {
            int species = frRead(fr, list + 4 * i + 2, 2), lo = frRead(fr, list + 4 * i, 1), hi = frRead(fr, list + 4 * i + 1, 1), k = 0;
            while (k < n && out[k].species != species) k++;
            if (k == n) {
                if (n == max) continue;
                out[n++] = (FRWild){species, lo, hi, 0};
            }
            out[k].percent += odds[i];
            if (lo < out[k].minLevel) out[k].minLevel = lo;
            if (hi > out[k].maxLevel) out[k].maxLevel = hi;
        }
        break;
    }
    return n;
}

int frWildRate(FR *fr, int group, int num, int habitat) {
    for (uint32_t h = fr->wildHeaders; h && frRead(fr, h, 1) != 0xFF; h += 20) {
        if ((int)frRead(fr, h, 1) != group || (int)frRead(fr, h + 1, 1) != num) continue;
        uint32_t info = frRead(fr, h + 4 + 4 * (habitat > FR_FISHING ? FR_FISHING : habitat), 4);
        return inROM(info) ? (int)frRead(fr, info, 1) : 0;
    }
    return 0;
}

int frVar(FR *fr, int var) { /* SaveBlock1.vars, at 0x1000, from 0x4000 */
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    return inRAM(sb1) && var >= 0x4000 && var < 0x4100 ? frRead(fr, sb1 + 0x1000 + 2 * (var - 0x4000), 2) : 0;
}

bool frFlag(FR *fr, int flag) {
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    return inRAM(sb1) && frRead(fr, sb1 + 0xEE0 + flag / 8, 1) >> (flag % 8) & 1;
}

bool frSurfable(FR *fr, int behavior) { return fr->surfTable && behavior < 0x100 && frRead(fr, fr->surfTable + behavior, 1) & 1; }

double frTypeEffect(FR *fr, int moveType, int type1, int type2) {
    if (moveType < 0 || moveType >= 18 || type1 < 0 || type1 >= 18) return 1;
    double e = fr->typeTable[moveType][type1] / 10.0;
    if (type2 != type1 && type2 >= 0 && type2 < 18) e *= fr->typeTable[moveType][type2] / 10.0;
    return e;
}

const char *frTypeName(FR *fr, int type) { return type >= 0 && type < 18 ? fr->typeNames[type] : "?"; }

/* gBattleMons holds each battler as a BattlePokemon (0x58 bytes): species, then Atk, Def, Speed, SpAtk, SpDef,
   moves at 0xC, stat stages at 0x18, types at 0x21, PP at 0x24, HP at 0x28, level at 0x2A, max HP at 0x2C.
   Moves (gBattleMoves) are 12 bytes: effect, power, type, accuracy, PP... */
bool frBattle(FR *fr, FRBattle *b) {
    memset(b, 0, sizeof *b);
    b->active = (frRead(fr, fr->main + 4, 4) & ~1u) == fr->battle;
    b->doubles = frRead(fr, fr->battleType, 4) & 1; /* BATTLE_TYPE_DOUBLE: yours are battlers 0 and 2, theirs 1 and 3 */
    b->ghost = frRead(fr, fr->battleType, 4) >> 15 & 1; /* BATTLE_TYPE_GHOST */
    b->once = !b->ghost && frRead(fr, fr->battleType, 4) & (1 << 13 | 1 << 17 | 1 << 18); /* BATTLE_TYPE_LEGENDARY, _WILD_SCRIPTED, _LEGENDARY_FRLG (the birds, Mewtwo) */
    if ((b->safari = frRead(fr, fr->battleType, 4) & 0x80)) { /* BATTLE_TYPE_SAFARI: gBattleStruct's eating counter at 0x7A;
                                                                 the wild one's choice (3: flee, 4: stay) sits in its buffer */
        uint32_t st = frRead(fr, frSym(fr, "gBattleStruct"), 4);
        b->eating = st ? frRead(fr, st + 0x7A, 1) : 0;
        b->fleeing = frRead(fr, frSym(fr, "gBattleBufferB") + 0x201, 1) == 3;
    }
    b->phase = FR_WATCHING;
    int me = 0;
    for (int who = 0; who <= (b->doubles ? 2 : 0); who += 2) { /* what your battlers' controllers are running */
        uint32_t input = frRead(fr, fr->controllerFuncs + 4 * who, 4) & ~1u;
        for (int i = 0; i < 4; i++) {
            if (fr->chooseAction[i] && input == fr->chooseAction[i]) b->phase = FR_CHOOSE_ACTION, me = who;
            if (fr->chooseMove[i] && input == fr->chooseMove[i]) b->phase = FR_CHOOSE_MOVE, me = who;
        }
        if (fr->chooseTarget && input == fr->chooseTarget) b->phase = FR_CHOOSE_TARGET, me = who;
    }
    int command = frRead(fr, frRead(fr, fr->scriptInstr, 4), 1); /* the battle script waits on these until answered */
    if (command == fr->learnMoveOp) b->phase = FR_LEARN_MOVE;
    if (command == fr->stopLearningOp) b->phase = FR_STOP_LEARNING;
    if (command == fr->yesNoOp) { /* gBattleCommunication[1]: its cursor; gBattleStruct->monToSwitchIntoId[1] (at 93): theirs */
        uint32_t st = frRead(fr, fr->battleStruct, 4);
        b->phase = FR_YES_NO, b->yesNoCursor = frRead(fr, frSym(fr, "gBattleCommunication") + 1, 1);
        b->foeNext = inRAM(st) ? frRead(fr, st + 93, 1) : -1;
    }
    b->actionCursor = frRead(fr, fr->actionCursor + me, 1); /* one per battler */
    b->moveCursor = frRead(fr, fr->moveCursor + me, 1);
    int foe = 1; /* doubles: the first of theirs still standing */
    if (b->doubles && !frRead(fr, fr->battleMons + 0x58 * 1 + 0x28, 2)) foe = 3;
    b->outcome = frRead(fr, fr->outcome, 1);
    b->turn = frRead(fr, frSym(fr, "gBattleResults") + 0x13, 1);
    b->trainer = frRead(fr, fr->battleType, 4) & (1 << 3); /* BATTLE_TYPE_TRAINER */
    for (int i = 0; i < 2; i++) {
        uint32_t m = fr->battleMons + 0x58 * (i ? foe : me);
        FRBattler *x = &b->mon[i];
        x->species = frRead(fr, m, 2);
        x->attack = frRead(fr, m + 2, 2);
        x->defense = frRead(fr, m + 4, 2);
        x->speed = frRead(fr, m + 6, 2);
        x->spAttack = frRead(fr, m + 8, 2);
        x->spDefense = frRead(fr, m + 0xA, 2);
        for (int s = 0; s < 8; s++) x->stages[s] = (int8_t)frRead(fr, m + 0x18 + s, 1);
        x->types[0] = frRead(fr, m + 0x21, 1);
        x->types[1] = frRead(fr, m + 0x22, 1);
        x->hp = frRead(fr, m + 0x28, 2);
        x->level = frRead(fr, m + 0x2A, 1);
        x->maxHp = frRead(fr, m + 0x2C, 2);
        x->status = frRead(fr, m + 0x4C, 4), x->status2 = frRead(fr, m + 0x50, 4), x->ability = frRead(fr, m + 0x20, 1);
        x->disabled = fr->disableStructs ? frRead(fr, fr->disableStructs + 28 * (i ? foe : me) + 4, 2) : 0; /* DisableStruct: 28 bytes, the move at 4 */
        if (x->species > 0 && x->species < 440) decode(fr, fr->speciesNames + x->species * NAME_SIZE, NAME_SIZE - 1, x->name);
        for (int k = 0; k < 4; k++) {
            int move = x->moves[k] = frRead(fr, m + 0xC + 2 * k, 2);
            x->pp[k] = frRead(fr, m + 0x24 + k, 1);
            if (!move || move > 354) continue;
            x->power[k] = frRead(fr, fr->moveData + 12 * move + 1, 1);
            x->moveType[k] = frRead(fr, fr->moveData + 12 * move + 2, 1);
            x->accuracy[k] = frRead(fr, fr->moveData + 12 * move + 3, 1);
            decode(fr, fr->moveNames + 13 * move, 12, x->moveNames[k]);
        }
    }
    b->partySlot = frRead(fr, fr->battlerParty + 2 * me, 2), b->foeSlot = frRead(fr, fr->battlerParty + 2 * foe, 2);
    return b->active;
}

bool frBattlerSeeded(FR *fr, int battler) { return frRead(fr, frSym(fr, "gStatuses3") + 4 * battler, 4) & 4; } /* STATUS3_LEECHSEED */
uint32_t frBattlerStatus(FR *fr, int battler) { return frRead(fr, fr->battleMons + 0x58 * battler + 0x4C, 4); }

/* Learning a move in battle: gMoveToLearn, and who's learning it (gBattleStruct->expGetterMonId, at 16). */
int frLearner(FR *fr, int *move) {
    *move = frRead(fr, fr->moveToLearn, 2);
    uint32_t battle = frRead(fr, fr->battleStruct, 4);
    return inRAM(battle) ? frRead(fr, battle + 16, 1) : -1;
}

int frEnemyParty(FR *fr, FRMon out[6]) {
    int n = 0;
    for (int i = 0; i < 6; i++) {
        readMon(fr, fr->enemyParty + i * MON_SIZE, &out[n]);
        if (out[n].speciesId > 0 && out[n].speciesId < 440 && out[n].maxHp) n++;
    }
    return n;
}

/* A trainer's script may set things up first (Brock's does), so look for trainerbattle (0x5C, then a type byte up to 9
   and the trainer's u16 id) among its first bytes, and believe it if that trainer has a name. */
int frTrainerId(FR *fr, uint32_t script) {
    /* The lengths of the commands that come before one in practice (lock, faceplayer, checkflag, goto_if, setvar...);
       anything else, or the script's end, and there's no battle here: reading on would run into the next script. */
    static const int8_t length[0x70] = {
        [0x00] = 1, [0x01] = 1, [0x04] = 5, [0x06] = 6, [0x07] = 6, [0x09] = 2, [0x0F] = 6, [0x16] = 5, [0x17] = 5, [0x19] = 5,
        [0x1A] = 5, [0x21] = 5, [0x22] = 5, [0x23] = 5, [0x25] = 3, [0x26] = 5, [0x27] = 1, [0x28] = 3, [0x29] = 3, [0x2A] = 3,
        [0x2B] = 3, [0x2F] = 3, [0x30] = 1, [0x31] = 3, [0x32] = 1, [0x33] = 4, [0x34] = 3, [0x35] = 1, [0x36] = 3, [0x37] = 2,
        [0x38] = 2, [0x42] = 5, [0x47] = 5, [0x4F] = 7, [0x51] = 3, [0x53] = 3,
        [0x55] = 3, [0x5A] = 1, [0x5B] = 4, [0x60] = 3, [0x66] = 1, [0x67] = 5, [0x68] = 1, [0x69] = 1, [0x6A] = 1, [0x6B] = 1,
        [0x6C] = 1, [0x6D] = 1, [0x6E] = 3};
    if (!inROM(script) || !fr->trainers) return -1;
    for (int i = 0, op; i < 64; i += length[op]) {
        op = frRead(fr, script + i, 1);
        if (op == 0x5C) {
            int id = frRead(fr, script + i + 2, 2);
            return frRead(fr, script + i + 1, 1) <= 9 && id > 0 && id < 743 && frRead(fr, fr->trainers + 40 * id + 4, 1) != 0xFF ? id : -1;
        }
        if (op >= 0x70 || !length[op]) return -1;
    }
    return -1;
}

/* Every script command's length, by opcode (pokefirered's script_cmd_table order); 0 for those that end or jump, or
   whose length varies (trainerbattle). */
static const int8_t commandLength[0xD5] = {
    1, 1, 0, 0, 0, 0, 6, 6, 2, 2, 3, 3, 1, 1, 2, 6, 3, 6, 6, 6, 3, 9, 5, 5, 5, 5, 3, 3, 6, 6, 6, 6,       /* 0x00 */
    9, 5, 5, 5, 5, 3, 5, 1, 3, 3, 3, 3, 5, 1, 1, 3, 1, 3, 1, 4, 3, 1, 3, 2, 2, 8, 8, 8, 3, 8, 8, 8,       /* 0x20 */
    8, 8, 5, 1, 5, 5, 5, 5, 3, 5, 5, 3, 3, 3, 3, 7, 9, 3, 5, 3, 5, 3, 5, 7, 5, 5, 1, 4, 0, 1, 1, 1,       /* 0x40 */
    3, 3, 3, 7, 3, 4, 1, 5, 1, 1, 1, 1, 1, 1, 3, 5, 6, 6, 1, 5, 5, 5, 1, 2, 5, 15, 3, 5, 3, 4, 2, 4,      /* 0x60 */
    4, 4, 4, 4, 4, 6, 5, 5, 5, 3, 4, 1, 1, 1, 1, 3, 6, 6, 6, 4, 1, 4, 3, 2, 3, 3, 2, 5, 3, 4, 3, 3,       /* 0x80 */
    1, 5, 9, 1, 3, 1, 2, 3, 5, 4, 9, 3, 5, 5, 1, 5, 5, 8, 1, 3, 3, 3, 6, 1, 5, 5, 5, 6, 6, 5, 5, 6,       /* 0xA0 */
    3, 3, 3, 2, 8, 1, 4, 2, 5, 1, 1, 1, 6, 3, 3, 1, 3, 8, 4, 5, 6};                                       /* 0xC0 */

/* A var as a script being read sees it: one it set itself, else the game's; under 0x4000 it's a plain number. */
static int scriptVar(FR *fr, int v, int set[][2], int count) {
    for (int i = count - 1; i >= 0; i--)
        if (set[i][0] == v) return set[i][1];
    return v < 0x4000 ? v : frVar(fr, v);
}

/* Runs a script as the game would now, following its branches on the game's flags and vars as they stand, and YES at
   every question: visit sees each command reached (its address and opcode) and says whether to stop there. Returns where
   it stopped, or 0 if the script ended first. */
static uint32_t scriptRun(FR *fr, uint32_t script, bool (^visit)(uint32_t a, int op)) {
    static const bool test[6][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}, {0, 1, 1}, {1, 0, 1}}; /* <, ==, >, <=, >=, != */
    uint32_t stack[8], a = script;
    int depth = 0, result = 1, setVars[16][2], setCount = 0;
    for (int steps = 0; steps < 2000 && inROM(a); steps++) {
        int op = frRead(fr, a, 1);
        if (visit(a, op)) return a;
        switch (op) {
        case 0x5C: return 0; /* trainerbattle: its length varies */
        case 0x02: return 0; /* end */
        case 0x03: /* return */
            if (!depth) return 0;
            a = stack[--depth];
            continue;
        case 0x04: case 0x05: /* call, goto */
            if (op == 0x04 && depth < 8) stack[depth++] = a + 5;
            a = frRead(fr, a + 1, 4);
            continue;
        case 0x06: case 0x07: { /* goto_if, call_if */
            int cond = frRead(fr, a + 1, 1);
            if (cond < 6 && result < 3 && test[cond][result]) {
                if (op == 0x07 && depth < 8) stack[depth++] = a + 6;
                a = frRead(fr, a + 2, 4);
                continue;
            }
            break;
        }
        case 0x16: case 0x19: case 0x1A: /* setvar, copyvar, setorcopyvar */
            if (setCount < 16) {
                int value = op == 0x16 ? frRead(fr, a + 3, 2) : scriptVar(fr, frRead(fr, a + 3, 2), setVars, setCount);
                setVars[setCount][0] = frRead(fr, a + 1, 2), setVars[setCount++][1] = value;
            }
            break;
        case 0x17: case 0x18: /* addvar (a value), subvar (a value or a var): Rocket Hideout B4F counts its beaten grunts so */
            if (setCount < 16) {
                int v = frRead(fr, a + 1, 2), x = scriptVar(fr, v, setVars, setCount);
                int value = (uint16_t)(op == 0x17 ? x + frRead(fr, a + 3, 2) : x - scriptVar(fr, frRead(fr, a + 3, 2), setVars, setCount));
                setVars[setCount][0] = v, setVars[setCount++][1] = value;
            }
            break;
        case 0x21: case 0x22: { /* compare var to a value, to a var */
            int x = scriptVar(fr, frRead(fr, a + 1, 2), setVars, setCount);
            int y = op == 0x21 ? frRead(fr, a + 3, 2) : scriptVar(fr, frRead(fr, a + 3, 2), setVars, setCount);
            result = x < y ? 0 : x == y ? 1 : 2;
            break;
        }
        case 0x2B: result = frFlag(fr, frRead(fr, a + 1, 2)); break; /* checkflag */
        case 0x60: result = frTrainerBeaten(fr, frRead(fr, a + 1, 2)); break; /* checktrainerflag */
        case 0x09: case 0x6E: /* callstd 5 (a YES/NO message), yesnobox: the bot says YES */
            if ((op == 0x6E || frRead(fr, a + 1, 1) == 5) && setCount < 16) setVars[setCount][0] = 0x800D, setVars[setCount++][1] = 1;
            break;
        }
        if (op >= 0xD5 || !commandLength[op]) return 0;
        a += commandLength[op];
    }
    return 0;
}

/* Where a script would get to the first `want` command; 0 if it ends first. */
static uint32_t scriptReach(FR *fr, uint32_t script, int want) {
    return scriptRun(fr, script, ^bool(uint32_t a, int op) { return op == want; });
}

/* A map's ON_LOAD script (its header's map scripts at 8: a type byte and a pointer each, ending at type 0; ON_LOAD is
   type 1), run on the ROM's layout: the tiles its setmetatile commands change (x, y, metatile, impassable), as they
   would be on arriving now. Silph Co's card-key doors, the Pokémon Mansion, Victory Road's barriers. */
void frMapOnLoad(FR *fr, FRMap *m, void (^tested)(int flag)) {
    uint32_t header = headerOf(fr, m->group, m->num), scripts = header ? frRead(fr, header + 8, 4) : 0, onLoad = 0;
    for (int i = 0; inROM(scripts) && i < 16; i++) {
        int type = frRead(fr, scripts + 5 * i, 1);
        if (!type) break;
        if (type == 1) onLoad = frRead(fr, scripts + 5 * i + 1, 4);
    }
    if (!inROM(onLoad)) return;
    uint32_t layout = frRead(fr, header, 4), primary = frRead(fr, frRead(fr, layout + 16, 4) + 0x14, 4),
             secondary = frRead(fr, frRead(fr, layout + 20, 4) + 0x14, 4); /* their metatiles' attributes, as in readMap */
    scriptRun(fr, onLoad, ^bool(uint32_t a, int op) {
        if (op == 0x2B && tested) tested(frRead(fr, a + 1, 2));
        if (op != 0xA2) return false;
        int x = frRead(fr, a + 1, 2), y = frRead(fr, a + 3, 2), metatile = frRead(fr, a + 5, 2) & 0x3FF;
        if (x >= m->width || y >= m->height) return false;
        uint32_t table = metatile < 640 ? primary : secondary, attribute = inROM(table) ? frRead(fr, table + 4 * (metatile % 640), 4) : 0;
        int i = y * m->width + x;
        m->wall[i] = frRead(fr, a + 7, 2) != 0, m->behavior[i] = attribute & 0x1FF, m->terrain[i] = attribute >> 9 & 0x1F;
        m->water[i] = frSurfable(fr, m->behavior[i]);
        return false;
    });
}

void frScriptEach(FR *fr, uint32_t script, void (^visit)(uint32_t a, int op)) {
    enum { MAX = 1024 };
    uint32_t todo[64], seen[MAX];
    int pending = 0, seenCount = 0;
    if (inROM(script)) todo[pending++] = script;
    while (pending) {
        uint32_t a = todo[--pending];
        for (int steps = 0; steps < 2000 && inROM(a); steps++) {
            bool again = false;
            for (int i = 0; i < seenCount && !again; i++) again = seen[i] == a;
            if (again || seenCount == MAX) break;
            seen[seenCount++] = a;
            int op = frRead(fr, a, 1);
            visit(a, op);
            if (op == 0x04 || op == 0x05 || op == 0x06 || op == 0x07) { /* call, goto, goto_if, call_if: there too */
                uint32_t to = frRead(fr, a + (op >= 0x06 ? 2 : 1), 4);
                if (inROM(to) && pending < 64) todo[pending++] = to;
                if (op == 0x05) break;
                a += op >= 0x06 ? 6 : 5;
                continue;
            }
            if (op >= 0xD5 || !commandLength[op]) break; /* end, return, trainerbattle */
            a += commandLength[op];
        }
    }
}

/* MapHeader's map scripts at 8: a type byte and a pointer each, ending at type 0. Types 2 and 4 (on frame, on warp into)
   point at tables of {var, value, script}, ending at var 0. */
int frMapScripts(FR *fr, int group, int num, uint32_t *out, int max) {
    uint32_t header = headerOf(fr, group, num), scripts = header ? frRead(fr, header + 8, 4) : 0;
    int n = 0;
    for (int i = 0; inROM(scripts) && i < 16 && n < max; i++) {
        int type = frRead(fr, scripts + 5 * i, 1);
        uint32_t p = frRead(fr, scripts + 5 * i + 1, 4);
        if (!type) break;
        if (type != 2 && type != 4) out[n++] = p;
        for (int k = 0; (type == 2 || type == 4) && inROM(p) && k < 16 && n < max && frRead(fr, p + 8 * k, 2); k++) out[n++] = frRead(fr, p + 8 * k + 4, 4);
    }
    return n;
}

int frScriptTrainer(FR *fr, uint32_t script) {
    uint32_t a = fr->trainers ? scriptReach(fr, script, 0x5C) : 0;
    int id = a ? frRead(fr, a + 2, 2) : -1;
    return a && frRead(fr, a + 1, 1) <= 9 && id > 0 && id < 743 && frRead(fr, fr->trainers + 40 * id + 4, 1) != 0xFF ? id : -1;
}

bool frScriptGives(FR *fr, uint32_t script) { return scriptReach(fr, script, 0x79) != 0; }

bool frScriptCalls(FR *fr, uint32_t script, uint32_t routine) {
    return routine && scriptRun(fr, script, ^bool(uint32_t a, int op) { return op == 0x04 && (uint32_t)frRead(fr, a + 1, 4) == routine; }) != 0;
}

int frScriptWild(FR *fr, uint32_t script, int *level) {
    uint32_t a = scriptReach(fr, script, 0xB6); /* setwildbattle species level item */
    if (level) *level = a ? frRead(fr, a + 3, 1) : 0;
    return a ? frRead(fr, a + 1, 2) : 0;
}

/* gTrainers: 40 bytes each, the class at 1, the name at 4, doubleBattle at 0x18; gTrainerClassNames: 13 bytes each. */
bool frTrainerDouble(FR *fr, int id) { return fr->trainers && id > 0 && id < 743 && frRead(fr, fr->trainers + 40 * id + 0x18, 1); }

void frTrainerName(FR *fr, int id, char out[32]) {
    char cls[16] = "", name[16] = "";
    if (fr->trainers && id > 0 && id < 743) {
        decode(fr, fr->trainerClassNames + 13 * frRead(fr, fr->trainers + 40 * id + 1, 1), 12, cls);
        decode(fr, fr->trainers + 40 * id + 4, 11, name);
    }
    snprintf(out, 32, "%s%s%s", cls, cls[0] ? " " : "", name);
}

/* A trainer's party: the count at 32 and a pointer at 36 into entries of iv, level and species (u16 each), 8 bytes
   apiece, or 16 with custom moves (party flag bit 0). */
int frTrainerParty(FR *fr, int id, int species[6], int levels[6]) {
    if (!fr->trainers || id <= 0 || id >= 743) return 0;
    uint32_t t = fr->trainers + 40 * id, party = frRead(fr, t + 36, 4);
    int n = frRead(fr, t + 32, 1), size = frRead(fr, t, 1) & 1 ? 16 : 8;
    if (!inROM(party) || n > 6) return 0;
    for (int i = 0; i < n; i++) levels[i] = frRead(fr, party + size * i + 2, 2), species[i] = frRead(fr, party + size * i + 4, 2);
    return n;
}

bool frTrainerBeaten(FR *fr, int id) { return id > 0 && frFlag(fr, 0x500 + id); } /* TRAINER_FLAGS_START */

/* gSpeciesInfo: 28 bytes each: base HP, Attack, Defense, Speed, Sp. Atk, Sp. Def, the two types, then the growth
   rate at 19, the abilities at 22. */
bool frSpeciesInfo(FR *fr, int species, FRSpecies *out) {
    memset(out, 0, sizeof *out);
    if (!fr->speciesInfo || species <= 0 || species >= 412) return false;
    uint32_t a = fr->speciesInfo + 28 * species;
    int *stats[6] = {&out->hp, &out->attack, &out->defense, &out->speed, &out->spAttack, &out->spDefense};
    for (int i = 0; i < 6; i++) *stats[i] = frRead(fr, a + i, 1);
    out->types[0] = frRead(fr, a + 6, 1), out->types[1] = frRead(fr, a + 7, 1);
    out->growth = frRead(fr, a + 19, 1), out->catchRate = frRead(fr, a + 8, 1), out->expYield = frRead(fr, a + 9, 1);
    out->abilities[0] = frRead(fr, a + 22, 1), out->abilities[1] = frRead(fr, a + 23, 1);
    return out->hp > 0;
}

/* gPokedexEntries: 36 bytes each by national number, the weight (u16) at 14. */
int frWeight(FR *fr, int species) {
    uint32_t entries = frSym(fr, "gPokedexEntries");
    int national = frNational(fr, species);
    return entries && national > 0 && national <= 386 ? frRead(fr, entries + 36 * national + 14, 2) : 0;
}

bool frMoveInfo(FR *fr, int move, FRMove *out) {
    memset(out, 0, sizeof *out);
    if (!fr->moveData || move <= 0 || move > 354) return false;
    uint32_t a = fr->moveData + 12 * move;
    out->effect = frRead(fr, a, 1), out->power = frRead(fr, a + 1, 1), out->type = frRead(fr, a + 2, 1);
    out->accuracy = frRead(fr, a + 3, 1), out->pp = frRead(fr, a + 4, 1), out->priority = (int8_t)frRead(fr, a + 7, 1);
    decode(fr, fr->moveNames + 13 * move, 12, out->name);
    return true;
}

/* sTMHMLearnsets: 8 bytes per species, a bit per TM then HM. */
bool frCanLearnTM(FR *fr, int species, int tm) {
    return fr->tmhm && species > 0 && species < 412 && tm >= 0 && tm < 64 && frRead(fr, fr->tmhm + 8 * species + tm / 8, 1) >> (tm % 8) & 1;
}

/* gLevelUpLearnsets: a pointer per species to u16s of level << 9 | move, ending in 0xFFFF. */
int frLearnset(FR *fr, int species, int moves[], int levels[], int max) {
    if (!fr->learnsets || species <= 0 || species >= 412) return 0;
    uint32_t list = frRead(fr, fr->learnsets + 4 * species, 4);
    int n = 0;
    for (int i = 0; inROM(list) && n < max && i < 64; i++) {
        int entry = frRead(fr, list + 2 * i, 2);
        if (entry == 0xFFFF) break;
        moves[n] = entry & 0x1FF, levels[n++] = entry >> 9;
    }
    return n;
}

/* gEvolutionTable: 5 of {method, parameter, target, padding} per species; methods 4 and 8-14 go by level. */
int frEvolution(FR *fr, int species, int *into) {
    for (int i = 0; fr->evolutions && species > 0 && species < 412 && i < 5; i++) {
        uint32_t e = fr->evolutions + 40 * species + 8 * i;
        int method = frRead(fr, e, 2);
        if (method == 4 || (method >= 8 && method <= 14)) return *into = frRead(fr, e + 4, 2), frRead(fr, e + 2, 2);
    }
    return 0;
}

/* Task_EvolutionScene's data: [1] the species before, [2] after, [3] bit 0 B can stop it, [10] the party slot. */
bool frEvolvingMon(FR *fr, int *species, int *into, int *slot, bool *canStop) {
    static _Thread_local FR *at;
    static _Thread_local uint32_t task;
    if (at != fr) at = fr, task = frSym(fr, "Task_EvolutionScene");
    int i = task ? findTask(fr, task) : -1;
    if (i < 0) return false;
    uint32_t data = fr->tasks + 0x28 * i + 8;
    if (species) *species = (int16_t)frRead(fr, data + 2, 2);
    if (into) *into = (int16_t)frRead(fr, data + 4, 2);
    if (canStop) *canStop = frRead(fr, data + 6, 2) & 1;
    if (slot) *slot = (int16_t)frRead(fr, data + 20, 2);
    return true;
}

/* A giver's object hidden by its flag: the person on that map with that script, and the flag they go by (a Poké Ball taken: Celadon's
   Eevee, flag 0x57, which the script never checks, so it "gives" for good by its own flags). False if it has no flag or isn't there. */
bool frGiverHidden(FR *fr, int map, uint32_t script) {
    static _Thread_local struct { FR *fr; int map; uint32_t script; int flag; bool seen; } cache[24];
    static _Thread_local int next;
    static _Thread_local FRMap m;
    for (int i = 0; i < 24; i++)
        if (cache[i].seen && cache[i].fr == fr && cache[i].map == map && cache[i].script == script) return cache[i].flag > 0 && frFlag(fr, cache[i].flag);
    int flag = 0;
    if (script && frMapAt(fr, map >> 8, map & 255, &m))
        for (int i = 0; i < m.templateCount; i++)
            if (m.templates[i].script == script) {
                flag = m.templates[i].flag;
                break;
            }
    cache[next++ % 24] = (typeof(cache[0])){fr, map, script, flag, true};
    return flag > 0 && frFlag(fr, flag);
}

/* The evolution scene's learner (a party slot) and the move it's learning (gMoveToLearn), -1 outside the scene. */
int frEvolutionLearner(FR *fr, int *move) {
    int slot = -1;
    if (!frEvolvingMon(fr, NULL, NULL, &slot, NULL)) return -1;
    *move = frRead(fr, fr->moveToLearn, 2);
    return slot;
}

/* Task_EvolutionScene's state (data[0]): B stops the evolution only in state 8, the cycling of the two sprites, and not after it. */
int frEvolutionState(FR *fr) {
    static _Thread_local FR *at;
    static _Thread_local uint32_t task;
    if (at != fr) at = fr, task = frSym(fr, "Task_EvolutionScene");
    int i = task ? findTask(fr, task) : -1;
    return i < 0 ? -1 : (int16_t)frRead(fr, fr->tasks + 0x28 * i + 8, 2);
}

uint32_t frExperience(FR *fr, int growth, int level) { /* gExperienceTables[growth][level] */
    return fr->experience && growth >= 0 && growth < 6 && level >= 0 && level <= 100 ? frRead(fr, fr->experience + 4 * (101 * growth + level), 4) : 0;
}

/* gPokemonStoragePtr: the box it opens on, then 14 boxes of 30 BoxPokemon (80 bytes, the first 80 of a party one). */
int frBox(FR *fr) { return frRead(fr, frRead(fr, fr->storage, 4), 1); }

/* sChooseBoxMenu (depositing: which box to put it in): its curBox at 0x244. */
int frChosenBox(FR *fr) {
    uint32_t menu = frRead(fr, frSym(fr, "sChooseBoxMenu"), 4);
    return menu ? frRead(fr, menu + 0x244, 1) : -1;
}

bool frStoredShiny(FR *fr, int box, int slot) {
    uint32_t storage = frRead(fr, fr->storage, 4);
    if (!inRAM(storage) || box < 0 || box >= 14 || slot < 0 || slot >= 30) return false;
    uint32_t mon = storage + 4 + 80 * (30 * box + slot);
    return frShiny(frRead(fr, mon, 4), frRead(fr, mon + 4, 4));
}

void frBoxCounts(FR *fr, int counts[14]) {
    uint32_t storage = frRead(fr, fr->storage, 4);
    memset(counts, 0, 14 * sizeof *counts);
    if (!inRAM(storage)) return;
    for (int box = 0; box < 14; box++)
        for (int slot = 0; slot < 30; slot++) {
            uint32_t mon = storage + 4 + 80 * (30 * box + slot);
            if (frRead(fr, mon, 4) && (frRead(fr, mon + 19, 1) & 2)) counts[box]++; /* (an egg takes a place: frStored skips it) */
        }
}

int frStored(FR *fr, FRStored *out, int max) {
    uint32_t storage = frRead(fr, fr->storage, 4);
    int n = 0;
    if (!inRAM(storage)) return 0;
    for (int box = 0; box < 14; box++)
        for (int slot = 0; slot < 30 && n < max; slot++) {
            uint32_t mon = storage + 4 + 80 * (30 * box + slot);
            if (!frRead(fr, mon, 4) || !(frRead(fr, mon + 19, 1) & 2)) continue; /* no one there (flags at 19: bit 1, has a species) */
            FRStored *o = &out[n];
            memset(o, 0, sizeof *o);
            o->box = box, o->slot = slot;
            o->speciesId = speciesOf(fr, mon);
            if (o->speciesId <= 0 || o->speciesId >= 412 || substruct(fr, mon, 'M', 4) >> 30 & 1) continue; /* an egg */
            decode(fr, fr->speciesNames + o->speciesId * NAME_SIZE, NAME_SIZE - 1, o->species);
            FRSpecies sp;
            frSpeciesInfo(fr, o->speciesId, &sp);
            uint32_t exp = substruct(fr, mon, 'G', 4);
            o->level = 1;
            while (o->level < 100 && frExperience(fr, sp.growth, o->level + 1) <= exp) o->level++;
            movesOf(fr, mon, o->moves);
            n++;
        }
    return n;
}

/* A party entry: iv (0-255) and level at 2, species at 4, then (with the custom moves flag) a held item and moves. A
   trainer's Pokémon without its own moves know the last four they'd have learned by that level. */
int frTrainerTeam(FR *fr, int id, FRTrainerMon out[6]) {
    if (!fr->trainers || id <= 0 || id >= 743) return 0;
    uint32_t t = fr->trainers + 40 * id, party = frRead(fr, t + 36, 4);
    int flags = frRead(fr, t, 1), n = frRead(fr, t + 32, 1), size = flags & 1 ? 16 : 8;
    if (!inROM(party) || n > 6) return 0;
    for (int i = 0; i < n; i++) {
        uint32_t e = party + size * i;
        FRTrainerMon *m = &out[i];
        memset(m, 0, sizeof *m);
        m->iv = frRead(fr, e, 2) * 31 / 255, m->level = frRead(fr, e + 2, 1), m->species = frRead(fr, e + 4, 2);
        if (flags & 1) {
            for (int k = 0; k < 4; k++) m->moves[k] = frRead(fr, e + (flags & 2 ? 8 : 6) + 2 * k, 2);
            continue;
        }
        int moves[64], levels[64], count = frLearnset(fr, m->species, moves, levels, 64), known = 0;
        for (int k = 0; k < count && levels[k] <= m->level; k++) {
            bool has = false;
            for (int j = 0; j < known; j++) has |= m->moves[j] == moves[k];
            if (has) continue;
            if (known == 4) memmove(m->moves, m->moves + 1, 3 * sizeof *m->moves), known = 3;
            m->moves[known++] = moves[k];
        }
    }
    return n;
}

int frTrainerItems(FR *fr, int id, int items[4]) { /* the items a trainer uses in battle, at 16 */
    int n = 0;
    for (int i = 0; fr->trainers && id > 0 && id < 743 && i < 4; i++)
        if ((items[n] = frRead(fr, fr->trainers + 40 * id + 16 + 2 * i, 2))) n++;
    return n;
}

void frMenuCursor(FR *fr, int *cursor, int *count) {
    *cursor = (int8_t)frRead(fr, fr->menu + 2, 1);
    *count = (int8_t)frRead(fr, fr->menu + 4, 1) + 1;
}

/* Which of the menus the bot works through is up, by the task running it, and where its cursor is. sMenu (menu.c's):
   left, top, then the cursor at 2 and the last row at 4. sPartyMenuInternal: the actions at 15, their count at 23. */
int frMenu(FR *fr, FRMenu *out) {
    memset(out, 0, sizeof *out);
    if (findTask(fr, fr->menuTasks[FR_MENU_OPTIONS]) >= 0) out->menu = FR_MENU_OPTIONS; /* (first: it's up over the field's own) */
    for (int m = FR_MENU_START; m <= FR_MENU_REPLACE_MOVE && !out->menu; m++)
        if (findTask(fr, fr->menuTasks[m]) >= 0) out->menu = m;
    out->cursor = (int8_t)frRead(fr, fr->menu + 2, 1);
    out->count = (int8_t)frRead(fr, fr->menu + 4, 1) + 1;
    if (out->menu == FR_MENU_START) {
        out->cursor = frRead(fr, fr->startCursor, 1);
        out->count = frRead(fr, fr->startCount, 1);
        for (int i = 0; i < out->count && i < 9; i++) out->items[i] = frRead(fr, fr->startOrder + i, 1);
    } else if (out->menu == FR_MENU_OPTIONS) { /* sOptionMenuPtr's struct: the settings as u16s (option[7]), then the cursor row */
        uint32_t menu = frRead(fr, fr->optionMenu, 4);
        out->count = inRAM(menu) ? 7 : 0; /* (none: its struct isn't made yet, or is freed) */
        if (inRAM(menu)) {
            out->cursor = frRead(fr, menu + 14, 2);
            for (int i = 0; i < 6; i++) out->items[i] = frRead(fr, menu + 2 * i, 2);
        }
    } else if (out->menu == FR_MENU_PARTY) { /* gPartyMenu.action 8: SWITCH picked, choosing where to with slotId2 */
        out->switching = frRead(fr, fr->partyMenu + 11, 1) == 8;
        out->cursor = out->switching ? (int8_t)frRead(fr, fr->partyMenu + 10, 1) : frPartyCursor(fr);
    } else if (out->menu == FR_MENU_PARTY_ACTIONS) {
        uint32_t internal = frRead(fr, fr->partyInternal, 4);
        out->count = inRAM(internal) ? frRead(fr, internal + 23, 1) : 0;
        for (int i = 0; i < out->count && i < 9; i++) out->items[i] = frRead(fr, internal + 15 + i, 1);
    } else if (out->menu == FR_MENU_BOXES) {
        out->area = frRead(fr, fr->boxArea, 1);
        out->cursor = frRead(fr, fr->boxSlot, 1);
    } else if (out->menu == FR_MENU_FORGET_MOVE)
        out->cursor = frRead(fr, fr->forgetCursor, 1);
    else if (out->menu == FR_MENU_TM_CASE) { /* a ListMenu in its task's data: the template (24 bytes), then the scroll and the row */
        int list = findTask(fr, fr->listMenuTask);
        uint32_t data = fr->tasks + 0x28 * list + 8;
        out->cursor = list >= 0 ? frRead(fr, data + 24, 2) + frRead(fr, data + 26, 2) : 0;
    }
    uint32_t screen = frRead(fr, fr->main + 4, 4) & ~1u; /* the party screen, opening or up, whatever it's doing */
    if (screen == fr->partyMenuCallback || screen == fr->partyMenuInit || out->menu == FR_MENU_PARTY || out->menu == FR_MENU_PARTY_ACTIONS)
        out->battle = (frRead(fr, fr->partyMenu + 8, 1) & 15) == 1; /* gPartyMenu.menuType: PARTY_MENU_TYPE_IN_BATTLE */
    return out->menu;
}

int frOpponent(FR *fr) { return frRead(fr, fr->opponent, 2); }

/* An item ball runs finditem: setorcopyvar (0x1A) VAR_0x8000 (00 80), the item. */
int frScriptItem(FR *fr, uint32_t script) {
    if (!inROM(script) || frRead(fr, script, 1) != 0x1A || frRead(fr, script + 1, 2) != 0x8000) return -1;
    return frRead(fr, script + 3, 2);
}

void frItemName(FR *fr, int item, char out[16]) {
    out[0] = 0;
    if (fr->items && item > 0 && item < 375) decode(fr, fr->items + 44 * item, 13, out);
}

void frSeed(FR *fr, uint32_t seed) { frWrite(fr, fr->rng, seed, 4); }

int frPartyCursor(FR *fr) { return (int8_t)frRead(fr, fr->partyMenu + 9, 1); } /* gPartyMenu.slotId, after two pointers and a bitfield */

bool frBootNewGame(FR *fr, int maxFrames, int wait, const char *name, void (*each)(FR *, void *), void *context) {
    uint8_t *blank = malloc(0x20000); /* the cartridge's flash, wiped: no save, so the main menu starts with NEW GAME */
    memset(blank, 0xFF, 0x20000);
    fr->core->savedataRestore(fr->core, blank, 0x20000, true);
    free(blank);
    fr->core->reset(fr->core);
    uint32_t rival = frSym(fr, "Task_OakSpeech_HandleRivalNameInput");
    long start = fr->frames;
    bool named = false;
    for (int tap = 0; fr->frames - start < maxFrames; tap++) {
        FRState s;
        frState(fr, &s);
        if (s.overworld) {
            frTap(fr, FR_B); /* closes the start menu if a START press landed on arrival */
            frRun(fr, 0, 60);
            return true;
        }
        if (s.naming && !named) { /* the keyboard (capitals, the cursor on A): each letter, the wait, then START to OK and A */
            static const char *ROWS[4] = {"ABCDEF .", "GHIJKL ,", "MNOPQRS", "TUVWXYZ"};
            frRun(fr, 0, 60);
            for (int x = 0, y = 0; name && *name; name++)
                for (int row = 0; row < 4; row++) {
                    const char *at = strchr(ROWS[row], *name);
                    if (!at || *name == ' ') continue;
                    for (; y != row; y += y < row ? 1 : -1) frTap(fr, y < row ? FR_DOWN : FR_UP);
                    for (; x != at - ROWS[row]; x += x < at - ROWS[row] ? 1 : -1) frTap(fr, x < at - ROWS[row] ? FR_RIGHT : FR_LEFT);
                    frTap(fr, FR_A);
                    break;
                }
            frRun(fr, 0, wait);
            frTap(fr, FR_START), frTap(fr, FR_A);
            named = true;
        } else if (findTask(fr, rival) >= 0) { /* the rival's: the first of the game's own names, under NEW NAME */
            int cursor, count;
            frMenuCursor(fr, &cursor, &count);
            frTap(fr, cursor < 1 ? FR_DOWN : FR_A);
        } else /* A gets through the title, menus and Oak's speech; START would jump a naming keyboard to OK */
            frTap(fr, tap % 16 == 15 ? FR_START : FR_A);
        if (each) each(fr, context);
    }
    return false;
}

bool frSaveState(FR *fr, const char *path) {
    struct VFile *vf = VFileOpen(path, O_CREAT | O_TRUNC | O_RDWR);
    if (!vf) return false;
    bool ok = mCoreSaveStateNamed(fr->core, vf, SAVESTATE_SAVEDATA | SAVESTATE_RTC);
    vf->close(vf);
    return ok;
}

void *frStateBytes(FR *fr, size_t *size) {
    struct VFile *vf = VFileMemChunk(NULL, 0);
    if (!vf) return NULL;
    void *data = NULL;
    if (mCoreSaveStateNamed(fr->core, vf, SAVESTATE_SAVEDATA | SAVESTATE_RTC) && (*size = vf->size(vf)) && (data = malloc(*size))) {
        vf->seek(vf, 0, SEEK_SET);
        if (vf->read(vf, data, *size) != (ssize_t)*size) free(data), data = NULL;
    }
    vf->close(vf);
    return data;
}

bool frLoadState(FR *fr, const char *path) {
    struct VFile *vf = VFileOpen(path, O_RDONLY);
    if (!vf) return false;
    bool ok = mCoreLoadStateNamed(fr->core, vf, SAVESTATE_SAVEDATA | SAVESTATE_RTC);
    vf->close(vf);
    return ok;
}

#pragma mark Pictures

/* The screen, scaled up with hard pixel edges. mGBA's 32-bit pixels are R, G, B, unused. */
static CGImageRef screen(FR *fr, int scale) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef data = CGDataProviderCreateWithData(NULL, fr->video, WIDTH * HEIGHT * 4, NULL);
    CGImageRef raw = CGImageCreate(WIDTH, HEIGHT, 8, 32, WIDTH * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipLast, data, NULL, false, kCGRenderingIntentDefault);
    CGContextRef ctx = CGBitmapContextCreate(NULL, WIDTH * scale, HEIGHT * scale, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
    CGContextDrawImage(ctx, CGRectMake(0, 0, WIDTH * scale, HEIGHT * scale), raw);
    CGImageRef image = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    CGImageRelease(raw);
    CGDataProviderRelease(data);
    CGColorSpaceRelease(cs);
    return image;
}

static CGImageDestinationRef destination(const char *path, CFStringRef type, size_t count) {
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
    CGImageDestinationRef d = CGImageDestinationCreateWithURL(url, type, count, NULL);
    CFRelease(url);
    return d;
}

bool frScreenshot(FR *fr, const char *path) {
    CGImageDestinationRef d = destination(path, CFSTR("public.png"), 1);
    if (!d) return false;
    CGImageRef image = screen(fr, 2);
    CGImageDestinationAddImage(d, image, NULL);
    bool ok = CGImageDestinationFinalize(d);
    CGImageRelease(image);
    CFRelease(d);
    return ok;
}

struct FRGif {
    char *path;
    int scale;
    CFMutableArrayRef frames, delays;
};

FRGif *frGifOpen(const char *path, int scale) {
    FRGif *g = calloc(1, sizeof *g);
    g->path = strdup(path);
    g->scale = scale;
    g->frames = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    g->delays = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    return g;
}

void frGifAdd(FRGif *g, FR *fr, double delay) {
    CGImageRef image = screen(fr, g->scale);
    CFArrayAppendValue(g->frames, image);
    CGImageRelease(image);
    CFNumberRef d = CFNumberCreate(NULL, kCFNumberDoubleType, &delay);
    CFArrayAppendValue(g->delays, d);
    CFRelease(d);
}

/* Written all at once at the end, since a GIF needs its frame count up front. */
bool frGifClose(FRGif *g) {
    CFIndex n = CFArrayGetCount(g->frames);
    CGImageDestinationRef d = n ? destination(g->path, CFSTR("com.compuserve.gif"), (size_t)n) : NULL;
    bool ok = false;
    if (d) {
        int forever = 0;
        CFNumberRef loop = CFNumberCreate(NULL, kCFNumberIntType, &forever);
        const void *lk[] = {kCGImagePropertyGIFLoopCount}, *lv[] = {loop};
        CFDictionaryRef gifLoop = CFDictionaryCreate(NULL, lk, lv, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const void *fk[] = {kCGImagePropertyGIFDictionary}, *fv[] = {gifLoop};
        CFDictionaryRef fileProps = CFDictionaryCreate(NULL, fk, fv, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CGImageDestinationSetProperties(d, fileProps);
        for (CFIndex i = 0; i < n; i++) {
            const void *dk[] = {kCGImagePropertyGIFDelayTime}, *dv[] = {CFArrayGetValueAtIndex(g->delays, i)};
            CFDictionaryRef gifDelay = CFDictionaryCreate(NULL, dk, dv, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            const void *pk[] = {kCGImagePropertyGIFDictionary}, *pv[] = {gifDelay};
            CFDictionaryRef props = CFDictionaryCreate(NULL, pk, pv, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            CGImageDestinationAddImage(d, (CGImageRef)CFArrayGetValueAtIndex(g->frames, i), props);
            CFRelease(props);
            CFRelease(gifDelay);
        }
        ok = CGImageDestinationFinalize(d);
        CFRelease(fileProps);
        CFRelease(gifLoop);
        CFRelease(loop);
        CFRelease(d);
    }
    CFRelease(g->frames);
    CFRelease(g->delays);
    free(g->path);
    free(g);
    return ok;
}

/* For the stats recorder. */

/* SaveBlock1.gameStats, at 0x1200: u32s, each XORed with the encryption key. */
uint32_t frGameStat(FR *fr, int stat) {
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    return stat >= 0 && stat < 52 && inRAM(sb1) ? frRead(fr, sb1 + 0x1200 + 4 * stat, 4) ^ encryptionKey(fr) : 0;
}

int frMapNow(FR *fr, int *x, int *y) {
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    if (!inRAM(sb1)) return -1;
    if (x) *x = (int16_t)frRead(fr, sb1, 2);
    if (y) *y = (int16_t)frRead(fr, sb1 + 2, 2);
    return frRead(fr, sb1 + 4, 1) << 8 | frRead(fr, sb1 + 5, 1);
}

int frScreen(FR *fr) {
    uint32_t callback2 = frRead(fr, fr->main + 4, 4) & ~1u;
    return callback2 == fr->overworld ? FR_SCREEN_FIELD : callback2 == fr->battle ? FR_SCREEN_BATTLE : callback2 == fr->evolutionCallback
           ? FR_SCREEN_EVOLVING : callback2 == fr->whiteoutCallback ? FR_SCREEN_WHITEOUT : FR_SCREEN_OTHER;
}

int frBattleOutcome(FR *fr) { return frRead(fr, fr->outcome, 1); }

uint32_t frPlaySeconds(FR *fr) {
    uint32_t sb2 = frRead(fr, fr->saveBlock2, 4);
    return inRAM(sb2) ? frRead(fr, sb2 + 0xE, 2) * 3600 + frRead(fr, sb2 + 0x10, 1) * 60 + frRead(fr, sb2 + 0x11, 1) : 0;
}

uint32_t frTrainerIdNumber(FR *fr) { /* SaveBlock2.playerTrainerId, after the name and gender */
    uint32_t sb2 = frRead(fr, fr->saveBlock2, 4);
    return inRAM(sb2) ? frRead(fr, sb2 + 0xA, 4) : 0;
}

void frDexFlags(FR *fr, uint8_t owned[49], uint8_t seen[49]) {
    uint32_t sb2 = frRead(fr, fr->saveBlock2, 4);
    for (int i = 0; i < 49; i++) owned[i] = inRAM(sb2) ? frRead(fr, sb2 + 0x28 + i, 1) : 0, seen[i] = inRAM(sb2) ? frRead(fr, sb2 + 0x5C + i, 1) : 0;
}

int frBagCounts(FR *fr, uint16_t counts[400]) {
    memset(counts, 0, 400 * sizeof *counts);
    uint32_t key = encryptionKey(fr) & 0xFFFF;
    int total = 0;
    for (int p = 0; fr->bagPockets && p < 5; p++) {
        uint32_t slots = frRead(fr, fr->bagPockets + 8 * p, 4);
        int capacity = frRead(fr, fr->bagPockets + 8 * p + 4, 1);
        for (int i = 0; inRAM(slots) && i < capacity; i++) {
            uint32_t slot = frRead(fr, slots + 4 * i, 4), item = slot & 0xFFFF, n = (slot >> 16 ^ key) & 0xFFFF;
            if (item && item < 400 && n < 1000) counts[item] += n, total += n;
        }
    }
    return total;
}

int frItemPocket(FR *fr, int item) { return fr->items && item > 0 && item < 375 ? frRead(fr, fr->items + 44 * item + 26, 1) : 0; }

/* The 80 bytes every Pokémon has (a party one's level and HP follow, at 84): misc (M) has its met location at 1, then
   its origins: met level in bits 0-6, the ball in bits 11-14; the egg flag is bit 30 of the word after. False if its
   checksum (at 28, the sum of the decrypted substructures' halfwords) is off: read while the game was moving it. */
static bool readData(FR *fr, uint32_t mon, bool party, FRMonData *d) {
    memset(d, 0, sizeof *d);
    uint32_t key = frRead(fr, mon, 4) ^ frRead(fr, mon + 4, 4);
    uint16_t sum = 0;
    for (int i = 0; i < 12; i++) {
        uint32_t word = frRead(fr, mon + 32 + 4 * i, 4) ^ key;
        sum += (word & 0xFFFF) + (word >> 16);
    }
    if (sum != frRead(fr, mon + 28, 2)) return false;
    d->personality = frRead(fr, mon, 4), d->otId = frRead(fr, mon + 4, 4);
    decode(fr, mon + 8, 10, d->nickname);
    uint32_t growth = substruct(fr, mon, 'G', 0), misc = substruct(fr, mon, 'M', 0);
    d->speciesId = growth & 0xFFFF, d->item = growth >> 16;
    d->exp = substruct(fr, mon, 'G', 4);
    d->metLocation = misc >> 8 & 0xFF, d->metLevel = misc >> 16 & 0x7F, d->ball = misc >> 27 & 0xF;
    d->egg = substruct(fr, mon, 'M', 4) >> 30 & 1;
    d->friendship = substruct(fr, mon, 'G', 8) >> 8 & 0xFF; /* (PP bonuses, then friendship: an egg's cycles left) */
    movesOf(fr, mon, d->moves);
    if (party) d->level = frRead(fr, mon + 84, 1), d->hp = frRead(fr, mon + 86, 2), d->maxHp = frRead(fr, mon + 88, 2);
    return true;
}

bool frPartyData(FR *fr, int slot, FRMonData *out) {
    if (slot < 0 || slot >= 6 || slot >= (int)frRead(fr, fr->partyCount, 1)) return false;
    return readData(fr, fr->party + slot * MON_SIZE, true, out) && out->speciesId > 0 && out->speciesId < 440;
}

bool frEnemyData(FR *fr, int slot, FRMonData *out) {
    if (slot < 0 || slot >= 6) return false;
    return readData(fr, fr->enemyParty + slot * MON_SIZE, true, out) && out->speciesId > 0 && out->speciesId < 440 && out->maxHp;
}

int frStoredData(FR *fr, FRMonData *out, int max) {
    uint32_t storage = frRead(fr, fr->storage, 4);
    int n = 0;
    for (int i = 0; inRAM(storage) && i < 14 * 30 && n < max; i++) {
        uint32_t mon = storage + 4 + 80 * i;
        if (!frRead(fr, mon, 4) || !(frRead(fr, mon + 19, 1) & 2)) continue; /* no one there */
        FRSpecies sp;
        if (!readData(fr, mon, false, &out[n]) || out[n].egg || out[n].speciesId <= 0 || out[n].speciesId >= 412 || !frSpeciesInfo(fr, out[n].speciesId, &sp)) continue;
        int lo = 1, hi = 100; /* the highest level its EXP has reached */
        while (lo < hi) {
            int mid = (lo + hi + 1) / 2;
            if (frExperience(fr, sp.growth, mid) <= out[n].exp) lo = mid;
            else hi = mid - 1;
        }
        out[n++].level = lo;
    }
    return n;
}

/* SaveBlock1.daycare, at 0x2F80 (GetDaycareState's): two of {an 80-byte box Pokémon, its mail, steps (a u32 at 0x88)}, 0x8C
   bytes each. The egg waiting: FLAG_PENDING_DAYCARE_EGG, the flag Four Island's script checks to move the old man (0x266). */
bool frDaycare(FR *fr, FRDaycare *out) {
    memset(out, 0, sizeof *out);
    uint32_t sb1 = frRead(fr, fr->saveBlock1, 4);
    if (!inRAM(sb1)) return false;
    for (int i = 0; i < 2; i++) {
        uint32_t mon = sb1 + 0x2F80 + 0x8C * i;
        if (!frRead(fr, mon, 4) || !(frRead(fr, mon + 19, 1) & 2)) continue; /* no one there (flags at 19: bit 1, has a species) */
        out->species[i] = speciesOf(fr, mon), out->personality[i] = frRead(fr, mon, 4), out->steps[i] = frRead(fr, mon + 0x88, 4);
        FRSpecies sp; /* (GetLevelAfterDaycareSteps: its EXP and the steps; the fee counts the levels between) */
        uint32_t exp = substruct(fr, mon, 'G', 4);
        int before = 1, after;
        if (out->species[i] < 412 && frSpeciesInfo(fr, out->species[i], &sp)) {
            while (before < 100 && frExperience(fr, sp.growth, before + 1) <= exp) before++;
            for (after = before; after < 100 && frExperience(fr, sp.growth, after + 1) <= exp + out->steps[i];) after++;
            out->level[i] = after, out->fee[i] = 100 + 100 * (after - before);
        }
    }
    static _Thread_local FR *at;
    static _Thread_local int flag;
    if (at != fr) { /* checkflag (0x2B) is the script's first command */
        uint32_t script = frSym(fr, "FourIsland_EventScript_TrySetDayCareManPos");
        at = fr, flag = script && frRead(fr, script, 1) == 0x2B ? (int)frRead(fr, script + 1, 2) : 0x266;
    }
    out->egg = frFlag(fr, flag);
    return true;
}

/* Task_YesNoMenu_HandleInput up: msgbox's text is loadword 0's, sGlobalScriptContext.data[0] (after the stack depth, the
   native and script pointers, 20 on the stack and the command table's two ends: 0x64), which Std_MsgboxYesNo's message
   shows. */
uint32_t frYesNoText(FR *fr) {
    static _Thread_local FR *at;
    static _Thread_local uint32_t task, context;
    if (at != fr) at = fr, task = frSym(fr, "Task_YesNoMenu_HandleInput"), context = frSym(fr, "sGlobalScriptContext");
    return task && context && findTask(fr, task) >= 0 ? frRead(fr, context + 0x64, 4) : 0;
}

/* A ListMenu keeps itself in its task's data (ListMenuDummyTask's): the template (24 bytes), then the scroll and the row. */
int frListRow(FR *fr) {
    int list = findTask(fr, fr->listMenuTask);
    if (list < 0) return -1;
    uint32_t data = fr->tasks + 0x28 * list + 8;
    return frRead(fr, data + 24, 2) + frRead(fr, data + 26, 2);
}

void frMapSectionName(FR *fr, int section, char out[24]) {
    out[0] = 0;
    if (section == 0xFE) snprintf(out, 24, "IN-GAME TRADE");
    else if (section == 0xFD) snprintf(out, 24, "AN EGG");
    else if (section == 0xFF) snprintf(out, 24, "FATEFUL ENCOUNTER");
    else if (fr->mapNames && section >= 0x58 && section < 0x58 + 109) decode(fr, frRead(fr, fr->mapNames + 4 * (section - 0x58), 4), 20, out);
}

int frBattlerHp(FR *fr, int battler) { return frRead(fr, fr->battleMons + 0x58 * battler + 0x28, 2); }
int frBattlerSpecies(FR *fr, int battler, int *level) {
    if (level) *level = frRead(fr, fr->battleMons + 0x58 * battler + 0x2A, 1);
    return frRead(fr, fr->battleMons + 0x58 * battler, 2);
}

void frPartyHp(FR *fr, int *hp, int *maxHp) {
    *hp = *maxHp = 0;
    for (int i = 0, n = frRead(fr, fr->partyCount, 1); i < n && i < 6; i++) {
        uint32_t both = frRead(fr, fr->party + i * MON_SIZE + 86, 4);
        *hp += both & 0xFFFF, *maxHp += both >> 16;
    }
}

int frBattlerSlot(FR *fr, int battler) { return frRead(fr, fr->battlerParty + 2 * battler, 2); }
int frBattleAttacker(FR *fr) { return frRead(fr, fr->attacker, 1); }
int frBattleTurns(FR *fr) { return frRead(fr, fr->battleResults + 0x13, 1); } /* gBattleResults.battleTurnCounter */

/* BattleScript_PrintFailedToRunString: printfromtable, waitmessage, end2 (9 bytes); the script pointer sits in it while
   the message is up. */
bool frRunFailed(FR *fr) {
    uint32_t at = frRead(fr, fr->scriptInstr, 4);
    return fr->failedToRun && at >= fr->failedToRun && at < fr->failedToRun + 9;
}
