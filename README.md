# FRLG AI

A bot that plays Pokémon FireRed and LeafGreen by itself, as a fleet of six games at once, with a window to watch them
in. It runs the games in the mGBA emulator with no screen of its own, reads what's going on straight from the game's
memory, and decides every button press itself: the story, the gyms, catching for the Pokédex, training a team only as
far as each fight needs to be a near-certain win, and trading between games over an emulated link cable. When a run loses, it starts a new game and
remembers who beat it.

The fleet is six runs: FireRed and LeafGreen, each with Bulbasaur, Squirtle and Charmander.

It works. Runs have beaten the game, Hall of Fame included, and gone on to hold all 150 Kanto Pokémon (a "living
dex": one of each species in the party or a PC box), with nobody pressing a button after the setup below.

![The fleet: six games playing at once](images/fleet.png)

## What you need

- **A Mac.** The viewer is a native macOS app, so the build needs macOS. Apple Silicon is what it's run on. Playing
  flat out, one game runs at about 50x real time per core.
- **Xcode's command line tools** (`xcode-select --install`) and **CMake** (`brew install cmake`).
- **mGBA 0.10.5's source**, the emulator. It isn't in this repo. Get it into `third_party/mgba`:

  ```bash
  git clone --depth 1 --branch 0.10.5 https://github.com/mgba-emu/mgba third_party/mgba
  ```

- **The two games, as ROM files dumped from cartridges you own.** They aren't in this repo and never should be. The bot
  only works with these exact versions, because it reads the game's memory by address:

  | Game | Version | File name, in the project folder | SHA-1 |
  |---|---|---|---|
  | Pokémon FireRed | USA 1.0 | `1636 - Pokemon Fire Red (U)(Squirrels).gba` | `41cb23d8dccc8ebd7c649cd8fbb58eeace6e2fdc` |
  | Pokémon LeafGreen | USA 1.1 | `Pokemon - Leaf Green Version (U) (V1.1).gba` | `7862c67bdecbe21d1d69ce082ce34327e1c6ed5e` |

  Check yours with `shasum -a 1 *.gba`, and rename the files to match the table exactly: the bot looks for those names.

## Getting it running

```bash
git clone https://github.com/jsap7/frlg-ai.git
cd frlg-ai
git clone --depth 1 --branch 0.10.5 https://github.com/mgba-emu/mgba third_party/mgba
# copy your two ROM files into this folder, named as above
./build.sh
```

`./build.sh` builds mGBA once (a minute or two), then the app, `./fr`. After that it only rebuilds `./fr`. Run `./fr`
from this folder: it finds the ROMs, `data/` and `states/` by relative path.

Then pick one:

- **Watch the fleet on this Mac:** `./fr watch` opens the window and plays all six runs in it. The speed buttons in the
  window go 1x, 2x, 4x and MAX.
- **Play with no window,** for a Mac that just runs the fleet: `./fr serve --runs 6`. It plays at the speed last picked in a viewer (kept in `states/fleet/speed.txt`), flat out if none; `--speed 1` (2, 4, or 0 for flat out) sets it.
- **Watch another Mac's fleet:** `./fr watch --remote that-mac.local`. It connects over SSH, so set up key-based SSH to
  that Mac first. The fleet there must be in `~/Development/pokemonfireredai`.

Each new game boots from power-on and plays from the very start, so there's nothing else to set up. The first thing
to try is `./fr serve --runs 1`: one game, no window, and its first save soon appears in `states/fleet/`.

### If it doesn't work

- **`./fr` exits at once and says to put a `.gba` file in the folder.** The ROM isn't there under the name in the
  table, or it isn't that version (`shasum -a 1 *.gba`). Another revision keeps things at other memory addresses.
- **`./build.sh` stops at `cmake: command not found`, or `clang` isn't found.** Install CMake (`brew install cmake`) and
  Xcode's command line tools (`xcode-select --install`), then run it again.
- **The mGBA step fails.** `./build.sh` prints CMake's log (`build/mgba-config.log`). It was built and tested against
  mGBA 0.10.5's source in `third_party/mgba`, so use that tag.
- **`./fr watch` needs a screen.** On a Mac with none (a mini you only reach over SSH), play with `./fr serve` and
  watch from another Mac.

### Running the fleet on a second Mac

`mini.sh` does this for a Mac on the same network, here a Mac mini. That Mac doesn't need CMake: it reuses the mGBA
built on this one.

```bash
MINI=that-mac.local ./mini.sh start    # copy the code over, build there, start six runs in the background
MINI=that-mac.local ./mini.sh watch    # open the window here, watching them
MINI=that-mac.local ./mini.sh status   # running or not, and the end of its log
MINI=that-mac.local ./mini.sh restart  # ship new code: stop (each run saves), copy, build, start where they left off
MINI=that-mac.local ./mini.sh living   # each run's living dex count (of the 150 held), and what it still has to get
MINI=that-mac.local ./mini.sh goals    # what each run says it is doing now: where, money, balls, its goal and why (WATCH=60 stays a minute and prints the changes)
MINI=that-mac.local ./mini.sh stop
```

`SPEED=1` (2, 4, 0) before `start` or `restart` sets the speed; without it, the fleet keeps the one last picked in the viewer. Always set `MINI=`: without it these scripts look for the author's own Mac mini (`Joshs-Mac-Mini.local`).

## Where things are kept

Nothing below is in git. It all stays on the Mac that plays.

- `states/fleet/`: each run's save (`run-01.state`...), its attempt and seed (`run-01.txt`), and the stats of every
  game played (`stats/`). Saves from when a run got stuck (`stuck-*.state`) or lost (`blackout-*.state`) go here too, and the last
  save of a game that ended (a blackout, a click on New game, a save that wouldn't load) as `ended-NN-<seconds>.state`, so a new game's
  first save doesn't overwrite it (a game restored from one is the user's call, never the bot's).
- `states/lessons.txt`: what earlier games learned from losing.
- The log: printed by `./fr serve`. `mini.sh` writes it to `~/Library/Logs/frlg-ai.log` on the other Mac. Among its lines, every ten game
  minutes a run's money goes anywhere: `Run 6 spent ₽46800 in the last 12 game minutes (₽95688 left, 21:38): balls ₽46800; (since this run was
  picked up: ₽52000 spent, ₽31000 come in)`, by balls, healing items, Revives, stones, Game Corner coins, Safari entries, Day Care and other (src/ledger.c).
  A run with no battle in twelve game hours after its Hall of Fame says so (`Run 1: no battle in 12 game hours (₽78, 0 balls, 17:45): Post-game: 14 left, none it can get itself now · ...`),
  and again each twelve (not from a run that holds all 150): a run waiting at a Pokémon Center for what no hunt can get looks like one that's playing otherwise (all six did, for two days).

To start the whole fleet over from nothing, stop it and move `states/fleet` and `states/lessons.txt` somewhere else.

## For agents working on the code

The code is C, apart from the viewer's Objective-C. It's terse, with comments that say why, and uses the game's own
names for things. In `src/`:

| File | What it does |
|---|---|
| `fr.c` | Wraps mGBA: runs frames, presses buttons, and reads the game's memory (the party, maps, battles, menus, flags) using the symbol files in `data/` |
| `bot.c` | The bot: each frame, what it's doing and which button to press. The story steps, healing, shopping, catching, battle choices |
| `team.c` | Battle planning: simulates our team against a trainer's, picks who leads and who trains, and how far |
| `world.c` | The game world as a graph of map areas and the doors between them, for finding routes |
| `dex.c` | The Pokédex plan: every way to get each species, from the game's data, and what to catch now or later |
| `living.c` | The living dex: after the Hall of Fame and the Pokédex's 150, a count of specimens per species (one of each of Kanto's 150 held in the party or PC, each stage its own Pokémon) and how each missing one is got: caught, hatched at the Day Care, evolved from a spare, swapped in from another run, or a one-off |
| `frontier.c` | What's left to do within reach: items, trainers, Pokémon to catch |
| `stats.c` | The stats recorder: reads the game every frame and keeps a record of each game |
| `ledger.c` | Where a run's money goes: each drop matched to what the bag gained for it, said in the log every ten game minutes |
| `fleet.c` | The six runs, each on its own thread: new games, saves, lessons, trades between runs |
| `link.c`, `trade.c` | Two games joined by an emulated link cable, and a trade through the Cable Club |
| `serve.c`, `wire.h` | The fleet served over a socket, for a viewer on another Mac |
| `watch.m` | The viewer window |
| `main.c` | The `./fr` commands |

Things to know:

- **Test changes by replaying a save, not by deploying.** `tools/mk.sh` builds the tools in `tools/` into
  `tools/bin/`. The most useful:
  - `tools/bin/play file.state 100000`: plays a save and prints each goal as it changes. `STARTER=0/1/2` sets the starter
    (Bulbasaur, Squirtle, Charmander) and `LG=1` makes it LeafGreen. `play new` boots a new game instead (`SEED=n`).
    `SLOT=n` plays it as the fleet's run n (1-6) where a game lets a run take only one of two, which the fleet splits by
    run: Mt. Moon's fossil and the Dojo's ball (runs 1, 3, 5 the Helix Fossil and Hitmonlee; 2, 4, 6 the Dome and
    Hitmonchan). It's the run of that game and starter by default. `CARDS=folder` plays it knowing what the fleet's other
    runs would tell it, from copies of their saves in that folder (`run-NN.state` and `.txt`, as `states/fleet/` has them):
    what they own, hold to lend and lack. `PROVIDE` lines say what it makes for the fleet (a species no run holds while a
    Champion lacks it), `KEPT` an evolution it stopped (the fleet's last of a kind that a run lacks). The bot sets the game's
    own options once it has a Pokémon (text FAST, battle scene OFF; battle style stays SHIFT: the plan uses its free switch): the
    `OPTIONS` line at the end says how they stand, `FR_NO_OPTIONS=1` keeps a save's as they are, and `e4` and `exam` write
    them in (`FAST=1`; `EXAM_OLD_OPTIONS=1` for the game's own), since they start in front of a fight. After the Hall of Fame, with
    money short (under ₽30,000) or the Items pocket full, it sells what the bag holds that nothing uses (vitamins, Rare Candies, incense, TMs...: bot.c's VALUABLES) at the nearest
    Mart before its long jobs; `FR_NO_SELL=1` makes it sell nothing, for a save that holds that stock and a scenario that isn't about it.
    The League again for its prize money is off (a loss ends a Hall-of-Fame game, run 3's): `FR_MONEY_REMATCH=1` turns it back on for a test,
    and any rematch, that or Oak's National Dex scene, is put off, half an hour at a time, till the bag holds fifteen Revives and twenty healing
    items of 200 HP and up, or the money above ₽10,000 covers all that's short (the Plateau's Mart fills the rest, and the door looks again). It throws the cheapest ball it holds (Poké, Great, Ultra: `FR_BALLPOLICY=ugp`,
    letters in order, is an experiment's), a legendary's stock is that many Poké Balls' worth of whatever the Mart sells, and a try that runs out
    of balls or wipes the team is put back from the game kept beside the one-off (`FR_NORELOAD=1`: none kept, as a test of the fallback). A trip for
    balls goes to one of the four Marts that sell Poké Balls (Viridian, Pewter, Cerulean, Vermilion) when there's a way from where it is (flown, not
    sailed: from the islands it's the nearest Mart as before), and comes home with fifty. Healing items after the Hall of Fame are bought cheapest per HP
    first and ₽8,000 a visit while the money's under ₽80,000; a run with no balls and no money for them waits at a Center, where the trades come. A one-off's
    battle is put back up to 400 times (then it rests ten game hours), and the log says each put-back and each legendary it counts gone.
  - `tools/bin/catchtest save.state seed frames`: the bot from a save with the game's random state set to `seed`, to catch species `TARGET`
    (national, 146 Moltres by default) and one `RES` line: balls thrown by kind, turns, faints, items used, the outcome. `GIVE="ULTRA BALL=47;POKé
    BALL=100"` sets the bag's counts first, `PARTYFROM=other.state` borrows a party, `MAXTRY`, `VERBOSE=1`, `IDLE=n`: see its top.
  - `tools/bin/selltest save.state frames [out.state]`: the bot at a Mart's counter as if it had just talked to the clerk to sell: plays
    that many frames and prints each goal and the money (the sale on its own: a save in the Mart's menu or its bag).
  - `tools/bin/bag save.state`: what a save's bag holds, each item's count and Mart price (and what the lot would cost at Mart prices: a Mart pays half), money and coins
    (`LG=1` for a LeafGreen save).
  - `tools/bin/warpsave save.state Map x y out.state` (`LG=1`): the player put on a tile of a map, as the game's own warp does it, and saved: a scenario
    at a place the bot would take hours to walk to (Mt. Ember's summit, beside Moltres, for `catchtest`).
  - `tools/bin/cards folder`: what those cards say: each species a Champion lacks, and who holds one to lend.
  - `tools/bin/living folder`: the living dex plan of each run in a folder of saves (`run-NN.state` and `.txt`): how many of the 150
    it holds, and for each species still to get how the plan gets it; `FR_LIVING=0` turns the living dex off for a replay, and
    `FR_TEST_SWAP=1` makes a fleet test line up swaps of whatever the runs hold.
  - `tools/bin/evotest save.state slot species [out.state]`: makes a party Pokémon that species (0: as it is) one EXP short of its
    evolution and first in the party, then plays the bot from the save: to watch the evolution scene, or B stopping it (`FR_KEEPALL=1`:
    every evolution is stopped, as the living dex stops a last specimen). `LG=1 STARTER=n FRAMES=n` as for `play`.
  - `tools/bin/flagval save.state flag...`: the map and position of a save, and each story flag's value (hex or decimal): to see what a
    stalled step was waiting for.
  - `tools/bin/statsdump states/fleet/stats [id...]`: prints the game records. With ids, every detail.
  - `tools/bin/exam`: replays fights against each gym leader, rival and the League, for a win rate. It builds them
    from a late-game save of your own (8 badges, Silph Co done) at `states/exams/base-fr.state`; see the top of
    `tools/exam.c`.
- **A stuck or blacked-out run leaves a save** in `states/fleet/` (`stuck-*`, `blackout-*`) and a line in the log.
  Replay that save with `tools/bin/play` to see what happened.
- **`WIRE_VERSION` in `wire.h`:** bump it whenever the `Bot`, `RunView` or `StatsSummary` structs change. They go over
  the wire to the viewer as raw bytes, so the fleet and the viewer must be built from the same code.
- **Never commit ROMs, saves or mGBA's source.** `.gitignore` already leaves them out.

## Credits and legal

This is a fan project. It isn't made by or affiliated with Nintendo, Game Freak, Creatures or The Pokémon Company.
Pokémon and its characters belong to them. No game data ships here: you supply the ROMs. The code is under the MIT
license (`LICENSE`); that covers this repo's code, not the games, mGBA or the decompilation's names.

- **mGBA** (Mozilla Public License 2.0) is the emulator. It isn't in this repo; `./build.sh` builds your own copy of it
  and links it into `./fr`.
- **`data/*.sym`** are the symbol tables (names and addresses) of builds of [pret's pokefirered
  decompilation](https://github.com/pret/pokefirered). They're how the bot finds things in the game's memory.
- **`fonts/`** holds JetBrains Mono, Space Grotesk and Silkscreen for the viewer, each under the SIL Open Font License
  (the license text is beside each font).
