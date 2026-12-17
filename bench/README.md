# bench: benchmarks and stress testing

[English](README.md) | [简体中文](README.zh-CN.md)

Automated performance measurement for `stellaris_perf.dll`. Nothing here is needed to use the plugin.

| Part | What it does |
|---|---|
| `stellaris_bench.dll` | Patches the `IDXGISwapChain::Present` slot in DXGI's swap chain vtable to count frames, and runs one-line commands on the game's main thread at the next frame. Own pipe `\\.\pipe\stellaris_bench`; commands `status`, `pause 0/1`, `speed 0..5`, `saved_random 0/1`, `save <name>` (a local save into the campaign's folder, for comparing the bytes two settings write), `select <fleet id>` (`CInGameIdler::Select` on that fleet, as a click on it: the fleet window opens on it without the mouse), `mouse <x> <y>` / `mouse off` (the engine's mouse position getter answers with that client-area point, so hover tests, tooltips, the cursor and the map's picking follow it while the real cursor stays where it is; `status` reports whether a GUI object is hovered). Engine addresses come from the generated SDK. While it is loaded it also sets the engine's `UseSavedRandom` console variable (found through the thunk that registers it), so a save loaded afterwards keeps its `random_seed` / `random_count` and two runs of the same save simulate the same game, autosave for autosave; the engine otherwise reseeds a loaded game from the clock and runs diverge within days. |
| Stats of `stellaris_perf.dll` | Read-only shared memory `Local\stellaris_perf_stats_<pid>` (`perf/include/perf_shared.hpp`): the settings in effect, `CFleetManagerView::Update` call counts, cache and throttle counters, and the threads running the daily AI update's heaviest country, a save's serialization, the monthly pop-job pass and the month start while they run (`ai_heavy_*`, `save_*`, `jobs_*`, `monthly_*`, for a sampling profiler outside the game). The plugin itself has no control channel; settings only come from `stellaris_perf.ini`. |
| `scripts/dllctl.py` | Loads or unloads both DLLs (remote `LoadLibraryW`; unloading asks the DLL to unload itself, never `FreeLibrary` from outside). The plugin DLL is loaded from its plugin folder, so it finds `config\` and `logs\` there (see below). |
| `scripts/bench_fm.py` | A/B in one continuous run, no save reloads needed. |
| `scripts/ab_setting.py` | A/B of any `stellaris_perf.ini` keys in one running game, ABBA / BAAB groups, reporting wall milliseconds and process CPU milliseconds per game day with a paired 95 % interval. Meant for battles that only last a few dozen days: run it once per group after `game_session.py load`. |
| `scripts/regress_ab.py` | Effect of one arm over the `ab_setting.py` output files of several groups, with group and position fixed effects and a 95 % interval (needs numpy). Results: [RESULTS.md](RESULTS.md). |
| `scripts/game_session.py` | Automatic save loading: starts the game on a chosen save with a chosen set of mods, loads the plugin 5 s after the start and the bench DLL once the engine has started, pauses; `close` ends that game and puts the user's `continue_game.json` and `dlc_load.json` back. It only ever closes the game it started. |
| `scripts/phase_ab.py` | The plugin's phase timing (`phase_profile`) of two settings alternated in blocks of game days in one running game: per kind of day, every phase's mean with a 95 % interval of the difference, and the simulation phases summed. Any ini key, `phase_extra` included. |
| `scripts/save_compare.py` | Checks that an ini key leaves a save file's bytes unchanged: from one paused game, saves with the key off and on (the bench DLL's `save` command) and compares the archives' entries byte for byte. |
| `scripts/stellaris_paths.py` | Finds the game folder (Steam libraries) and the Documents folder; used by the other scripts. |
| `scripts/gui_check.py` | Live check of the GUI caches without the real mouse or keyboard: loads a save, selects the player's largest fleet (`select`), puts the engine's mouse on given points (`mouse`), runs the caches in verify mode and off / on. |
| `scripts/rule_report.py` | Prints `stellaris_perf_rules.csv` (`rule_profile=1`): the time per game rule and cache path, by the rule names the plugin writes. |
| `stress_mod/gen_stress_mod.py` | Generates the stress-test mod (below). |
| `tools/` | WPR profile and report script for hardware-counter (cache miss) sampling. |
| `results/` | One JSON per benchmark run (created on first run, not tracked). |

**Where the plugin's files are.** `stellaris_perf.dll` reads `config\stellaris_perf.ini` and writes `logs\` in the folder
it was loaded from. The scripts use `STELLARIS_PERF_DIR` if it is set, else `build\plugin\stellaris-perf` of a source checkout
(the folder the build assembles), else the installed plugin,
`Documents\Paradox Interactive\Stellaris\plugins\stellaris-perf`. `bench_fm.py` writes the settings it tests into that
`config\stellaris_perf.ini`, and `rule_report.py` reads `logs\stellaris_perf_rules.csv` there. (`stellaris_bench.dll`
is not a plugin; it writes its small log next to the game's exe.)

Why a vtable patch and not an inline hook: two inline hooks on the same function crash the game when unloaded in the
wrong order (one writes back a jump into an already unloaded DLL). Patching a vtable slot does not interfere with
inline hooks of other tools.

## Usage

Build both DLLs (see the main README), then, with the game running and a save loaded (the scripts load the DLLs
themselves; a game started by the launcher with the plugin enabled already has `stellaris_perf.dll`, and `dllctl.py`
sees that):

```powershell
python bench\scripts\dllctl.py load all        # perf and bench into the game
python bench\scripts\bench_fm.py               # 4 ABBA blocks, 60 days per segment by default
python bench\scripts\dllctl.py unload all
```

`bench_fm.py` edits `stellaris_perf.ini`, waits for the new settings to show up in the plugin's statistics, lets
`settle` days pass and then times `days` days. Segments are ordered ABBA, so a steady drift (the game slowing down as
it runs) cancels in the paired differences. Event pop-ups that pause the game are un-paused automatically; gaps of more
than 2 seconds between days are not counted; if an event hides the fleet manager window (fewer than 0.9 updates per
frame) it pauses and asks for the window to be reopened, then measures that segment again. The output is mean,
standard deviation and frame rate per configuration, and the ABBA paired difference with its 95 % confidence interval.

```powershell
python bench\scripts\bench_fm.py --config base:fleet_manager_cache=0 --config fix:fleet_manager_cache=1 --blocks 6 --days 60
python bench\scripts\bench_fm.py --no-fm-check --config off:opinion_cache=0 --config on:opinion_cache=1
```

### Automatic save loading

```powershell
python bench\scripts\game_session.py load b46_2350 --mods none        # points continue_game.json at the save, sets the playset
                                                                      # (none, a file of mod descriptors, or a list), starts with
                                                                      # --continuelastsave, loads the DLLs, waits for the load, pauses
python bench\scripts\game_session.py close                            # closes that game, puts continue_game.json and dlc_load.json back
python bench\scripts\phase_ab.py 24 10 out.json --a trigger_eval=0 --b trigger_eval=1   # 24 blocks of 10 game days, A B B A ...
python bench\scripts\bench_fm.py --reload arena_base --warmup 5 --blocks 10 --days 3 --settle 1 --config ... --config ...
```

- `--continuelastsave` takes two dashes: the engine looks for the option `-continuelastsave` and the command line parser
  strips one leading dash. It reads the `title` in `continue_game.json`.
- `--reload` starts every ABBA block from the same save moment, alternating ABBA and BAAB between blocks. The first
  dozens of days after a load drift non-linearly, so the output also gives an order-adjusted estimate.

Nothing about this machine is assumed: the game folder is found in the Steam libraries (the registry and `libraryfolders.vdf`) and
`Documents` comes from the shell (`scripts/stellaris_paths.py`). Set `STELLARIS_DIR` if the game is somewhere else,
`STELLARIS_PERF_DIR` to use another plugin folder, and `XPERF` for `tools/pmc_report.py` if `xperf.exe` is not on `PATH` or in the
Windows Kit.

## Stress-test mod

`stress_mod/gen_stress_mod.py` writes a mod ("zz perf stress") that reproduces load shapes found in large mods on
vanilla content, without changing gameplay (modifiers are tiny, triggers never match, game rules keep their vanilla
result):

- ship, planet and country modifier storms (a modifier rebuild per change, with and without batching);
- fleet system-entry event fan-out, many global flags, heavier game rules, triggered opinion modifiers, mean-time-to-happen events;
- an arena: a sustained, huge fleet battle in one system, with combat-day loops, per-hit and ship-destroyed events;
- extra AI population with jobs, some unemployment and some vacancies, so migration keeps running;
- event-target-heavy triggers (hundreds of global targets, dynamic `name@this` targets, local targets per ship).

```powershell
python bench\stress_mod\gen_stress_mod.py                       # write the mod folder and register mod\zz_perf_stress.mod
python bench\stress_mod\gen_stress_mod.py --enable              # add it to dlc_load.json (a backup is kept)
python bench\stress_mod\gen_stress_mod.py --disable             # remove it again
python bench\stress_mod\gen_stress_mod.py --help                # every scale knob
```

Remember to run `--disable` when you are done: with the mod enabled the game is far slower than normal.

The generator defaults to `--script_errors 0`. The dynamic event-target checks still resolve the target and
then switch to its owner, system or capital. Those switches must be nested: on 4.6 a suffix on
`event_target:name_@this` can change the dynamic key instead. Regenerate older stress mods before using them
as a clean workload. A warning about missing localization or icons on load is not a runtime script error.

To include script diagnostics, add e.g. `--script_errors 2400` to the generator command. In single-player,
starting at the player's first monthly pulse, the mod schedules 30 daily events per month. Each picks a
random unowned planet and deliberately attempts the invalid `owner` switch N times (0–10,000). This requires
an eligible planet and a human default empire. N counts attempts, not physical lines or even unique messages
in `error.log`. This opt-in workload runs in an event, not in the worker threads that evaluate some mods'
decisions. It consumes randomness and can produce large logs. Use a disposable benchmark save, not a campaign.

A scene for measurements has to stay the same while they run. With the default knobs the arena's battle comes and goes
(the fleets are topped up every 10 days and the player's side runs out of respawns after about 100 days), which hides
any effect smaller than the battle's own swing. A sustained one:

```powershell
python bench\stress_mod\gen_stress_mod.py --ai_pop_mult 3 --arena_period 2 --arena_player_refill_every 1 --arena_player_respawn_max 1000000
python bench\scripts\game_session.py load <a late save> --mods mod/zz_perf_stress.mod
```

Run it for about 120 game days (the arena is set up on the first of the next month and takes two months to settle),
then save it with the bench DLL's `save <name>` command and load that save for the measurements. On a 2350 save of a
huge galaxy this gives 600 to 700 ms per game day against 270 without the mod, about 2,000 ships in one battle, three
times the AI pops, and script triggers at a quarter of the main thread.

## Known limits

- The fleet manager is opened by `--reload` with F9. Without a reload it has to be opened by hand once, and again after
  an event pop-up hides it; the script waits.
- It measures real time: keep the game window in front and not minimised (a minimised game renders no frames and
  commands time out).
