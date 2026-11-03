# The redesign

The fleet (six runs of FireRed and LeafGreen on the Mac mini, one per starter per game) plays the story well enough,
but the way it plays is one overleveled carry plus filler, it chases 1% Pokémon it could get later, and nothing
records what happened. The redesign changes how it plays (a level cap and balanced teams), how it completes the
Pokédex (a whole-game plan, breeding and trades), and adds stats and a new viewer. It goes live with a fresh restart
of every run, only when the user says so: a complete restart, as if nothing had ever been played. Every run starts a
new first game, and the stats, the feed, the fleet's history, the archive and the lessons are all wiped. Nothing built
here should assume the current runs' history carries over.

## How we work

- `main` (`~/Development/pokemonfireredai`) is what's deployed. `redesign` (`~/Development/pokemonfireredai-redesign`)
  gathers the redesign. Each track works on its own branch cut from `redesign`, in its own worktree, and commits
  there. When a milestone is done, report the branch; the main session merges it into `redesign` with the user's OK.
- Never deploy from a redesign branch: no `./mini.sh start`, `restart` or `stop`, and don't touch the mini's saves
  (copying them here to test is fine:
  `scp Joshs-Mac-Mini.local:Development/pokemonfireredai/states/fleet/run-0N.state <somewhere>`).
- A new worktree lacks the ignored files. Link them from the main checkout:
  `ln -s /Users/sap/Development/pokemonfireredai/{build,third_party,states} .` and the two `*.gba` ROMs. Then
  `./build.sh` builds `./fr`, and `tools/mk.sh` builds the test tools.
- Commits are the user's alone: no AI or Claude attribution, no Co-Authored-By lines.
- Code reads like what's there: terse C, comments that say why, the game's own words for things.
- `Bot` sits inside `RunView`, which goes over the wire to the viewer with its size checked (`WireHello`). Changing
  `Bot`, `RunView` or anything in them means the server and viewer must be rebuilt together: bump `WIRE_VERSION`.
- Test the bot by replaying saves (see `tools/`), not by deploying. Every change to how it battles gets measured
  with the gym exams (below) before and after.

## The user's decisions

- **Level cap:** no Pokémon above the next gym leader's top level + 2. Read the leaders' teams from the ROM (same in
  both games): Brock 16, Misty 23, Surge 26, Erika 31, Koga 45, Sabrina 45, Blaine 49, Giovanni 52. No cap after the
  8th badge. It's soft "within reason": never train past it; a level over from a fight that couldn't be avoided is
  fine, and shown. The cap is a ceiling, not a target: the team trains until the plan says it's ready to win, with
  the EXP spread so no one's carried, and goes in. Raising all six to the cap before every gym made the first badge
  take 10 hours of play (practice run, fa234b6).
- **Team:** inside the cap, the strongest balanced party it can field. No one or two carries; no Route 1 filler
  that's not genuinely among the best six.
- **Blackouts** still end the game (the slot starts a new one). After the Hall of Fame the bot must not black out
  at all, and the bank never battles to that point.
- **Lessons:** "+2 levels to every target per blackout" goes. Blackouts came from relying on one Pokémon's level;
  a lesson should say who beat it and what would have answered them.
- **The League** isn't held back. After the 8th badge the run readies its team and goes in; losing there is a
  blackout like any other, and its lesson is how later runs get good enough to beat the Champion ("blackouts are
  all teaching moments").
- **Pokédex:** the Kanto 150/151 first; all three generations get added to the fleet later.
- **Catching during the story:** catch what's reasonable. Anything at 10% or lower that can be got later waits for the
  post-game. A 1% one that's the only way into its family is worth hunting, now or later.
- **Post-game:** its own phase: the Sevii Islands, breeding (Four Island Day Care) is important, trades, shinies.
- **Trades:** real link-cable trades between runs, emulated; any free FireRed/LeafGreen pair.
- **The bank:** the first game to finish the story and the whole Pokédex (minus Mew, for now) becomes the bank and
  holds every species and every shiny. The fleet becomes five playing runs plus the bank.
- **Soft resets** are allowed for legendaries and one-chance Pokémon, never to undo a lost battle.
- **Shinies:** legitimate brute force, no RNG manipulation.
- **Speed:** the grind runs flat out; keep the existing fleet-wide speed setting.
- **Stats:** see the tracks below; the viewer shows them.

## Tracks

**A. Stats recorder.** Records what the user picked, to the field-by-field spec on the design canvas
(`StatsData.dc.html` in https://claude.ai/artifact/F57RcEUqDystdJ1rk6Woo9, readable with the Artifact tool), per game,
per slot and fleet-wide, with an archive of every game that outlives restarts, and backfills older games from the
game's own counters and each Pokémon's met data. Feeds the viewer. Mostly `src/fleet.c`, a new `src/stats.c`, reads
in `src/fr.c`.

**B. Viewer redesign.** The approved designs on the same canvas: the fleet page (`Main.dc.html`), the run page
(`RunA.dc.html` and the `Run*.dc.html` state boards), then the stats pages and hover cards (`FleetStats`, `RunStats`,
`HoverCards`), which need A's data. `src/watch.m`. Game art comes from the user's ROMs at run time, never committed.

**C. Battles and teams** (the critical path, in order):
1. Gym exams: saves in front of every leader, rival and the League, teams set to the cap, each fight replayed with
   different timing (idle frames before it change the game's randomness) for a win rate. `tools/mk.sh exam`, then
   `tools/bin/exam` prints the table (`-u 4`: teams 4 levels under the cap, a harder tier; `-v brock 2 40`: one
   trial out loud; `-lg` LeafGreen's). Its saves build from `states/exams/base-fr.state` (a copy of run 3's, 8 badges)
   and `base-lg.state` (run 5's, played on to where it's free to warp); see its first line. `tools/play` plays a save
   and logs the goals and the party against the cap; `tools/plan` and `tools/six` print the team plan and the six.
2. Battle logic: lead with the plan's opener per fight; switch on matchups; items mid-fight (healing and status are
   in; Revives aren't); protect the only answer to their ace; later, status moves. Note what the sim misses today:
   fixed-damage moves (Night Shade, Seismic Toss), sleep and confusion, PP across the League gauntlet.
3. Team plan: replace "can one Pokémon beat their whole team" (`team.c`) with a team-versus-team plan: an answer for
   each of theirs, played in order with HP carried over, switch-in hits and their items counted.
4. The cap, choosing the six from the party and every PC box, a training rotation that spreads EXP (the one in
   training leads; capped ones only come in to save it; trainers' EXP goes to whoever needs it; Exp. Share; Repels
   when everyone's capped), and lessons reworked as above.

**D. Pokédex planner and fishing.** A whole-game table built from the ROM: every encounter table (grass, caves,
surfing, the three rods, Rock Smash), gifts, in-game trades, fossils, Game Corner prizes, evolutions of every kind,
breeding families, and when each place or source opens. For each species, the cheapest source and when; the
catch-now-or-defer rule above; hunting where the odds are best; fishing with the rods. Exposes the deferred list and
"how it'll be got" for the stats and the viewer. A new module, `src/frontier.c`, the hunting parts of `src/bot.c`.

**E. Link trading.** Two runs' emulators joined by mGBA's link-cable support (`third_party/mgba` `GBASIOLockstep`), both
bots walking into the Cable Club and trading what the planner picks, then unlinking. Starts as a standalone prototype
(two saves, one scripted trade) before the fleet uses it. The prototype works: see Trading below.

**Later:** in-game saving and soft resets (the bot has never saved in-game); the post-game (Sevii story, breeding,
Cerulean Cave, the roaming beast, the bank, shiny hunting).

## Pokédex plan

Track D's output, for the stats recorder, the viewer and link trading. `src/dex.h` has the types; `tools/dex` prints a
game's whole table (no state) or a save's plan (`tools/bin/dex save.state`, `LG=1` for LeafGreen, `ALL=1` to list
caught ones too).

**The table** (`dexTable(fr)`, one per game, built from the ROM the first time it's asked for; `dexOther(fr)` reads the
other game's ROM from the folder). Every way to every species of the first two generations, each a `DexSource`:

- how (`DEX_GRASS`, `DEX_SURF`, `DEX_OLD_ROD`, `DEX_GOOD_ROD`, `DEX_SUPER_ROD`, `DEX_ROCK_SMASH`: wild, by habitat;
  `DEX_STARTER`, `DEX_GIFT`, `DEX_STATIC` (Snorlax, the birds), `DEX_TRADE` (in-game, `from` is what they want),
  `DEX_FOSSIL` (`param` the item), `DEX_PRIZE` (`param` coins), `DEX_EVOLVE` (`from`, the game's `method` and `param`),
  and in the plan only `DEX_BREED`, `DEX_RUN` (another run of this game: a starter or fossil it didn't pick) and
  `DEX_VERSION` (a run of the other game));
- where (`map`, group << 8 | num), odds (`percent`, per encounter; per bite for a rod) and levels;
- `choice`: one of a set the game gives only one of (the starters 1, Mt. Moon's fossils 2, the Dojo's two 3);
- `need`: what opens it, as bits in story order (`DEX_NEED_POKEDEX`, the badges, Cut, the rods, the Bicycle, the Coin
  Case, the Silph Scope, the Poké Flute, Surf, Strength, the Tea, the Tri-Pass, Rock Smash, the Hall of Fame, the
  Rainbow Pass, Cerulean Cave). It opens once it has all of them; `dexNeedName` names one. A map's own needs come from
  its label (`PLACES` in `dex.c`); how it's met adds Surf, a rod or Rock Smash.

**The plan** (`DexPlan`: `counts[DEX_ACTIONS]`, and `e[1..151]` by national number). Each `DexEntry` has:

- `action`: `DEX_OWNED`; `DEX_CATCH` (over 10% somewhere open now: hunted where the odds are best in reach);
  `DEX_HUNT` (10% or lower, but its family has no other way in, and what's open is within 2/3 of the best odds there
  are: hunted now); `DEX_NEED` (rare, but an in-game trade it's planned through, breeding, or the team wants one:
  caught now); `DEX_GET` (open now another way: a gift, an in-game trade, raising or evolving one); `DEX_LATER` (the
  deferred list: waits for `need`); `DEX_NONE` (no way at all: Mew);
- the planned source: `how`, `map`, `percent`, `from` (what it evolves, hatches or is traded from), `need`
  (`DEX_NEEDS` when it's open now);
- `text`, ready to show: "Route 24 · grass 15%", "hunt: Safari Zone · North · grass 4%", "raise ABRA to Lv 16",
  "later: Power Plant · cave 25% (Surf)", "later: breed from EEVEE at Four Island (Rainbow Pass)", "later: trade from
  a LeafGreen run (Hall of Fame)", "later: a Game Corner prize: 5500 coins (Hall of Fame)".

Where to read it: every run's `Bot.dex` (so `RunView.bot.dex` over the wire; refreshed every couple of seconds of play),
or `dexNow(fr)` / `dexPlan(fr, team, &plan)` on a run's thread (`dexNow` plans with `dexTeam`'s). The deferred list is the `DEX_LATER` entries; "how
it'll be got" is `text`, or `how`/`from`/`need` for grouping. For link trading: a run's `DEX_VERSION` entries are what
it wants from the other game, `DEX_RUN` from another run of its own, and `DEX_EVOLVE` with `method` 5 a trade to evolve.

How a way is chosen: a sure one over a rare one (a wild one at 10% or lower, or anything resting on one); then one open
now; of two open, the cheaper (expected encounters, levels to raise); of two not, the one that opens first (what's
after the League counts as one time, so a Mewtwo of its own beats a trade). Prizes wait for the money (coins are ₽20).
Gifts, fossils and one-off battles count once. Breeding needs a Ditto, which then counts as needed.

**Fishing.** The rods are story steps: the Old Rod after Lt. Surge, the Super Rod after Route 12's Snorlax, the Good Rod
after Koga. They're errands: one there's no way to from where the run is (the Indigo Plateau, with no Fly) is left for
half an hour and the story goes on. Hunting weighs each area's grass, water (with Surf) and shore (with a rod held) by what the plan wants there
(`Bot.huntHow`), keeping the old rule of hunting where the odds are within 2/3 of the best in reach. Fishing walks to
ground beside water a rod reaches, faces it (by the game's facing, `frFacing`), uses the rod from the bag, and presses A
at the bite (`frFishing`). Wild
Pokémon it doesn't want are run from; any it meets that isn't caught yet is still caught.

**What the team wants** (`dexTeam`, from the bot's `teamWants`): for each Pokémon of the trainers ahead (the next
leader, the rivals on the road there) that nothing in the party or the PC answers one on one at the cap (team.c's
`teamAnswer`), the likeliest met of the wild ones open now, at or under the cap, that would. It's caught now, rare or not
(`DEX_NEED`, "for the team: ..."). Grown to the cap, a party usually has an answer for everything up to the League (and
at the League there's no cap, so it's judged as it stands), so this seldom fires; a lone Charmeleon before Misty asks
for whatever answers Starmie.

**Not done yet** (the plan names these, the bot doesn't do them): gifts outside the story (Eevee, the Magikarp
salesman), in-game trades, the Game Corner, stones, Rock Smash encounters, breeding, link trades.

## Trading

Real link-cable trades between a FireRed and a LeafGreen game work, emulated end to end, Cable Club and all.

**What there is.**
- `src/link.c` (`link.h`): `linkOpen(leader, follower)`, `linkRun(link, leaderKeys, followerKeys, frames)`,
  `linkClose`. Two cores joined by mGBA's `GBASIOLockstep`, stepped together on the caller's thread, no sockets or
  frontend. mGBA's lockstep expects a thread per core and a frontend that parks one while it waits for the other;
  `link.c` has the Qt frontend's callbacks with "park the thread" as "don't run that core", and runs whichever is
  behind. Deterministic: the same saves and presses give byte-identical results. `fr.c` only gained `frCore()`. The
  lockstep structs change shape without `NDEBUG` (libmgba is a release build), so `link.c` defines it.
- `tools/trade.c`: `tools/bin/trade leader.state follower.state slot slot leader-out.state follower-out.state`. Works out
  which game each save is (the ROM that takes it), walks each alone to the Direct Corner on a Pokémon Center's 2F, plugs
  in, and drives both through the Cable Club. Logs each game's screen as it changes, checks species, original trainer
  and Pokédex, and saves both. `trade show` prints parties and their trainers; `trade reload` powers a save off and on
  and continues from the cartridge's own save.
- Tried on the runs' saves of 3 November, put on a 2F with `warpto`:
  - run 3 (FR) Kadabra for run 6 (LG) Haunter: LeafGreen gets Alakazam and FireRed Gengar, each with the other's
    trainer ID; Pokédexes 69 → 70 and 60 → 61.
  - the other way round, LeafGreen leading: Graveler for Kadabra, Golem in FireRed (69 → 71, Graveler and Golem both
    new) and Alakazam in LeafGreen.
  - run 1 (FR) Haunter for run 6 after its first trade, Graveler: Gengar in LeafGreen, Golem in FireRed.
  - After each, `trade reload` finds the new party in the cartridge's save, and the bot plays on from the results: run 1
    back to Silph Co's story, the Rocket Hideout's grunts, Route 9 and a catch; run 6 hunting and catching in the
    Pokémon Mansion. (Run 3's bot only waits outside the League, as its live save does too.)

**The sequence**, as the driver goes through it on each side, from the game's own state:
1. To (10, 4) on the 2F (every Pokémon Center's 2F has the same layout; the Direct Corner's attendant stands at
   (10, 2), across the counter), face up, A. A first visit plays a tutorial first; B gets through it.
2. Her script: the check for a wireless adapter fails cleanly over the lockstep, so she offers TRADE CENTER /
   COLOSSEUM / CANCEL; then the game is saved (YES) and "Please wait".
3. The linkup (`Task_Linkup*`): the leader (player 1, the master) confirms with A, twice; the follower waits. Both are
   walked into the Trade Center.
4. The room is a linked overworld. Each walks to its chair (the leader's at (4, 5), the follower's at (7, 5)); the trade
   menu opens once both are seated.
5. The trade menu (`sTradeMenu`: the cursor at 0x35, the spots shown at 0x38, what it's waiting for at 0x6F): the
   cursor to the slot by the ROM's own cursor table (`sCursorMoveDestinations`), A, TRADE, YES to "Is this trade okay?".
6. The animation, any trade evolution (A for its messages, never B; a fifth move: no, then stop learning it), the link
   save, back to the menu.
7. CANCEL, YES on both. Back in the room the leader walks out the door (a south arrow) and says YES to ending the link,
   which puts both out on their 2F, past the attendant's TRAINER CARD message. Done when both are free there and
   `VAR_CABLE_CLUB_STATE` (0x406F) is 0 again.

**Timing.** The linked part is about 8,000 frames, 2 min 13 s of game time: the attendant and saving ~1,000, the linkup
~650, the room and the seats ~600, choosing ~300, the animation ~1,900, an evolution ~1,450, the link save ~900, leaving
~1,200. One thread runs both: 11 s on the M3 Pro, about 12x real time for the pair. Walking to the counter is the bots'.

**How the fleet would use it.**
1. The planner (D) picks a trade: two free runs, a Pokémon from each, and why.
2. Each run's bot gets a trade goal: the Pokémon into the party (it has the PC code), the nearest Pokémon Center, up to
   the 2F (its stairs need to be in `world.c`'s graph; the bot already walks out of one), stand at (10, 4) facing up,
   then idle and say it's ready.
3. With both ready, the fleet pauses both threads between frames, savestates both, and the leader's thread runs the
   pair: `linkOpen`, the trade driver for both until they're done or time's up, `linkClose`. The follower's thread
   sleeps. Then each goes back to its own bot, which re-reads the party.
4. On a failure (a timeout, `CB2_LinkError`, `linkRun` returning false): restore both savestates, mark the trade failed,
   carry on. Nothing needs undoing by hand.
5. The driver moves from `tools/trade.c` into a `src/trade.c`: a step per side like `botStep`, a pair runner, a result.
   `bot.c` doesn't run while the cable's in.

**What can go wrong.**
- Anything stepping a linked game but `linkRun` (`frRun`, `frTap`) runs it past a transfer without its partner: a link
  error only a reset clears. Load savestates before `linkOpen`, never while linked.
- `frFrames` doesn't count linked frames (`link.c` runs the cores itself). The fleet redraws a run's screen when
  `frFrames` moves and the bot's timers use it, so fleet integration needs `fr.c` to count them, or the viewer freezes
  for the trade's two minutes.
- Saving in-game: entering the Cable Club saves the game, and so does each trade, the runs' first in-game saves.
  Savestates carry the cartridge's save, so resuming works as before.
- Obedience: a traded Pokémon (another trainer's ID and name) obeys up to level 10; 30 with 2 badges, 50 with 4, 70 with
  6, any with 8. The bot knows nothing of disobedience, so the planner shouldn't send one over the receiver's cap if it's
  to fight. Traded Pokémon get 1.5x EXP.
- Every run is the same trainer: every FireRed run is AA with ID 52750, every LeafGreen run AA with 52812 (each new game
  is booted with the same presses). A FireRed-to-FireRed trade would hand over a Pokémon the game takes for the
  receiver's own: no obedience cap, no EXP boost, nothing to show it was traded. For the restart, vary the frames before
  NEW GAME (and the name) by slot so each run is its own trainer.
- An Everstone stops a trade evolution, and held items go with the Pokémon. Before the National Pokédex, trade
  evolutions past Mew (Steelix, Scizor...) are called off and Pokémon past Mew can't be traded at all.
- The attendant won't link without the Pokédex and two Pokémon in the party, or with a Bad Egg or an Enigma Berry; the
  game won't trade away the last one able to fight.
- Party only: a trade offers the party's six. Several trades a visit work (the menu comes back after each; the prototype
  cancels after one), but fetching from the PC means leaving the room: ~3,000 frames and two saves a round trip. The
  bank will want up to five a visit.
- A trade evolution wanting a fifth move is told no and keeps its four; the bot's `teamForget` could choose instead.
- Pairs only: the Trade Center seats two. Links are independent of each other, so two pairs could trade at once on two
  threads; untried.

## Facts worth knowing

- The game's own counters (52 of them: steps, battles, captures, Pokémon Center visits, ledges...) are at
  `*gSaveBlock1Ptr + 0x1200`, each XORed with the key at `*gSaveBlock2Ptr + 0xF20` (`tools/gstats.c`).
- A battler's status (`frBattlerStatus`): sleep turns in bits 0-2, then poison, burn, freeze, paralysis, bad poison.
- The Indigo Plateau's fly flag is 0x899. Victory Road's boulder switches (vars 0x4064-0x4067) reset whenever you
  leave it, by either exit.
- One game runs about 33x real time flat out on an M3 Pro, the bot's thinking included; the mini idles at 77% with six
  runs at 1x.
- The emulator is deterministic from a save: the same inputs give the same game. Vary the frames before an action to
  get different luck.
- Fishing (the `Task_Fishing` field task, `frFishing`): one cast in two gets a bite, and a bite goes straight on to the
  battle; there's no "Oh! A bite!" timing to hit in these games (traced over 40k frames: nothing ever got away). A
  button while the dots show reels in nothing.
- The ROM's own data, read by `tools/dex`: the Game Corner's prizes differ by game (FireRed: Abra 180, Clefairy 500,
  Dratini 2800, Scyther 5500, Porygon 9999 coins; LeafGreen: Abra 120, Clefairy 750, Pinsir 2500, Dratini 4600, Porygon
  6500), and so do the in-game trades: each asks for what's common in its own game (FireRed's Lickitung for a Golduck,
  LeafGreen's for a Slowbro; the Nidoran trades go opposite ways). Route 21 South's grass table is never used (no grass
  there).

## Stats data

Track A's recorder, for the viewer to build against. The structs are in `src/stats.h` (field by field, with
comments); this is the map from the spec (`StatsData.dc.html`) to them, and how the viewer gets them. The recorder
(`src/stats.c`) runs after every frame a run plays and only reads memory: a bot plays the same game with it or
without (`tools/statsrun` checks: the same save played both ways ends in the same memory).

**Where it's kept.** Every game is one file, `states/fleet/stats/game-NNNN.bin` (a `StatsGame`, zlib'd, after a
magic/version/size header), named by a fleet-wide id from 1. A slot starting over starts a new file and leaves the
old one, so that folder is the archive; `run-NN.txt` gains the id of the slot's current game. Saved with the run's
save (every minute and on stop), and at once when a game ends. A file of another `STATS_VERSION` or size is skipped,
so changing `StatsGame` means bumping it (and the wire's version). The redesign's reset wipes the folder with the
rest of `states/fleet`; `./mini.sh` already leaves `states/fleet` alone when it copies code over.

**How a game ends** (`end`): `STATS_BLACKOUT`; `STATS_CHAMPION` (the Champion beaten: `endedAt`, the end fields and
`hallOfFame` are set then, and the record goes on through the post-game); `STATS_ABANDONED` (a new game asked for
from the viewer). `STATS_PLAYING` otherwise. A blackout keeps track C's lesson from it: `endLost` (`Bot.lostNow`:
the trainer, theirs that did it, and what of ours would have answered it, 0 for nothing it had) and `endLesson`
(`Bot.lesson`, in words; after wild ones, how much sooner the next game heals).

**Scopes.**
- GAME: `StatsGame` (everything) and `StatsSummary` (a game in short).
- SPECIES: `StatsGame.species[national]` (`StatsSpecies`), per game; fleet-wide is every run's.
- MON: `StatsGame.mons[]` (`StatsMonRecord`), keyed by personality + OT ID (`StatsMon.personality`, `.otId`), party
  and PC alike (a PC one's `hp` and `maxHp` are 0: the PC doesn't keep them).
- SLOT: a slot's games are the archive's with that `slot`; `RunView.stats` (`RunStats`, unchanged) has its totals.
- FLEET: `StatsFleet`: the records and the best time to each milestone, kept by the server.

**Units.** `StatsWhen` is play seconds (the game's clock), unix seconds and frames into the game (counted from when
the recorder first saw it). `real == 0` means not yet, or before the recorder ("not kept"), and then the map beside
it means nothing. `recordedSince` is the play time the recorder first saw the game (0: it saw it start). Map ids
are `group << 8 | num` (name: `worldPretty(frMapLabel(fr, map >> 8, map & 255))`); items are item ids
(`frItemName`); a Pokémon's met location is a map section (`frMapSectionName`). Species: `StatsMon`, teams, fights,
close calls and the end's foe use species ids (`frSpeciesName`, `frMonIcon`); `species[]`, `tally[]`, `shinies[]` and
`luckySpecies` use national numbers (the same for the first 251). Durations are in frames (60 a second of play):
`maps[].frames`, `activity[]`, `huntFrames`, `stalls[].lost`, `fights[].frames`.

**How the viewer gets it** (the same calls whether the fleet plays here or remote, `fleet.h`):
- Per frame, in `RunView.record` (`StatsSummary`): id, slot, attempt, end, play time, badges and badge times,
  owned/seen, the counters the tiles use, wins/escapes/stalls, team, top level, luckiest catch, where it is.
- `fleetGame(f, run, &game)`: that run's current `StatsGame`. `fleetGameById(f, id, &game)`: any game's.
- `fleetArchive(f, &list)`: every game kept, live ones included, as `StatsSummary`s by id (malloc'd: free it).
- `fleetRecords(f, &fleet)`: `StatsFleet`.
- Remote, each sends a request and returns the last reply: false (0) until one has come, so call again on the next
  redraw. They ask at most once a second each. Wire (since version 7; 10 now): watch sends `G` (i32 run), `B` (i32 id), `A`;
  serve answers `G` (run, zlib(`StatsGame`)), `B` (i32 id, zlib(`StatsGame`), empty if there's no such game), `A`
  (u32 count, zlib(`StatsSummary[n]`)), and pushes `K` (zlib(`StatsFleet`)) whenever it changes. A `StatsGame` is
  about 120 KB, 2-4 KB on the wire; `RunView` grows by one `StatsSummary` (about 300 bytes).
- A record changing hands goes to the feed as `EVENT_RECORD` ("Record: badge 5 fastest, 19:26 (Run 01 had 22:13)"):
  a time when anyone's beaten; a count only when the game it's taken from has ended (one live game passing another
  isn't news).

**Spec field → where it is.**

| Spec | Recorded as |
| --- | --- |
| game_id; version · starter · seed | `id` (fleet-wide), `slot` + `attempt`; `game`, `starter`, `seed` |
| started_at · ended_at; recorded_since; end_reason | `startedAt`, `endedAt`; `recordedSince`; `end` |
| play_s_at_end · frames_at_end | `play`, `frames` (now, or at the end) |
| 1 milestone, play_s · real_s · frame | `milestones[]` (`kind`, `n`, `name`, `at`), in the order they came: badges, the bot's story steps (its STORY table, 44 now), HM01-07 got, each of the Elite Four beaten, the Champion, the Hall of Fame |
| best_play_s; prev_game_play_s | `StatsFleet.best[statsMilestoneKey(kind, n)]`; the slot's previous game from the archive (`fleetGameById`) |
| 2 end_map · end_xy; end_opponent; end_opponent_mon | `endMap`, `endX/Y`; `endTrainer` + `endFoe` ("RIVAL TERRY", "wild ZUBAT"); `endFoeSpecies/Level` (theirs that last hit) |
| end_team; badges/owned/seen_at_end; hof_team | `endTeam[]` (`StatsMon`); `endBadges`, `endOwned`, `endSeen`; `hallOfFame[]` (the party as the Champion fell) |
| 3 team at each badge | `badgeTeams[8]` (`at`, `party[]` with moves, HP and held item) |
| 4 battles_total · wild · trainer; caught_in_battle | `counters[7]`, `[8]`, `[9]`; `counters[11]` (the game's own) |
| gym · rival · elite4 · double; wins · losses; escapes | `gym`, `rival`, `eliteFour` (+ `champion`), `doubles`; `wins`, `losses`; `escapes`, `escapeFails` |
| 5 close calls | `close[10]`, lowest HP first (`hp`, `fainted`, `trainer`/`foe`, `species`/`level`, `map`, `at`); won battles, wild ones too |
| 6 gyms and the rival | `fights[]` (`trainer`, `name`, `kind`, `result`, `turns`, `sentOut[]`, `at`, `frames`); attempts: count the slot's games |
| 7 owned · seen over time | `owned`, `seen`; `dex[]` (play, owned, seen at each change; thinned to every other point when full) |
| first_seen; first_caught; encounters_before_catch | `species[n].seen` + `seenMap`; `.caught`, `caughtMap`, `level`, `ball`, `throws`; `.encountersToCatch` (1: the first; `.encounters` is all game) |
| listed_odds; method; hunt_s | `species[n].odds` + `habitat` (`FR_LAND`...; a bite, the rod that hooked it: `FR_OLD_ROD`..., its odds per bite); `.how` (`GOT_WILD`...); `.huntFrames`: hunting where the bot hunts (`Bot.huntMap`, on its way there too) the way it does (`huntHow`), while the plan wants it (`dexWanted`; past 151, while not caught); `.huntMap`, `.huntHow` (`DEX_GRASS`, `DEX_SURF`, a rod), `.huntOdds` (the plan's odds there, to set the time against) |
| deferred · deferred_plan | `plan[n]` (track D's `DexEntry`, `Bot.dex`: the latest from before it was owned, so a caught one keeps how it was meant to be got; `text` "later: breed from EEVEE at Four Island (Rainbow Pass)"); `planLater[n]` (its latest while deferred); `species[n].passedUp` (the spec's deferred: when it was first left for later by the post-game rule, though it could be met already at 10% or lower; the plan's deferred list is wider: before the Pokédex it's everything); `planCounts[DEX_LATER]` the deferred list now (`RunView.record.deferred`); live, `RunView.bot.dex` |
| shinies_seen; encounter_tally | `shinies[]`; `tally[]` (map, species, count) |
| 8 money; from trainers; spent by item | `money`, `wallet[]` (thinned like `dex`); `fromTrainers`; `bought[]` (item, count, ₽; `SPENT_SAFARI` the fee, `SPENT_OTHER` anything else with nothing to show for it) |
| items_found; items_used; balls_thrown | `found[]` (item balls, hidden items and gifts); `used[]` (battle, field; key items left out); `thrown[ball]`, `caughtWith[ball]` |
| 9 fun counters | `counters[]` by `GAME_STAT_*`: 5 steps, 43 ledges, 15 Center visits, 17 Safari, 27 Struggle, 26 Splash, 28 jackpots, 13 eggs, 21 trades, 12 fishing |
| 10 map_seconds | `maps[]` (map, frames) |
| 11 activity_seconds; stalls; heal_trips_per_hour | `activity[Bot.activity]` (frames; fold GYM into story, ITEM into travel, TRAINER into battle, CATCHING into hunt, TEAM into train); `stalls[]` (the latest 64: `at`, `map`, `x/y`, `kind`, `why`, `lost`), `stallTotal`, `stallLost`, `stallFree`; `counters[15]` ÷ play hours |
| emulation_fps | `fps[]` (one a minute, the latest 120) |
| 12 games[]; by_version · by_starter; records | `fleetArchive`; sum the summaries by `game`, `starter`; `StatsFleet.records[]` (`RECORD_*`, holder, value, setAt, second place; `RECORD_BLACKOUTS` is a slot's, its `game` the slot + 1) |
| lessons[] | learned in a game: its `endLost` + `endLesson` (`RunView.record.lesson`, `.answer`); applied in games: each game's `lostTo[]` (the lessons it played with, as `endLost`), `healAt`, `runAt`, `starterRun` |
| fleet Pokédex: lives_in[version]; deferred_plan | the ROM's, not a game's: `dexTable(fr)` on the viewer's own `FR` for that game (it opens both ROMs), the `sources[]` with that `species` (wild by map and odds, gifts, static battles, in-game trades, fossils, prizes, evolutions); each run's `plan[n].text` |
| hover: per_run_status / per_run_how / shinies | `RunView.owned/seen`; each run's `species[n]`; `shinies[]` |
| hover: identity; species · nickname · level · moves; met | `mons[].now` (`personality`, `otId`, ...); `metLocation`, `metLevel`, `ball` |
| caught · throws · encounters; evolutions; battle record | `mons[].caught`, `throws`, `encounters`, `before`; `evolutions[]`; `battles`, `kos`, `fainted`, `damageDealt`, `damageTaken`, `exp` |
| mvp_rank | derive: by `kos`, then `damageDealt` |

`StatsGame` holds track D's `DexEntry`, so a change to it changes the record's layout: bump `STATS_VERSION`. Not
recorded here: `lives_in` is the ROM's (above), and lessons themselves stay the lessons file. Games from before the recorder aren't
backfilled (the redesign starts from a reset); a game it first sees mid-way gets `recordedSince`, its Pokémon
`before`, and the game's counters, met data and Pokédex flags as they stand.

**Test tools.** `tools/statsdump folder [id...]` prints the games in a stats folder (every field with ids);
`tools/statswire [socket [run]]` asks a fleet served here for its stats the way a remote viewer does;
`tools/statsrun state frames` checks the recorder changes nothing and shows its record (`FLAG=`, `SEED=`, `LESSONS=`,
`OUT=`; `STORY=` and `RUSH=1` play an exam's save as `tools/exam` does, `REMEMBER=` writes a blackout's lesson);
`tools/blackout`, `tools/shiny` and `tools/setflag` make saves that black out, meet a shiny or have a flag set.
