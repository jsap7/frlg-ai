// bot.h: a scripted player for FireRed, deciding one frame at a time: from power-on to a starter, and on through
// the rival's battle. It reads the map and battles from memory and plans its own routes and moves, so it doesn't
// depend on a recorded button sequence.
#pragma once
#include "dex.h"
#include "fr.h"
#include "frontier.h"
#include "team.h"

enum { BOT_BULBASAUR, BOT_SQUIRTLE, BOT_CHARMANDER };
enum { BOT_GET_STARTER, BOT_BEAT_RIVAL, BOT_REACH_VIRIDIAN, BOT_DELIVER_PARCEL, BOT_CATCH, BOT_BEAT_BROCK, BOT_PLAY };
/* where it stops; each goes through the ones before up to the Parcel. BOT_CATCH then hunts for Pokémon you don't have
   yet; BOT_BEAT_BROCK trains its lead and takes on the Pewter Gym; BOT_PLAY clears everything it can reach (item balls,
   trainers, Pokémon to catch) before each next gym, Brock then Misty */
enum { BOT_STORY, BOT_TRAVEL, BOT_HUNT, BOT_TRAIN, BOT_HEAL, BOT_SHOP, BOT_GYM, BOT_BATTLE, BOT_CATCHING, BOT_SCENE, BOT_EVOLVE, BOT_ITEM, BOT_TRAINER,
       BOT_TEAM, BOT_TRADE, BOT_TRADE_WAIT };
/* what it's busy with, for showing (and the stats' time by activity; BOT_TRADE_WAIT: at a Cable Club, waiting for the
   other run) */

enum { BOT_MAX_PATH = 512 };

typedef struct {
    int starter, mission;
    char goal[96], action[48]; /* what it's working toward, and what it just pressed */
    char why[96];              /* the reason for that goal */
    int activity;              /* BOT_HUNT... */
    bool done;
    bool hasTarget; /* the plan, for drawing: the tile it's heading to and the route there */
    int targetX, targetY, pathLength, path[BOT_MAX_PATH][2];
    double moveScore[4]; /* in battle: each move's expected damage to the foe, and the one it'll use */
    int bestMove, battles, trainerBattles, wins, outcome;
    bool inBattle, trainerBattle, justPicked, talking, throwing, shopping;
    bool lowPP, nursing; /* its attacks are nearly out of PP (seen in its last battle); heading to a nurse */
    bool healFirst;      /* its way crosses a scene's trigger tile: heal to full before stepping on it */
    int ball, caught, catchLimit;    /* the ball to throw (the best it has), Pokémon caught this run, how many to stop at (0: none) */
    int balls[3];                    /* the Ultra, Great and Poké Ball items */
    int scopeItem;                   /* the Silph Scope's */
    int startOwned;                  /* the Pokédex's caught count when it started, so `caught` comes from the game */
    int shopFor;                     /* shopping: how many Poké Balls to have when done */
    int stockUp;                     /* ...at least this many: a once-only catch is next (Snorlax) */
    int stockFor;                    /* ...as the clerk was talked to: that many Poké Balls' worth (shop scales it to the kind it buys) */
    int healFor;                     /* ...and healing items, after the balls */
    long healShopAt;                 /* when it last went shopping (it tries for healing items now and then) */
    bool leagueStock;                /* ...this trip's for the League's stock (see leagueNeed); its menu last up then; words with the */
    long leagueShopAt;               /*    clerk for it since that never got there */
    int leagueTalks;
    long teachRetry;                 /* an HM no one can learn: tried again from then */
    long huntAfter;                  /* nowhere to hunt from where it was: not again till then */
    int blank;                       /* frames in a row it decided nothing */
    int getNational, getWas;         /* a gift or an in-game trade it's after (getErrand), and the last one */
    int getGift;                     /* ...a gift for the team: its source in the Pokédex table (dexTable), -1 if the plan's */
    int stoneItem, stoneSlot, stoneFrom; /* a stone for the team (stoneJob): which, on whom; and the species it's being used on */
    long stoneAt;                    /* ...worked out then */
    TeamPick stonePick;              /* ...one in the PC (stoneSlot -1): fetched once the stone's bought */
    int buyItem;                     /* one thing to buy at the shop it's going to (a stone), 0 if none */
    bool sellNow;                    /* at a Mart's counter after the Hall of Fame, short of money: the bag's valuables go first */
    int sellTries, sellWorth;        /* ...SELL or one of them picked with nothing sold since they were worth sellWorth (6: it gives up) */
    long sellAfter, sellSince;       /* no selling till then (a sale that didn't happen); the trip to sell taken up, or the sale
                                        begun, then (0: neither) */
    long getAt, getSince;            /* ...worked out then; after since then */
    int fossilGiven;                 /* the Pokémon whose fossil is with Cinnabar's scientist, to collect */
    int flyTo, flyFor;               /* flying: the town (flyTarget's index), -1 if not; the destination it was worked out for */
    int fieldMove;                   /* a field move to use from the party menu (a STEP_FIELD's; fieldMenus), 0 if none */
    long fieldAt;                    /* ...since when */
    long flyAt, flyCheck;            /* ...set off then; last worked out then */
    bool healing;                    /* using one from the bag, on the field: */
    int healItem, healTarget, healFrom; /* ...which, on which party slot, and its HP before */
    int paceX, paceY, paceAxis;      /* the trainer being walked up to, where it was last seen, and the way it paces (1: up and
                                        down, 2: side to side, 0: it hasn't moved) */
    uint32_t paceObject;
    int trail[16][2], trailCount;    /* ...the tiles it's been seen on (one walking a loop) */
    long paceSince;                  /* ...since when it's been followed: after a while, wait on its way for it */
    bool waiting;                    /* standing on its way: talk only once it's beside the bot */
    int teachStep;                   /* the STEP_TEACH being done in the menus */
    int storyFrom;                   /* tests: start the story at this step, as if the ones before were done */
    bool wantBalls;                  /* on its way to buy them (kept until it has some, so the trip isn't dropped halfway) */
    int noWay;                       /* times it found no way to its next door, edge or object since reaching this map */
    long movedAt;                    /* the last frame it changed tile or map, or wasn't free to walk (a watchdog for loops) */
    int storyDone;                   /* story steps done when it last looked: more, and what it had given up on gets a retry */
    int storyPeak;                   /* ...the most it's been (progress counts that: boulders put back on leaving and pushed again
                                        aren't the story moving on) */
    int stepsDone;                   /* ...and done at all, in the story's order or not (a step done with one before it still
                                        to come moves the first not at all): more, and the same retry */
    bool rush;                       /* for tests: straight on with the story, leaving what's in reach, and into its fights
                                        as the team stands (no training for them) */
    int movedMap, movedX, movedY;
    int repairs;                     /* times it started its plans over without getting off this map (see decide) */
    long progress, progressAt;       /* a sum that only grows (battles, catches, story steps, badges, levels), and
                                        when it last grew: 10 game minutes without, and it counts as stuck */
    int stuck;                       /* times it found itself stuck (self-repair or no progress), for the fleet to report */
    char stuckWhy[96];               /* ...and why, the last time */
    int trainTo;                     /* the level to raise its lead to before the next gym */
    int cap;                         /* no level cap (the user's rules): always 101, which team.h reads as none */
    int planCap;                     /* ...in a battle: as it counts there (101) */
    int lostTo[8][3], lostCount;     /* lessons (see botRecall): trainers who beat an earlier run, the one of theirs that did
                                        it, and what of ours would have answered it (a species, 0 for none) */
    int lostNow[3];                  /* ...and this run's, if it's beaten (with lesson: it, in words) */
    char lesson[96];
    int foeTrainer, foeSpecies;      /* the last battle's foe (the trainer, 0 for wild), for a lesson */
    int healAt, runAt;               /* lessons too: the HP, in percent, to go heal at, and to run from a wild battle at */
    int run;                         /* which attempt at this mission (with this starter) this is, counting from 1 */
    bool blackedOut;                 /* every Pokémon fainted: this run is over (done is set too) */
    int sceneMaps[8], scenes[8];     /* trigger tiles that have started a scene (map * FR_MAX_EVENTS + its index), and how often */
    bool wasLocked, steppedOff; /* steppedOff: tried stepping off a door that did nothing, to step back on */
    int parcel;                 /* Oak's Parcel's item id */
    int huntMap;                /* where it's hunting new Pokémon (group << 8 | num), or -1 */
    int huntHow;                /* ...and how: DEX_GRASS (walking the grass or a cave's floor), DEX_SURF, or a rod */
    bool fishing;               /* through the bag to the rod, to cast it (facing the water) */
    long fishingAt;             /* ...since when */
    DexPlan dex;                /* the Pokédex plan (dex.h), for showing, as it stood a moment ago */
    long dexAt;
    char story[48];             /* the next story step: "Pewter Gym · Brock" */
    Frontier todo;              /* BOT_PLAY: what's left in reach, rescanned as it goes */
    int todoMap;
    long todoAt;
    uint32_t object;            /* the item ball or trainer it's heading for (its script), or 0 */
    uint32_t sticky;            /* ...the last one it picked, kept while it's reachable and not done */
    int elevatorTo;             /* in an elevator: the floor (map) to pick on its panel, 0 if none */
    uint32_t skip[8];           /* ...ones it found no way to, left alone for a while */
    long skipUntil[8];
    struct { uint32_t key; int count; long until; } stalled[6]; /* what its stalls were on (an object's script, or after the
                                   Hall of Fame 0x80000000 + a story step), kept through the plans starting over: the second
                                   stall on one sets it aside for 2 game hours, then 4, 6... (see decide) */
    uint32_t recentObject[2];   /* what it went for since its last progress (a stall counts them all: a loop between an item and
                                   a hunt stalled on each in turn) */
    bool recentHunt;            /* ...and whether it hunted */
    uint8_t tilesSeen[512];     /* tiles walked on since it last got anywhere (hashed, 4096 bits), and how many new ones over all:
                                   new ground counts as progress (a long cave walked through, running from everything, isn't a
                                   stall; a loop goes over the same tiles) */
    int explored, exploredWas;
    char plan[160];             /* the whole route, for showing: "Viridian City → Route 1 → Pallet Town → ..." */
    TeamPick pick;              /* who fights the next gym (see team.h), worked out now and then */
    TeamPick raise;             /* ...or, with nothing else in reach, who's being raised to evolve into a species the Pokédex
                                   lacks (need: the level it evolves at); raising: that's on, and it leads instead */
    bool raising;
    TeamPick opener;            /* ...or, a trainer's fight up next, who the plan opens with (opening: being put first) */
    bool opening;
    TeamPick fetch;             /* ...or the six for the road to the next gym (see swapFor): one of them in the PC to take out
                                   (swapping: on the way), and who in the party makes room (store: its species and level) */
    bool swapping, sixSwap;
    int storeSpecies, storeLevel;
    uint32_t sixKey;            /* ...worked out with the badges, the party and the PC as they were, when */
    long sixAt;
    int openFor, openSlot;      /* ...worked out for which trainer, with the party as it was (openParty), when */
    uint32_t openParty;
    long openAt;
    long raiseUntil;            /* ...and till when it sticks with that one */
    long pickAt;
    int pickGym, pickParty;     /* ...for which gym, and the party it saw (count and lead), to redo it when they change */
    int teamOp;                 /* what it's doing about it: TEAM_NONE, TEAM_FETCH (from the PC), TEAM_LEAD (moving it first) */
    int switchTo;               /* in battle: the party slot it's switching to, -1 if none (and which Pokémon that is, since
                                   the party screen shows the party reordered: the one out first) */
    int switchSpecies, switchLevel, switchTries; /* tries: picks of it on the party screen (trapped by Wrap, it won't go) */
    bool switched;
    int foeHeals, foeHealHp;    /* healing items on the one out against the one of theirs out now, and theirs's HP then (per
                                   thousand) at the first: see battle's stalemate */
    bool reswitched;            /* ...and a second switch allowed against it, taken */
    int offered;                /* a trainer's next one (its party slot + 1) the switch question was answered for */
    uint32_t planKey;           /* the turn the plan was last worked out for (it's once a turn) */
    uint32_t itemKey;           /* ...and an item from the bag: the turn it was last picked there, how often (back on the same */
    int itemTries;              /*    turn, it didn't take: "It won't have any effect") */
    int healSpecies, healLevel; /* a Revive in battle: on which one */
    int forget;                 /* learning a move: which of the four to forget for it, -1 not to learn it */
    int moveTried, refused;     /* the move it picked this turn, and (bits) moves the game wouldn't take this turn */
    bool running, cantRun;      /* it picked RUN; and that didn't work four times (Arena Trap, Mean Look), so it fights */
    int runFails;               /* RUN tried and failed, this battle */
    int statusFoe, statusTries, statusTurn; /* the foe (species and level) a status move was tried on, how many times, and
                                               the turn of the last try */
    int throws;                 /* Poké Balls thrown this battle: 8 and it stops (a ghost can't be caught) */
    bool retreat;               /* a one-off's catch to be put back (decide's soft reset): no balls left */
    bool foeOnce;               /* the foe's a wild one that won't come again (a legendary, Snorlax): a wipe against it is put back, not a blackout */
    long catchWork;             /* tries at a long catch that count as progress (see catchTry): balls at a weakened one-off or
                                   shiny, Safari Zone encounters with one it wants */
    struct { int species, tries; double odds; long at, until; } catchTally[8]; /* ...by species (national): its tries, their
                                   summed odds of a catch, the last, and till when it's set aside */
    char foe[48];               /* the last battle's: "RIVAL's CHARMANDER Lv 9", "wild ZUBAT Lv 8" (for the blackout log) */
    int foeSeen;                /* the foe out now (its party slot + 1): a trainer's next one allows another switch */
    int readyFor, readyParty;            /* the trainer it last sized up, and the party it did that with (count and lead) */
    TeamPick readyPick;                  /* ...who'd train for them, and to what level (team.h's teamTrainee) */
    bool ready;                          /* ...ready: the team plan says so */
    long readyAt;
    int ambush, ambushMap;               /* a trainer whose scene is up ahead (a rival by the road) that the party isn't ready
                                            for, and the map: its trigger tiles are walls until it is */
    int tradeBox, tradeSlot, tradeSpecies, tradeLevel; /* a trade lending one from the PC: where, which (the game's id; 0 once
                                            it's in the party), its level */
    int flyBad;                          /* a town a flight to just failed, and till when it's not flown to */
    long flyBadUntil;
    int16_t gone[4];                     /* legendaries found knocked out (back after the League again), how many */
    int goneCount;
    long rematchAfter;                   /* not ready for that rematch, and no one to train for it: not till then */
    bool forMoney;                       /* ...a rematch for the League's prize money (short of it after the Hall of Fame) */
    bool moneyReady;                     /* ...no story left to do first, or ready for it as the party stands; and when that was */
    long moneyReadyAt;                   /*    looked at */
    int hiddenMap, hiddenX, hiddenY;     /* a hidden item being gone for (a Moon Stone), -1 for none */
    long pcOpens[4], pcSeenAt, pcBlockUntil; /* the PC watchdog: its last four openings, last seen, and no PC till then */
    int pcOpenIx, pcLoops;               /* ...openings counted, and loops caught */
    int choiceRow;                       /* a script's choice list's row wanted (-1: none, then A or B as usual) */
    int sailRows, sailTo;                /* ...the Seagallop's (see seagallop): its rows, as worked out (another count: EXIT), and
                                            the port it's for */
    long sailAt[4], ferryRest;           /* the last four sailings: four in 10 game minutes is a loop, and the ferry rests till then */
    int sailIx;
    int cornerMap, cornerPrice;          /* the Game Corner errand (Porygon): where, which person, what for, the price */
    const char *cornerPerson, *cornerWhat;
    uint32_t loopHash[8];                /* the loop watchdog by goals (see botStep): the last 8 team jobs taken up again */
    long loopAt[8];
    int loopIx;
    bool pcRound;                        /* at the field's menus (the PC's, START's) or A at the PC since the field last
                                            planned: a team job taken up after that is another go at it, not the walk there */
    long quietUntil;                     /* after a stall: the side jobs rest till then */
    bool healCure;                       /* the item being used cures a status: done once it's cured */
    bool healPP;                         /* ...or restores PP (an Elixir): done once there's one fewer */
    long walledAt;                       /* the Mansion: when the live map last had no way the world saw */
    int tookSpecies;                     /* the last one taken out of the PC, and when: the six leave it be a while */
    long tookAt;
    int sceneFor;                        /* a ready one's scene the way ahead crosses (its fight comes first: its opener leads), */
    long sceneAt;                        /* ...seen when */
    int ambushFor, ambushParty;          /* the same sizing up as ready*, for whoever's waiting */
    TeamPick ambushPick;
    bool ambushReady;
    long ambushAt;
    bool teaching;              /* a story step's TM or HM: working through the bag to teach it (learner: to whom) */
    int learner, teachMove;
    bool passing;               /* BOT_PLAY on its way somewhere or hunting (not training): wild battles it doesn't want are just in the way */
    int breedFor, breedParent;  /* breeding at Four Island's Day Care (dexBreed, after the Hall of Fame): the species to hatch (0:
                                   none), and the parent's species */
    bool breedActive;           /* ...under way: a parent of its left there, or an egg in the party */
    long breedAt, breedSince;   /* ...worked out then; and the job's been on since then with nothing hatched or handed over */
    int breedStep;              /* what it's doing about it (BREED_FETCH...: see breedJob), 0 for nothing */
    bool breedStore;            /* at the PC to put one away, nothing taken out (storeSpecies, storeLevel): room for the egg or
                                   the parent */
    int breedX, breedY;         /* walking for an egg or a hatch: the tile it's walking to, back and forth */
    long breedRest;             /* the job set aside (stuck at it): not till then */
    int provideFor, provideFrom, provideHow; /* what it makes for the fleet (dexProvide, after the Hall of Fame: a species no run
                                   holds to lend while a run lacks it), 0 for nothing; from what, and how (DEX_PROVIDE_RAISE...):
                                   the fleet's claim on it (see shareFleet) */
    int keptFrom;               /* an evolution it stopped (the fleet's last of a kind a run lacks, see dexKeepOne): that species */
    bool optioning;             /* the game's own options being set (START, OPTION: text FAST, battle scene OFF; see optionsMenus) */
    long optionsAt, optionsRest; /* ...since then; not again till then (a try that didn't get through) */
    int optionsSeen, optionsTries; /* ...free looks (decisions on the field) in a row they've read as not set; tries that got nowhere */
    bool trade;                 /* the fleet has a link-cable trade lined up (fleet.c): to a Pokémon Center's 2F, and wait there */
    char tradeWhat[96];         /* ...what it is, for showing: "Trade KADABRA for run 2's GRAVELER, and back" */
    bool tradeReady;            /* ...there, free to walk: the fleet can plug the cable in */

    uint32_t keys; /* the press in progress: keys held for `hold` frames, then nothing for `rest` */
    int hold, rest;
    int presses, lastX, lastY, lastMap, lastDir, sameSpot, facing, avoidCount, avoid[16][2], idleOnTarget;
    uint32_t ballScript;
} Bot;

void botInit(Bot *bot, int starter, int mission);
bool botFlyTo(Bot *bot, FR *fr, const char *label); /* for tests: fly to that town (its map's label) now; false if it isn't one */
int botLeagueFloor(Bot *bot, FR *fr); /* for tests: the level everyone's to be at before the League's first go (see leagueFloor) */
uint32_t botStep(Bot *bot, FR *fr); /* the keys to hold for the next frame */
void botTrade(Bot *bot, FR *fr, const char *what); /* the fleet's lined up a trade (what: for showing): to a Pokémon Center's
                                                     2F, and wait there till it's linked */
void botTraded(Bot *bot, FR *fr);   /* the trade's over (or called off): on with the game, the party as it is now */
const char *botStarterName(int starter);
int botStoryCount(void);           /* the story's steps, in order: Pewter Gym · Brock ... The Champion */
const char *botStoryName(int step); /* ...one's name (Bot.storyDone is the next one's index), NULL past the end */
/* ...what marks one done, the first of these that's set: a badge (1-8), a story var at a value, a flag, a move someone
   in the party knows, an item held (for the stats: Victory Road's switches count here as they're pushed, not as passed) */
bool botStoryMark(int step, int *badge, int *var, int *value, int *flag, const char **move, const char **item);
const char *botMissionName(int mission); /* "starter", "rival" ... "play" */
/* Move effects (FRMove.effect) that change how much a move does, or what it does instead, and the types that matter. */
enum {
    EFFECT_SLEEP = 1, EFFECT_ABSORB = 3, EFFECT_EXPLOSION = 7, EFFECT_DREAM_EATER = 8, EFFECT_MULTI_HIT = 29, EFFECT_RECOVER = 32,
    EFFECT_TOXIC = 33, EFFECT_REST = 37, EFFECT_OHKO = 38, EFFECT_RAZOR_WIND = 39, EFFECT_SUPER_FANG = 40, EFFECT_DRAGON_RAGE = 41,
    EFFECT_DOUBLE_HIT = 44, EFFECT_RECOIL = 48, EFFECT_CONFUSE = 49, EFFECT_POISON = 66, EFFECT_PARALYZE = 67, EFFECT_SKY_ATTACK = 75,
    EFFECT_TWINEEDLE = 77, EFFECT_RECHARGE = 80, EFFECT_LEVEL_DAMAGE = 87, EFFECT_PSYWAVE = 88, EFFECT_COUNTER = 89, EFFECT_SNORE = 92, EFFECT_SWAGGER = 118,
    EFFECT_RETURN = 121, EFFECT_MAGNITUDE = 126, EFFECT_SONICBOOM = 130, EFFECT_MIRROR_COAT = 144, EFFECT_SKULL_BASH = 145, EFFECT_FUTURE_SIGHT = 148,
    EFFECT_SOLAR_BEAM = 151, EFFECT_SEMI_INVULNERABLE = 155, EFFECT_SOFTBOILED = 157, EFFECT_SPIT_UP = 161, EFFECT_FOCUS_PUNCH = 170,
    EFFECT_YAWN = 187, EFFECT_LOW_KICK = 196, EFFECT_DOUBLE_EDGE = 198,
    /* status moves that cost their user, or become another move (see battle's passMove) */
    EFFECT_MIRROR_MOVE = 9, EFFECT_ROAR = 28, EFFECT_SUBSTITUTE = 79, EFFECT_METRONOME = 83, EFFECT_PAIN_SPLIT = 91, EFFECT_SLEEP_TALK = 97,
    EFFECT_CURSE = 109, EFFECT_PERISH_SONG = 114, EFFECT_SANDSTORM = 115, EFFECT_BATON_PASS = 127, EFFECT_MORNING_SUN = 132,
    EFFECT_SYNTHESIS = 133, EFFECT_MOONLIGHT = 134, EFFECT_BELLY_DRUM = 142, EFFECT_HAIL = 164, EFFECT_MEMENTO = 168, EFFECT_NATURE_POWER = 173,
    EFFECT_TRICK = 177, EFFECT_ASSIST = 180
};
enum { TYPE_NORMAL = 0, TYPE_FLYING = 2, TYPE_POISON = 3, TYPE_GROUND = 4, TYPE_GHOST = 7, TYPE_STEEL = 8, TYPE_MYSTERY = 9, TYPE_FIRE = 10, TYPE_WATER = 11, TYPE_GRASS = 12, TYPE_ELECTRIC = 13, TYPE_ICE = 15 };
double botExpectedDamage(FR *fr, const FRBattler *attacker, const FRBattler *defender, int move); /* on average, per turn */
bool botExplodes(FR *fr, int move); /* Selfdestruct, Explosion: the user faints */

/* Lessons carried from run to run, in a text file, by mission and starter ("play.charmander 3 40 25"): how many runs so far,
   and the HP to heal and to run at. A blackout ends a run; the next one starts over knowing more: lost to wild Pokémon,
   it plays safer; lost to a trainer, it remembers who did it and what would have answered them ("play.charmander lost
   415 121 47"), and holds itself to more against them (see readyAgainst and swapFor). */
void botRecall(Bot *bot, const char *path);         /* after botInit */
void botRemember(const Bot *bot, const char *path); /* when a run ends */
