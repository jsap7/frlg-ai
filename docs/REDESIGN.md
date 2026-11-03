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

## Stats data

Track A's recorder, for the viewer to build against. The structs are in `src/stats.h` (field by field, with
comments); this is the map from the spec (`StatsData.dc.html`) to them, and how the viewer gets them.

**Where it's kept.** Every game is one file, `states/fleet/stats/game-NNNN.bin` (a `StatsGame`, zlib'd, with a
magic/version/size header), named by a fleet-wide id from 1. A slot starting over starts a new file and leaves the
old one, so that folder is the archive; `run-NN.txt` gains the id of the slot's current game. Saved with the run's
save (every minute and on stop), and at once when a game ends. A file of another `STATS_VERSION` is skipped.

**Scopes.**
- GAME: `StatsGame` (everything) and `StatsSummary` (a game in short).
- SPECIES: `StatsGame.species[national]` (`StatsSpecies`), per game; fleet-wide is every run's.
- MON: `StatsGame.mons[]` (`StatsMonRecord`), keyed by personality + OT ID (`StatsMon.personality`, `.otId`).
- SLOT: a slot's games are the archive's with that `slot`; `RunView.stats` (`RunStats`, unchanged) has its totals.
- FLEET: `StatsFleet`: the records and the best time to each milestone, kept by the server.

**Times.** `StatsWhen` is play seconds (the game's clock), unix seconds and frames into the game. `real == 0` means
not yet, or before the recorder ("not kept"). `recordedSince` is the play time the recorder first saw the game (0:
it saw it start). Map ids are `group << 8 | num` (name: `worldPretty(frMapLabel(fr, map >> 8, map & 255))`); items
are item ids (`frItemName`); a Pokémon's met location is a map section (`frMapSectionName`). Durations kept in frames
(60 a second of play): `maps[].frames`, `activity[]`, `huntFrames`, `stalls[].lost`.

**How the viewer gets it** (same calls whether the fleet is here or remote, `fleet.h`):
- Per frame, in `RunView.game` (`StatsSummary`): id, slot, attempt, end, play time, badges and badge times,
  owned/seen, the counters the tiles use, wins/escapes/stalls, team, top level, luckiest catch, where it is.
- `fleetGame(f, run, &game)`: that run's current `StatsGame`. `fleetGameById(f, id, &game)`: any game's.
- `fleetArchive(f, &list)`: every game kept, live ones included, as `StatsSummary`s by id (malloc'd).
- `fleetRecords(f, &fleet)`: `StatsFleet`.
- Remote, each sends a request and returns the last reply: false (0) until one has come, so call again on the next
  redraw. They ask at most once a second each. Wire (version 7): watch sends `G` (i32 run), `B` (i32 id), `A`;
  serve answers `G` (run, zlib(`StatsGame`)), `B` (i32 id, zlib(`StatsGame`), empty if there's no such game), `A`
  (zlib(`StatsSummary[n]`)), and pushes `K` (zlib(`StatsFleet`)) whenever it changes.

**Spec field → where it is.**

| Spec | Recorded as |
| --- | --- |
| game_id; version · starter · seed | `id` (fleet-wide), `slot` + `attempt`; `game`, `starter`, `seed` |
| started_at · ended_at; recorded_since; end_reason | `startedAt`, `endedAt`; `recordedSince`; `end` (`STATS_PLAYING`, `_BLACKOUT`, `_CHAMPION`, `_ABANDONED`) |
| play_s_at_end · frames_at_end | `play`, `frames` (now, or at the end) |
| 1 milestone, play_s · real_s · frame | `milestones[]` (`kind`, `n`, `name`, `at`): badges, the bot's 44 story steps, HM01-07, the Elite Four, Champion, Hall of Fame |
| best_play_s; prev_game_play_s | `StatsFleet.best[statsMilestoneKey(kind, n)]`; the slot's previous game from the archive (`fleetGameById`) |
| 2 end_map · end_xy; end_opponent; end_opponent_mon | `endMap`, `endX/Y`; `endTrainer` + `endFoe`; `endFoeSpecies/Level` |
| end_team; badges/owned/seen_at_end; hof_team | `endTeam[]` (`StatsMon`); `endBadges`, `endOwned`, `endSeen`; `hallOfFame[]` (the party as the Champion fell) |
| 3 team at each badge | `badgeTeams[8]` (`at`, `party[]` with moves, HP and held item) |
| 4 battles_total · wild · trainer; caught_in_battle | `counters[7]`, `[8]`, `[9]`; `counters[11]` (the game's own) |
| gym · rival · elite4 · double; wins · losses; escapes | `gym`, `rival`, `eliteFour` (+ `champion`), `doubles`; `wins`, `losses`; `escapes`, `escapeFails` |
| 5 close calls | `close[10]`, lowest HP first (`hp`, `fainted`, `trainer`/`foe`, `species`/`level`, `map`, `at`) |
| 6 gyms and the rival | `fights[]` (`trainer`, `name`, `kind`, `result`, `turns`, `sentOut[]`, `at`, `frames`); attempts: count the slot's games |
| 7 owned · seen over time | `owned`, `seen`; `dex[]` (play, owned, seen at each change) |
| first_seen; first_caught; encounters_before_catch | `species[n].seen` + `seenMap`; `.caught`, `caughtMap`, `level`, `ball`, `throws`; `.encountersToCatch` (and `.encounters` all game) |
| listed_odds; method; hunt_s | `species[n].odds` + `habitat`; `.how` (`GOT_WILD`...); `.huntFrames` |
| shinies_seen; encounter_tally | `shinies[]`; `tally[]` (map, species, count) |
| 8 money; from trainers; spent by item | `money`, `wallet[]`; `fromTrainers`; `bought[]` (item, count, ₽; `SPENT_SAFARI` the fee) |
| items_found; items_used; balls_thrown | `found[]`; `used[]` (battle, field); `thrown[ball]`, `caughtWith[ball]` |
| 9 fun counters | `counters[]` by `GAME_STAT_*`: 5 steps, 43 ledges, 15 Center visits, 17 Safari, 27 Struggle, 26 Splash, 28 jackpots, 13 eggs, 21 trades, 12 fishing |
| 10 map_seconds | `maps[]` (map, frames) |
| 11 activity_seconds; stalls; heal_trips_per_hour | `activity[Bot.activity]` (frames; fold GYM into story, ITEM into travel, TRAINER into battle, CATCHING into hunt); `stalls[]`, `stallTotal`, `stallLost`, `stallFree`; `counters[15]` ÷ play hours |
| emulation_fps | `fps[]` (one a minute) |
| 12 games[]; by_version · by_starter; records | `fleetArchive`; sum the summaries by `game`, `starter`; `StatsFleet.records[]` (`RECORD_*`, holder, value, second place) |
| hover: per_run_status / per_run_how / shinies | `RunView.owned/seen`; each run's `species[n]`; `shinies[]` |
| hover: identity; species · nickname · level · moves; met | `mons[].now` (`personality`, `otId`, ...); `metLocation`, `metLevel`, `ball` |
| caught · throws · encounters; evolutions; battle record | `mons[].caught`, `throws`, `encounters`, `before`; `evolutions[]`; `battles`, `kos`, `fainted`, `damageDealt`, `damageTaken`, `exp` |
| mvp_rank | derive: by `kos`, then `damageDealt` |

Not recorded here: `lives_in`, `deferred` and `deferred_plan` come from track D's planner; `lessons[]` stays the
lessons file (track C reworks lessons). Games from before the recorder aren't backfilled (the redesign starts from
a reset); a game it first sees mid-way gets `recordedSince`, its Pokémon `before`, and the game's counters, met data
and Pokédex flags as they stand.
