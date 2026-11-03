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
  fine, and shown.
- **Team:** inside the cap, the strongest balanced party it can field. No one or two carries; no Route 1 filler
  that's not genuinely among the best six.
- **Blackouts** still end the game (the slot starts a new one). After the Hall of Fame the bot must not black out
  at all, and the bank never battles to that point.
- **Lessons:** "+2 levels to every target per blackout" goes. Blackouts came from relying on one Pokémon's level;
  a lesson should say who beat it and what would have answered them.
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
   different timing (idle frames before it change the game's randomness) for a win rate.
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
