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
(two saves, one scripted trade) before the fleet uses it.

**Later:** in-game saving and soft resets (the bot has never saved in-game); the post-game (Sevii story, breeding,
Cerulean Cave, the roaming beast, the bank, shiny hunting).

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
