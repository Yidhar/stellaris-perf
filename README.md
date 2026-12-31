# stellaris-perf

[English](README.md) | [简体中文](README.zh-CN.md)

A performance plugin for **Stellaris 4.6.2** (Windows x64, the `-dx11` build): a small DLL that is loaded into
`stellaris.exe` and replaces a few slow engine code paths with equivalent, cheaper ones. It needs no mod and does not
touch save files. It is a plugin of the **Stellaris launcher** (plugin spec v2): the launcher installs it, shows its
settings file for editing, checks that it was made for the installed game build, and loads it when it starts the game.
The repository also contains the benchmark and stress-test tooling used to find and check these optimizations.

| Release file | Contents |
|---|---|
| `stellaris-perf-<version>.zip` | **the plugin folder itself**: `stl-plugin.json`, `stellaris_perf.dll`, `defaults\stellaris_perf.ini`, this README |
| `stellaris-perf-bench-<version>.zip` | `stellaris_bench.dll`, the benchmark scripts and the stress-mod generator (see [`bench/`](bench/README.md)); not a plugin |

## Compatibility

- Works with **one exact game build**: the `stellaris.exe` whose PE timestamp is in the manifest (`game.exe_timestamps`)
  and in the release notes. The launcher does not load the plugin into another build, and the DLL checks it again
  against the SDK and installs nothing on a mismatch. After a game patch the SDK subset has to be regenerated and the
  DLL rebuilt (see [Building](#building)).
- Nothing about the engine is hard-coded: addresses, structure offsets, virtual slot indices and token ids all come
  from an SDK generated from the installed executable (`sdk/stellaris_sdk.hpp`, a subset written by
  `tools/extract_sdk.py`). Every function the plugin hooks and every call instruction it patches is located by a
  structural rule in the Stellaris MCP repository's `tools/sdk_dumper/functions.py` (`sdk::fn`, `sdk::site`), and every
  layout it reads or writes is read out of the engine code that uses it by `tools/sdk_dumper/anchors.py` (`sdk::rt`,
  `sdk::vt`), so a game patch needs a new dump, not new addresses or offsets.
- Mods are fine: the plugin changes how the engine computes, not what scripts or data say.
- Multiplayer works like a gameplay mod: every player needs the plugin with the same settings (see
  [Multiplayer](#multiplayer)).

## Install and use

1. Download `stellaris-perf-<version>.zip` from the [Releases page](https://github.com/Yidhar/stellaris-perf/releases)
   (the `.sha256` file next to it holds the checksum).
2. Put it where the launcher keeps plugins: unpack the zip into
   `Documents\Paradox Interactive\Stellaris\plugins\stellaris-perf\`
   (the zip has no top folder: `stl-plugin.json` ends up directly in that folder). Or unpack it anywhere and install that
   folder with the launcher: `stl plugin install <folder>`, or **Plugins > Install** in the launcher.
3. Enable the plugin in your playset (`stl plugin enable stellaris-perf`, or the Plugins page).
4. **Start the game with the Stellaris launcher** (`stl launch`, or its Play button). The launcher waits for the game's
   window and loads the plugin. Starting the game from Steam or the Paradox launcher starts it **without** plugins; that
   is how plugins work, there is no stand-in DLL or any other loader.

Updates: the manifest names this repository (`update.github`), so the launcher's Plugins page (or `stl plugin update
stellaris-perf`) offers a newer release, checks its SHA-256 and installs it over the old one, keeping `config\`. The game
has to be closed for that, because its DLL is in use.

The plugin folder is the plugin's only place:

| | |
|---|---|
| `config\stellaris_perf.ini` | the settings; the launcher makes it from `defaults\stellaris_perf.ini` and its Plugins page edits it. The plugin checks the file's modification time every 2 seconds and re-reads it when it changed, so settings can be changed while the game runs. A missing file means the built-in defaults. |
| `logs\stellaris_perf.log` | hooks installed, the settings in effect, counters every 30 seconds and on every change |
| `logs\stellaris_perf_rules.csv` | only with `rule_profile=1` |

Nothing is written into the game folder. An old `stellaris_perf.ini` next to `stellaris.exe` (from before the plugin
had its own folder) is copied into `config\` once if `config\` has no file when the plugin starts, and the game folder
copy is ignored from then on. When the launcher already made `config\stellaris_perf.ini` from the defaults, copy your
old settings over it by hand.

Launchers up to 0.1.19 keep the settings file of the first install unchanged on every update, so options added later
are missing from it (they run with their defaults) and old defaults stay. From 0.1.20 on the launcher replaces the file **once** with
the current defaults, keeps the old one in `config\backup\`, and from then on adds new options without touching the values
you changed. With an older launcher, use *Restore default* and *Save* on the Plugins page.

If you build from this tree and keep an INI from 0.10.1 or earlier, a missing `design_batch` means `1`.
To disable scripted weight caching, set **both** `ai_weight_cache=0` and `design_batch=0` under `[perf]`.

## What it optimizes

The settings in `config\stellaris_perf.ini` control the hooks and code patches. With an option off, its hooks
are disabled or pass through to the engine. If you turn off `craft_display`, `craft_exhaust`, `craft_trail_batch`
or `turret_store` during play, the game may need another update or draw to take its objects and buffers back.
The plugin waits for that handover before disabling the corresponding hooks. If it times out, it leaves them
installed and logs why.

### On by default: the answer is the engine's own

- **`has_*_flag` scan** (`flag_simd`, default `1`). The engine compares one flag id per loop iteration against an
  unordered array. `1` answers the same question with an SSE2 scan, 8 ids per compare, never reading at or past the
  array end. `2` also runs the engine's own scan and counts any disagreement. Dynamic `flag@scope` names and unreadable
  containers are left to the engine.
- **Daily flag expiry** (`flag_expiry_skip`). The expiry pass touches only flags that have a timer; containers
  without a timed flag are skipped, since the engine would change nothing there.
- **Per-ship update in small chunks** (`ship_parallel_chunk`, was `fleet_parallel_grain1`). Ten times a game day the
  engine runs a parallel-for over every ship of the game (the per-ship step, which only does work for ships whose fleet
  is in combat) in chunks of `ships / tasks / 3`, about 180 ships on a late save. The ships of a fleet sit next to each
  other in that array, so one chunk can hold a whole battle while the other threads idle and the main thread waits:
  13 to 16 ms per tick in a 2,000-ship battle. A 5-byte patch of the chunk-size clamp sets the chunk to 16 ships: as
  fast as one ship per chunk in a battle (5 to 6 ms per tick) and the cheapest setting outside one (about 0.4 ms per
  tick on a late save; one ship per chunk, the plugin's earlier default, costs 0.9 ms there, the engine's own 0.6).
  This phase runs with random numbers disabled and ships are independent of each other, so which thread updates which
  ship cannot change a result (the engine's own chunking already varies with the thread count). `0` restores the
  engine's bytes.
- **Automatic ship designs** (`design_static`, default `1`). Within a single fitting, reuse the decoded form of
  simple technology prerequisites, checking live levels each time. Constant AI weights need no modifier walk.
  Mode `2` checks the specialized answers and returns the engine result. This setting is independent of `design_batch`.
- **Repeated weights while fitting a ship** (`design_batch`, default `1`). When several slots accept the same
  component, the game can score it many times. The plugin reuses scripted weight factors for just one design
  creation (`Create`, including its normal `Populate`) or one separate refit (`Populate`), both inside and outside
  the AI update. A two-way table also reuses a component's non-constant weight across slots with the same scope.
  No answer carries over to the next fitting, even if the engine reuses the same address. Recursive fittings
  fall back to the engine. The game still creates each design, processes events and draws random numbers in order.
  `0` disables both kinds of reuse during fitting, even with `ai_weight_cache=1`. `2` checks each hit against
  the engine and returns the engine's answer (see [Diagnostics](#diagnostics)).
- **Weapon upgrades after research** (also controlled by `design_batch`). The game can score the same component for
  many empty weapon slots in a single growth stage. Only the weight is reused, not the choice of weapon.
  The check and the subsequent upgrade get separate lifetimes. Adding a component invalidates prior answers,
  even when the array stays at the same address. No answer is shared between designs. Mode 2 rechecks hits
  against the game and reports them under `components_research`.
- **Ordinary gateway rows** (`gateway_prune`, default `1`). Country searches check the complete ordered network
  and keep the first full expansion. Later rows are omitted only if they cannot improve any destination, even on
  hop-count ties. Relays, wormholes, other networks and fleet searches keep their normal traversal.
- **Border distances** (`border_sources`, default `1`). While processing one country pair, searches from the same
  country and source can reuse paths to systems already finalized by the engine. Unsettled destinations still run the
  engine search. The original path writer publishes only the requested path and its subpaths; no search state is
  shared between workers or country pairs. Mode `2` compares distances, hops, exact steps and cache writes, and keeps
  the native result. This does not change fleet pathfinding.
- **Gateway lookup** (`gateway_index`, default `1`). The country-distance and fleet searches reuse a small, thread-local
  index into the game's sorted connection and permission lists. Each shortcut checks the current IDs; uncertain answers
  use the original lookup. The engine still visits the same neighbours in the same order and computes the path costs.
  Mode `2` runs both searches, comparing the cost and the sequence of systems and travel methods. Only the original
  search publishes its result. This diagnostic can be very slow, especially on maps with many gateways.
- **Script triggers evaluated by one loop per tree** (`trigger_eval`). Every node of a trigger (`has_technology = x`,
  `AND = { }`, `NOT = { }`, a scripted trigger) is an object whose virtual `Evaluate` reads the script profiler's
  switch, calls the virtual `IsScopeOk` (a virtual for the class's scope mask, the scope's virtual `IsValid` with a
  pool lookup and another virtual call) and then the virtual `ActualEvaluate`, which for AND / OR / NOT calls the
  children's `Evaluate`. A late save evaluates about 850,000 nodes per game day on the main thread alone (4.4 million
  on the first of a month), and trigger evaluation is 15 % of the main thread there (24 % in a heavily modded scene).
  With this on `CTrigger::Evaluate` is replaced by a loop that knows each trigger class's kind and scope mask (read
  from the 1,180 class vtables when the plugin loads), calls the leaves' `ActualEvaluate` directly, asks the scope's
  `IsValid` once per tree instead of once per node, and skips the check for classes that accept any scope. A wrong
  scope (the engine's error message), a tree evaluated for a tooltip, a class the table does not know and the script
  profiler all go to the engine's own code, and the leaves are called in the engine's order, so the results are the
  same. Measured on the same trees (verify mode, the two taking turns at going first): a tree takes 14 % less time on
  a late save and 10 % less in the stress scene, about 2 % of a game day; 112 million trees compared, no difference
  (see [`bench/RESULTS.md`](bench/RESULTS.md)).
- **Fleet daily update without two unused steps** (`fleet_daily_dead_code`). `CFleet::DailyUpdateSerial` (every fleet,
  every day, main thread) fills a stack array with the fleet's ship pointers that nothing reads, and asks for the
  fleet's leader (a walk over the ships, and for a fleet without one over their armies) only to drop the answer. Two
  one-byte patches skip both; they only read game state, so nothing changes. About 0.8 ms per game day on a late save.
- **Per-ship update for the fighting ships alone** (`ship_combat_only`, experimental, off). Replaces the per-ship
  parallel-for on every tick: one pass over the ship array asks the engine's own `CShip::HasCombat` once per fleet,
  the fighting ships get the random numbers the engine's batch would have given them (from the engine's generator with
  its counter set to each ship's index), and the engine's per-chunk function runs over them alone, on the main thread
  for up to `ship_combat_only_max` ships and through the engine's parallel-for above that. Exact (verify mode `2`:
  15 million ship updates, every number, the fighting set and the counter equal), but measured no faster than
  `ship_parallel_chunk=16`: the pass over 17,000 ships costs 0.16 to 0.23 ms per tick, what the engine's region costs
  when it has nothing to do. Kept for larger ship counts and as a measurement (`3` times the engine's tick, `4` takes
  a different chunk size every tick and times each).
- **Fleet manager window: military power cache** (`fleet_manager_cache`). The template list recomputes every ship's
  full stats each frame only to print a fleet's power. The result is cached inside `CFleetManagerView::Update` alone
  (the AI and the simulation call the same engine function and are not touched), for at most one second of real time
  and never across a game day, keyed also by the fleet's ship array and ship count so a merge or split shows at once.
- **Fleet manager window: reinforcement recalculation throttle** (`fleet_manager_reinforce_ms`, default 1000). With
  the window open the engine reruns the "which ships need reinforcement" pass for 10 ms of every 80 ms whether or not
  anything changed; the plugin lets it run at most once per interval. Display only.
- **The rest of the in-game GUI: military power cache** (`ui_power_cache`). The entry of a selected fleet in the fleet
  window (`CFleetViewEntry::OnUpdate`, once per shown entry and frame), the outliner's fleet rows (ten times a second,
  every fleet) and a fleet's tooltip get the power they show from the same engine function, again asking for every
  ship's hull, armor, shields, evasion and damage from scratch. The fleet manager's cache answers them too, under the
  same limits (one second of real time, never across a game day, the fleet's ship array and ship count in the key),
  wherever the calling thread is inside one of the per-frame GUI updates. The simulation never is: a tick and the
  session's queued commands suspend that context, and the worker threads have none. Display only.
- **Fleet window: the upgrade button's check** (`fleet_upgrade_cache`, default `1`). Every frame the fleet window asks
  each selected fleet's upgrade button whether it is valid, and the button works out the fleet's upgrade cost for it:
  every ship, component by component (resource tables), against the treasury and the income, with the localized cost
  text as the reason. With a large fleet selected that was the largest single item of the fleet window's update.
  The button's call (told apart by its return address; the upgrade command's own check is not touched) gets the last
  answer and reason text back for the same fleet with the same ship array and count, on the same game day, as long as
  no key or mouse button was pressed or released since (and none in the 100 ms before; moving the mouse changes
  nothing), for at most one second. `2` lets the
  engine answer every time and counts how often the kept answer differed. Display only.
- **Galaxy view: the cursor's path check** (`cursor_path_cache`, default `1`). With fleets of yours selected and the
  mouse over a system, the cursor update (for the first selected fleet) and the hovered system icon's indicator (for
  every selected fleet) ask every frame whether the fleet can move there: a path search across the galaxy unless the
  fleet's current path already leads there, only to pick the cursor and the indicator. Those two calls get the last
  answer for the same fleet and system back on the same game day, for at most half a second. `2` verifies as above.
  Display only; the order you give is checked by the engine as before.

  Measured with a fleet of 139 ships selected, per GUI update: the fleet window entry's update 0.95 ms without and
  0.34 ms with the power and upgrade caches; the cursor's path check 0.15 to 0.25 ms, then computed twice a second; a
  hovered system's tooltip 0.2 ms, then built about once in forty updates while the mouse rests. The verify modes found
  no difference in a paused game and two stale tooltips in 122 game days at speed 3
  ([`bench/RESULTS.md`](bench/RESULTS.md)).
- **Which design is a ship's latest** (`design_upkeep_once`, `latest_design_cache`, both default `1`). The engine has
  no version number to compare designs by. Whenever something needs "the latest design" for a ship, it goes through all
  of the country's designs and works out, for each one of that ship size, the design's upkeep of the size's
  `evaluation_resource` (`common/ship_sizes`; energy unless scripted): the highest upkeep is the latest, and a design
  named like the ship's own counts ten times. The fleet window's upgrade button (every frame) and the outliner's fleet
  rows ask that for every design in the fleet, the upgrade cost asks it for every ship, the AI asks it for its fleets
  and for every planet it considers a station for. A design's upkeep of a resource takes the hull's and every distinct
  component's upkeep table, and for each table that has the resource it applies the upkeep multipliers of the table's
  economic category and its parents: with the game's categories twelve linear searches through the country's whole
  modifier, plus the triggers of the triggered modifiers that have a value. So every component with energy upkeep costs
  time each time a design is ranked, more with every modifier, component and design that mods add; taking the energy
  out of the components' upkeep makes that cost disappear, and changes the upkeep and the ranking with it. The plugin
  leaves the tables alone:
  - `design_upkeep_once`: within one design's evaluation those multipliers depend on the category only, so they are
    computed for the first table of a category and reused for the others (for a ship: once for the hull, once for all
    components). Every table's own arithmetic stays the engine's, and so does the result, for every caller on every
    thread. `2` computes them every time and counts differences.
  - `latest_design_cache`: inside the per-frame GUI updates the answers are kept: the latest design for the same
    country, ship size, owner kind, name and flags, and a design's upkeep for the same owner, design stage, modifier
    and resource. For at most a second, never across a game day, and until 100 ms after a key or mouse button was
    pressed or released (until then the GUI keeps what it showed, then it asks once). `2` lets the engine answer every
    time and counts how often the kept answer differed. Display only: a command never gets these answers, because
    the plugin takes the GUI context away while the session runs its queued commands (the engine runs them from
    inside the GUI update when several ticks fit into one frame).
- **Game start** (`startup_log_linear`, `startup_file_cache`, `startup_lookup_hash`, `startup_script_reader`, all
  default `1`). Only the loading of pictures, models and sounds runs on several threads. The script databases (the
  loading bar from 0 to 100%) and everything after the full bar (a dozen steps of `CGameApplication::InitGame`, no
  frame drawn, so the bar looks stuck at 100%) run on the main thread alone: 13 of 24 s in the plain game, 92 of 117 s
  with 24 mods. Much of that is the engine doing simple things slowly; the plugin acts on them as soon as the launcher
  loads it:
  - `startup_log_linear`: the logger turns every `\n` of a message into `\r\n` with one string replace each, which
    moves the rest of the message every time. `CModifier::LogDefinitions` writes all modifier definitions as one 4 MB
    message (`logs/script_documentation/modifiers.log`), 1.6 s vanilla and 3 to 8 s with large mods. The plugin inserts
    the same bytes in one pass; the log files stay byte for byte the same.
  - `startup_file_cache`: the virtual file system asks Windows about one path at a time. "Does this file exist" is
    asked once per search root (the game and every mod), and to read a file it tries to open it under every root in
    turn until one has it. With 24 mods that is 2.1 million questions about 826,000 different paths and 760,000 opens
    that fail. While the game starts, the plugin lists a folder under the game folder, the workshop mods or the mod
    folder once and answers from the listing: the same attributes, sizes, times and error codes as Windows gives, and
    the open of a file that is not there fails at once with the same error. A folder missing from its parent's listing
    is known to be missing without asking. Questions about folders themselves, links and names with letters beyond
    ASCII that the listing does not have still go to Windows. A file the game creates or writes in such a folder
    forgets that folder's listing; a folder it creates, or a file it deletes or renames, starts the listings over.
    Everything is dropped at the main menu's first frame. `2` asks Windows as well and counts differences.
  - `startup_lookup_hash`: linear searches answered without the search. Which of the ~47,000 modifier definitions has
    a token, for every entry of every modifier block read and for every generated modifier being registered (per ship
    size, building, job, resource); an @variable in the global scripted variables; an effect instance's removal from
    the effect database (scanned from the back, where the instance going away nearly always is); and the resolver of
    deferred database references, which walks every reference still waiting for its database (over 100,000 with large
    mods) each time a trigger, effect or other script object is destroyed, looking for the ones that object owns.
    Nearly no object owns any: the plugin remembers which objects registered one and skips the walk for the rest.
    `2` runs the engine's search as well and counts differences.
  - `startup_script_reader`: the script reader's own slow spots. Two lookups by key compare strings one object at a
    time: a trait (the key against every trait of every trait group: 700,000 lookups in the plain game, 2.5 million
    with the 24 mods) and a static modifier (asked for every entry of every modifier block read, nearly always to
    find none); both are answered from a table key -> first object that follows the engine's arrays as they grow,
    and a hit is checked against the object that is there now. The reader of an @variable has a second copy of the
    scan over the global variables; `startup_lookup_hash`'s table answers it. A scripted effect or trigger that
    takes arguments is compiled once per different call, from its text with every `$ARGUMENT$` replaced: the engine
    replaces them one at a time and copies the whole text three times for each (134,000 texts with 1.27 million
    arguments with the 24 mods, 119 MB of results); the plugin builds the same text in one pass. An `inline_script`
    gets its parameters through `ReplaceAll`, one occurrence at a time, each moving the rest of the text; one pass
    here as well (the engine still parses an inline script's text again at every use). And the lexer's table of
    token names is emptied and filled again (10,000 built-in names and every name the scripts added, 130,000 with
    the 24 mods) whenever a name is asked that it does not have yet; the plugin adds the missing names instead.
    `2` does both ways and counts differences.

  Measured on 4.6.0, started directly, two starts each way, the plugin loaded 5 s after the start (as the launcher
  does), engine start-up time: vanilla 23.2 s to 16.0 s; Ancient Empire alone 53.4 s to 26.9 s; a 22-mod playset
  54.9 s to 25.4 s; that playset with two more large mods 118.1 s to 47.4 s. The verify modes found no difference
  (with the 24 mods: 2.85 million file answers, 126,000 skipped walks, 264,000 modifier lookups, 2.5 million trait
  lookups, 134,000 generated texts), and the script documentation logs are byte for byte the same.

  The plugin's own hooks (about 55) are enabled in one pass when it loads: MinHook suspends every thread of the game
  for each enable, about 0.3 s apiece while the game starts, so one by one they took 9 to 17 s; now about 0.2 s.
- **Tooltips kept instead of rebuilt every frame** (`tooltip_cache`, default `1`; `tooltip_cache_ms`, default 250).
  Every frame the tooltip manager resets its tooltip and asks for the content again, first the hovered GUI object's
  tooltip handler, then the idler (the map and what lies on it), only to compare the answer with the text already on
  screen. A ship's tooltip writes out every component for it (each weapon's damage lines, the cost and upkeep resource
  tables, all localized); a fleet's walks its ships. Both requests are virtual calls made at one place each; the plugin
  hooks those two call instructions (six bytes each, located by the SDK) and keeps what the provider last put into the
  tooltip and what it returned. The same provider asked about the same object gets that back as long as nothing that
  could change it has happened: no key or mouse button pressed or released since it was built and none during the
  last 100 ms, the mouse where it was, the same game day and plugin settings, and at most `tooltip_cache_ms` of real
  time. The rest of
  the manager's update (hover timers, the comparison, placing the window) runs every frame as before. `2` asks the
  provider every frame anyway and counts how often the kept content would have differed. Display only: while the game
  runs, or after a change that needs no input, a tooltip can be up to `tooltip_cache_ms` behind.
- **Large-block recycler** (`alloc_cache`, `alloc_cache_mb`). In a big battle the engine builds and frees several
  hundred-KB arrays per fleet on every combat tick (the targeting tables), each with a plain `operator new` / `free`
  pair, so every tick takes cold memory from the heap and gives it back. The plugin hooks `operator new` and `free`
  and keeps the last few blocks of 128 KB and more that each thread freed (up to `alloc_cache_mb` per thread, 8 MB by
  default); the next request of that size on the thread gets the same block back, still warm in the core's cache. The
  blocks are ordinary heap blocks without a header, so the engine can free one at any time, also after the plugin is
  gone, and a block's contents are never assumed to be zero (`operator new` does not promise that either). A block is
  only reused when the heap still reports it large enough. Switching the key off removes the hooks and returns the
  cached blocks to the heap.
- **Combat target notifications** (`combat_target_wake`). On by default; if disabled at launch, restart to enable. At speed 5 on the tested 15-worker pool, keep two initial signals for joined combat candidate batches. The game still submits all tasks and waits for each one.
- **Strike craft at capacity** (`carrier_full_fastpath`). Outside combat, the plugin checks the current
  modifiers and skips the update only if both the craft count and launch timer are already at their limits.
- **Empty combat participant entries** (`participant_empty_build`). When all seven arrays own no storage
  and the home slot is vacant, the plugin constructs the empty value directly. Collisions, resizing and
  nonempty entries still go through the engine. Both options default to `1`; `2` verifies the shortcut
  against the engine and keeps the engine's result.
- **Combat participants shared, not copied** (`combat_no_copy`). The engine's parallel ship update looks up each
  ship's fleet in its combat-participants table and, for a fleet that has an entry, deep-copies the entry (seven arrays,
  each as long as the number of ships in the system) for every ship, only to pass it as a read-only argument to
  `CShip::MicroUpdateParallel`, and frees the copy again. The plugin patches that copy away (an 11-byte code patch
  found by its byte pattern, which must match exactly once): the callee gets the table's own object and the code that
  would destroy the copy is skipped. The table is not changed while the ships are updated, so every ship sees the data
  it saw before. The patch is written and removed only between ticks, while the worker threads are idle.
- **Less modifier work inside a colony's monthly pass** (`colony_monthly_batch`, default `2`). The colony monthly
  pass (`CColony::MonthlyUpdateSerial`: migration, growth, assembly, decline, with amounts the parallel demography pass
  computed beforehand) changes pop-group sizes one group at a time. Every change invalidates the colony's modifier node,
  and the node is rebuilt on demand by the next reader: the triggers of the events the change fires, the refresh the
  engine forces after each change (node, then the cached amenities, crime and stability, then another invalidation), a
  new pop group's refresh — about 1,300 rebuilds of the node per month start on a late save, plus a few runs of the
  modifier manager's flush inside the passes. `1`: the forced refreshes are skipped while a colony's own pass runs and
  done once when it ends, in the engine's order, and the manager's flush is held during a pass (its dirty nodes are
  rebuilt by the next flush after it); readers rebuild a dirty node on demand, so nothing a script or the engine reads
  changes. `2`: in addition the colony's node is frozen during its own pass: every read of it from inside the pass
  (event triggers on `on_pop_growth` and the like, the pass's own code) gets the node as it was when the pass began;
  it is rebuilt once at the end and the colony invalidated again, so whatever was computed from the frozen node is
  rebuilt afterwards. Deterministic, so two clients that both run it agree. What differs from the engine in both
  modes: a colony whose amenities or housing tier moves during its own pass gets the stability that goes with the tier
  from before the pass (the engine: from before the pass's last change), and an `on_pop_growth` / `on_pop_purged`
  event reading the cached values sees the pre-pass ones. Measured on a late save, the month-start monthly update in
  two runs of 36 and 72 month starts: `0` 370 / 397 ms, `1` 358 / 387 ms, `2` 345 / 349 ms (see
  [`bench/RESULTS.md`](bench/RESULTS.md)).
- **Monthly pop-job assignment once instead of twice** (`pop_jobs_single_pass`). `NColonyUpdate::MonthlyUpdate`
  calls `NPlanetJobs::UpdatePopJobs` over all colonies twice in a row with the same arguments: the second call is one
  more fixed-point iteration over what the first changed (pop groups the first collapsed or promoted keep the jobs
  they were given; the modifiers the first invalidated, through job checksums reaching the country's economy, are
  rebuilt and can move job slots and workforce; the few job weights that read the assignment, such as the zoo animals'
  `num_assigned_jobs` and healthcare's `free_amenities`, see the new one). The engine's own daily recompute of a colony
  whose buildings changed is a single pass. With this on the second monthly call is skipped (and the second of the
  pair in the cheat-mode daily variant): the month's assignment is the first pass's, and the next recompute picks up
  whatever the second would have changed. Deterministic, so two clients that both run it agree. On a late save the
  first pass takes 64 ms of a month start and the second 32 ms (`phase_callers`); measured in one run with the
  setting alternating from month start to month start (36 month starts), the month-start monthly update is 346 ms
  off and 310 ms on (medians 336 / 298; see [`bench/RESULTS.md`](bench/RESULTS.md)).
- **Faction support and approval once per month start** (`pop_faction_batch`, default `2`). Every time pops move
  between groups (the collapses and promotions of the pop-job pass, growth, migration), the engine runs
  `CPopFaction::UpdateSupportAndApproval` for every faction the group belongs to: `CalcSupport`, then `CalcApproval`
  over the faction type's scripted demands (triggers), then the member groups invalidated when the approval changed.
  On a late save that is 325 calls in one pop-job pass for 55 factions, 19 % of the pass; nothing in the window reads
  a faction's support or approval (the promotion loop decides by precomputed category flags, the job scripts and the
  growth and migration code do not read factions). With this on the calls inside a window are recorded and run once
  per faction when it ends: `1` the window is each pop-job pass, `2` the whole monthly colony update. The values are
  those of the same final state (verify modes `3` / `4` run the engine's calls and then check every touched faction
  against a recomputation from the final state: 0 mismatches in 1,400 checks); a faction whose values changed and
  changed back inside the window is not invalidated then, and a mod script that read them inside the window would
  see the values from before it. Measured on the late save: the first pop-job pass 69 ms with the engine's calls,
  57 ms with `1`, 51 ms with `2` (the recomputation then takes 3 ms at the end of the monthly update); over 36 months
  alternating monthly, the month-start monthly update 345 ms off and 335 ms on with `2` (medians 326 / 313).
- **No forced modifier refresh for the pop groups a promotion creates** (`pop_jobs_node_batch`, default `2`). When
  the pop-job pass promotes pops into a group that does not exist yet, the engine creates the group, moves the pops
  and then refreshes two modifier nodes at once, the source group's and the new group's (`CModifierNodeBase::Update`,
  which the next reader of a dirty node would run anyway). Each refresh rebuilds the colony's and the planet's node
  first, and a group's rebuild makes them dirty again, so every new group costs those two rebuilds (scripted
  triggers): on a late save 134 new groups per pass, 6 ms of a 50 ms pass. Nothing in the rest of the pass reads a
  pop group's node (the promotions decide by precomputed category flags), and watched over the month that follows,
  half of the nodes refreshed are never read before the next pass (the source groups emptied by a whole-group
  promotion, which are dead from then on, and groups nobody consults), a tenth are rebuilt by the modifier manager's
  flush, the rest on demand by a reader inside the monthly update. With this on the two refreshes are skipped and the
  nodes left dirty for their next reader, as any node the engine invalidates; deterministic. `1` instead rebuilds the
  nodes once each when the pass ends (the same values, from the pass's final state), which measures no gain because
  the colony and planet rebuilds repeat; `3` is `2` plus the statistics of who rebuilds the nodes later. Measured on
  the late save from the same load: the first pop-job pass 49.8 ms with the engine's refreshes, 41.4 ms without, and
  the readers that rebuild the nodes later take 2.3 ms per month; over 36 months alternating monthly, the month-start
  monthly update 301 ms off and 296 ms on (medians 298 / 300: within the noise of that measurement, see
  [`bench/RESULTS.md`](bench/RESULTS.md)).
- **The pop-job pass's colony refresh loop** (`pop_jobs_flush_first`, experimental, off). Every pass starts by
  refreshing every colony's modifier node, one after the other on the main thread, and after the colony monthly pass
  every colony's node and its planet's are dirty (a colony's invalidation also invalidates its planet, and each
  rebuild of one re-invalidates the other): on a late save 317 of 560 colonies rebuilt with their planets, 8.8 ms of a
  42 ms pass, three quarters of it the planets. `1` runs the modifier manager's own parallel flush before the pass so
  the loop finds the nodes clean: the loop drops to 1 ms, but the flush, which rebuilds every dirty node of the game
  (thousands of pop groups too), costs 13 ms. `2` skips the loop: the pass is 9 ms shorter and does not rebuild the
  colonies on demand (it works from their last rebuilt state), and over the month that follows the colony rebuilds
  rise by a quarter and the planet rebuilds by a third (the daily flush rebuilds them again). Neither pays; both are
  kept for measurement, with the counts of colony and planet rebuilds by context in the statistics line
  (`node_rebuilds_*`): on the late save the planets alone are rebuilt about 1,260 times a day, 14.5 ms of thread time,
  and 3,250 times more at a month start.
- **No country-wide modifier cascade when the country's modifier did not change** (`modifier_cascade_gate`, default
  `2`). A country's modifier node is invalidated several times a day: its daily update when a faction's support or
  approval moved, the relay network update when the set of systems in the network changed, a planet's daily update,
  the daily pop-job recompute, leader and starbase changes. Every invalidation marks all of the node's children dirty
  at once (`CModifierNodeBase::InvalidateChildren`, every category): the planets (colonized or not), pop groups,
  fleets, ships, armies, starbases and leaders of the country, and the modifier manager's next flush rebuilds them
  all: on a late save 10,000 rebuilds and 15 ms of wall time a day, over 90 % of them producing the modifier the node
  already had, while the country's own rebuilt modifier is identical nine times out of ten. The same for the relay
  network node, a parent of every planet. With this on the cascade from the country's main node and from the relay
  node is held at its three call sites: the node is rebuilt at once on the invalidating thread (the engine's daily
  path rebuilds it right there anyway) and its children are invalidated the engine's way only when the rebuilt
  content differs from the content they were built from (the entries by type and the source records' multiplier,
  category and name content, compared as sets). Deterministic. Measured on the late save: 11 held invalidations a
  day, 93 % with the content unchanged; the daily flush drops from 10,100 to 3,500 rebuilds and from 15 to 7.5 ms of
  wall time; over 36 months alternating monthly, a normal day's `DailyUpdate` 75.2 → 67.3 ms (medians 57.1 / 53.2) and
  the day 195.9 → 188.3 ms (medians 179.3 / 175.2), the month-start monthly update 294 → 284 ms. What differs from the
  engine: a child whose own inputs changed without an invalidation of its own, which the engine refreshes through the
  next country-wide cascade, keeps its modifier until its next invalidation or the next change of the country's
  content: about seven nodes a day on the late save, colonies and planets mostly (see
  [`bench/RESULTS.md`](bench/RESULTS.md)). `1` holds only the invalidations made on the main thread (the relay network
  update runs in a parallel task; its invalidations keep the engine's cascade), `3` counts without holding, `0` is the
  engine's.
- **The daily AI update's countries heaviest first** (`ai_parallel_lpt`, experimental, off). `UpdateAIParallel` is a
  parallel-for over the `CCountryAI` array: its tasks take the countries one by one from a shared counter, in array
  order, and the main thread takes its share and then waits for the last task. With this on the plugin's hook of the
  per-country update processes, when the parallel-for reaches array slot i, the country that ranks i-th by the cost
  measured the day before (longest-processing-time order); every country is still updated exactly once per phase, and
  the update neither draws random numbers nor touches shared game state (the engine forbids both during the phase),
  so the result does not depend on the order. Measured: no gain, because on a late save the phase *is* the heaviest
  country's update: 78 countries, 16 in flight at once, all per-country updates together 58 ms but one empire's 18 ms
  alone, and that one is taken in the first wave either way (see [`bench/RESULTS.md`](bench/RESULTS.md)). The
  stats line compares the phase with its heaviest country only when `ai_parallel_lpt` or the frame wait
  diagnostic is active. By default the plugin does not time individual countries.
- **Scripted weights outside ship fitting** (`ai_weight_cache`, default `1`). The AI's choices (ship design components,
  buildings and districts, techs, resolutions, operations) are scored by scripted weights (`ai_weight`, `weight`,
  `ai_will_do`: a base and modifiers with triggers), all evaluated by `CMeanTimeToHappen::GetRawFactor(weight, out,
  scope)`. One ship design alone evaluates every candidate component's weight for every slot it could go into, twice
  (`AddSectionComponentsToShipDesign` runs the weapon and utility passes twice per growth stage, then upgrades), so
  the same (weight, scope) pair is evaluated many times in one country's update, and the heaviest empire's update spends
  about a tenth of its time there. During the parallel AI phase the game state does not change (the engine closes
  global state access and forbids random numbers), so a pair whose scope names only game objects by id gives the same
  factor all phase long. The phase cache is used only during a country's AI update, outside ship fitting,
  and never if any scope slot contains a local object. The engine can change a local object or reuse its address
  within the phase. During fitting, `design_batch` alone controls reuse, even on AI workers. Both caches are
  per thread and require the weight and the full identity of all four scope slots (self, from, root and prev:
  type, id and local address) to match, not just a hash. Neither caches scopes with parameters or saved event
  targets. **Versions 0.4.0 to 0.10.0 could answer with
  the factor of another object**, because an address counted for the whole phase and two different objects could share
  one key; the AI then sometimes chose other ship components than the game would have. Fixed in 0.10.1: 14.9 million
  answers compared with the engine's own evaluation on two late saves, no difference. In an earlier 120-day test
  on a heavily modded save, the variants alternating daily, the AI phase's scripted weights took 160 ms of thread
  time a day with the cache and 178 ms without (paired difference 18 ms, 95 % interval 2 to 34); the phase's own length
  did not change measurably, the work being spread over the worker threads.
- **Nested parallel-fors of the AI update run inline** (`ai_nested_inline`, experimental, off). Parts of a country's
  AI update (the economic forecast among them) start a parallel-for of their own from the worker thread that runs the
  country, about 36 per phase on a late save; its tasks go to the scheduler where the other workers are busy with
  their own countries, and the forking thread spin-waits for them (5 % of the heaviest empire's update in the sampled
  profile). With this on the plugin's hook of the parallel-for descriptor's constructor sets the task count of a
  descriptor built inside a country's update to one, so the engine takes its own serial path and the thread runs the
  whole range itself; same results, a parallel-for's chunks are independent of each other and of the thread. Measured
  on a late save (36 months, alternating monthly): the daily AI phase 15.58 ms off, 15.54 ms on (medians 14.4 / 14.1,
  90th percentile 27.4 / 26.6), within noise; the work the thread now does itself replaces the wait almost one for one.
- **Save files formatted without printf** (`save_fast_format`). A save is written as text by one thread while the
  game waits (about 0.6 s on a late save, half-yearly for the autosave). Every number goes through the engine's
  `sprintf` / `snprintf` thunks into the C runtime's printf machinery: `CToken(int)` with `"%d"`, `CToken(unsigned)`
  with `"%u"`, `CWriter::Write(CToken)` with `"%s%lld.%0.5d"` for fixed points, `CToken(CFixedPoint)` with
  `"%0*lld"` and `"%lld.%s"`; in the sampled profile of the serializing thread the runtime's printf engine is about a
  quarter of the serialization. The plugin hooks the two thunks and produces those formats (and `"%s"`, `"%lld"`) with
  plain integer-to-decimal code; every other format goes to the runtime as before. The text is identical: when the
  plugin loads, each fast format is checked against the runtime on a battery of values (zero, signs, extremes, every
  padding width) and is only used if every byte and the return value match. Measured on a late save over 72 months
  with the setting alternating per autosave: the save phase 617 ms off, 572 ms on per autosave (medians 613 / 569),
  20 million numbers formatted by the fast paths (see [`bench/RESULTS.md`](bench/RESULTS.md)).
- **Save files written without the per-token machinery** (`save_fast_writer`). Each piece of the text (indentation,
  key, `=`, value, newline) becomes a temporary `CToken` (a copy into a 256-byte hybrid array with a grow check), is
  written through `CWriter::Write(CToken)` as a C string (`strlen`), and lands in `CMemoryFile::WriteData`, which asks
  the file its size through a virtual call and calls `CBlob::Append`, which calls the grow check and the runtime's
  `memcpy`, for one to a few bytes each time: 31 million such writes per late save, the indentation one of them per
  tab. A quoted string is first copied into a `CString` and scanned twice for the characters to escape. In the sampled
  profile that machinery, not the formatting, is the larger half of the serialization. The plugin hooks five
  functions: `WriteData` appends in place when the blob has room; a token, a key and the indentation are written
  straight from the engine's own token table, the indentation as one run of tabs; a quoted string without a quote or
  backslash in it is written with its quotes in one piece (the engine's escaping path otherwise). Binary writers and
  files that are not plain memory files keep the engine's path. The bytes are the same: from one paused late game,
  saves with the setting off and on are identical, 100.6 MB of gamestate (`bench/scripts/save_compare.py`). Measured
  over 72 months with the setting alternating per autosave: the save phase 677 ms off, 375 ms on per autosave (medians
  669 / 361), the autosave day's wall time 1543 ms to 1245 ms.

### On by default: display timing

- **In-game render timer** (`render_rate`, default `60`). The 60 Hz timer favours smoother motion. In
  [tests on 4.6.2](bench/RESULTS.md#changing-the-refresh-timer-render_rate-stellaris-462), it raised the frame
  rate from 27.8 to 52.0 fps at speed 3 in 2200 with no measurable change in time per game day. At speed 5
  in 2350 it raised 24.5 to 41.1 fps, but each day took 14% longer. At 120 Hz we saw 65.2 fps and 41% more
  time per day. Both comparisons are against the engine's timer.

  For the fastest simulation, set `0` to use the engine's timer (30 Hz when `refreshCap=0` in 4.6.2).
  Positive values specify Hz; `-1` follows the game's `refreshRate` field. Higher rates can look smoother but
  leave less main-thread time for simulation. This controls when ordinary and inserted frames are due, not
  the fps you will get. It does not write graphics settings or `settings.txt`.

- **Leaving a large battle** (`system_exit_batch`, default `1`). When the view leaves a system, the game destroys its
  particles, meshes and strike crafts one by one and searches an unsorted list for each of them, so the time grows with
  the square of their number. The plugin finds each object through a table and closes the gaps in the list once at the
  end. The lists keep the same objects in the same order, and destruction itself is still the game's own. In a fight
  with 240,000 particles and 32,000 strike crafts the exit froze the game for 11 to 17 seconds and now takes about 0.5.
  Leaving an ordinary system takes the same few frames as before. Mode `2` also compares every list with what the
  game's loop would have left (slow, for testing).
- **Strike craft trails** (`craft_trail_batch`, default `1`). The game gives each strike craft's trail three small vertex
  buffers, writes one of them whenever the craft moves and draws it with a call of its own: tens of thousands of
  writes and calls per frame in a large fight. All trails use the same shader and states and are drawn in a row, so the
  plugin joins the strips into one or two large buffers and draws them with one call each: the same triangles, in the
  same order. In two running battles with 33,000 and 42,000 crafts frames were 30 and 36 ms (9%) shorter. New crafts
  get no buffers of their own, so entering such a fight takes under one second (1 to 6 with only this option off, 10 to
  18 in the plain game) and several GB of memory are saved there. If a large buffer cannot be had, each craft's own
  buffer is written and the game draws as usual. Mode `2` draws the game's way and compares the joined strips with the
  crafts' data, their buffers and now and then the picture (slow, for testing). Setting `1` to `0` during a large
  fight stops the game for a few frames, because every craft needs buffers of its own again.
- **Strike craft lookup** (`craft_lookup`, default `1`). When a strike craft shoots, the game looks for the shooter's
  graphics by walking the list of every craft on screen from the front. The plugin finds the entry through a table of ids.
  It follows the two engine functions that add and return crafts and rebuilds the table whenever the list's length says
  that something else has happened. It saved 20 ms (5%) per frame in the battle with 42,000 crafts and nothing measurable
  in the other, where the game does this search far less often. Mode `2` compares every answer with the game's own search and uses
  the game's (slow, for testing).
- **Strike crafts in flocks** (`craft_display`, default `2`). For every strike craft on screen the game keeps a tree of objects
  (hull, engine flames, trail) and moves them one after another. The plugin keeps the crafts of a battle in compact arrays, moves
  them on several threads, and hands the finished matrices to the drawing. `1` shows the paths the game itself would show; `2`
  lets the crafts fly in flocks: they keep their distance, follow their neighbours, bank in turns, and stay close to where the
  battle has them (`flock_*` settings, taken over at once). Only the picture changes: shots, targets, hits, losses and saves are
  the game's. Crafts built in a way the plugin does not know, for example with something a mod has attached to them, are left to
  the game. `0` turns it off, also while the game runs; `3` shows the game's own display and compares it with
  what `1` would show.
- **Strike craft engine flames** (`craft_exhaust`, default `1`). Some ship sets give every strike craft five to seven particle
  emitters. The game simulates each particle of each of them every frame and copies all of them to the graphics card. The
  plugin runs the game's own simulation once per kind of flame, keeps what 512 particles did from birth to death, and lets
  the graphics card look up which of them are alive for each craft, from its place and the time. Number, size, colour and
  movement of the particles are the game's; which particle appears when differs. This only helps strike crafts whose flames
  are particles: in the base game those of the crusader, mindwarden and psionic ship sets, and those mods build the same
  way. The flames of ships and the effects of weapons are not touched. Kinds of flame the plugin cannot do stay the game's,
  with the reason in the log. Needs `craft_display` `1` or `2` and `particle_batch`. `0` turns it off, also while the game runs.
- **Models drawn together** (`mesh_instances`, default `1`). For every hull, turret and other model the game writes a small
  buffer, binds it and issues a draw call. The plugin writes the values of the whole list into one large buffer, on
  several threads, and draws neighbours in the list that differ in nothing but those values with one call: the same
  triangles, in the same order. The shaders for that are made in memory from the text the game itself compiles, in the
  background; until a pair is ready, or if a mod's shader has a form the plugin does not know, those models are drawn
  one by one as before. The compiled shaders are kept in the plugin folder, `data\shader_cache`, so the next start only
  reads them. Deleting that folder is safe. It needs Direct3D 11.1, which every supported Windows has; without it, or
  when the driver refuses a buffer, the game draws. The game has to start with the plugin: injected later, it has not
  seen the shader texts. Mode `2` draws one pass in seventeen both ways and compares the pictures byte for byte (slow,
  for testing).
- **Ships with very many turrets** (`turret_store`, default `1`). Some mods have super-large ships with several hundred turrets
  each. The game keeps a handful of objects for every turret and goes through all of them five or six times a frame, on one
  thread, even when nothing fires. For ship sections with many turrets (`turret_store_from`, default 16) the plugin keeps them
  in one compact table, turns them on several threads, and writes their matrices straight into the buffer that `mesh_instances`
  draws from; the game's own walks see one turret of each kind and those that fire, charge or show an effect at the moment.
  Turrets keep turning, aiming and firing. The direction shown can differ slightly from the game's, because a spot that many
  turrets aim at is looked up once per frame. Battles and saves are not affected. Ships with fewer turrets, and turrets of a
  form the plugin does not know, stay with the game (the reasons are counted in the log). When the plugin cannot draw a list
  itself, it hands every turret to the game's own drawing, so none disappears. `0` turns it off, also while the game runs; `2`
  lets the game do everything and compares the table with it.
- **2D tree prefetch** (`frame_tree_prefetch`, default `1`). While inserting a frame on the main thread, the plugin uses
  the previous walk's address order to ask the CPU for node memory 24 visits ahead. Only prefetch instructions
  use these predictions. The game still follows the current links, checks visibility and clipping, and builds
  and submits the draw list every frame. Moving a window or changing the list can waste a hint, not reuse a
  previous answer. The first walk and the part beyond 65,536 visits run without hints. Mode `2` also counts how
  often the address at a given position changed. It does not draw twice. The plugin checks the bytes of the
  loop and visibility call at load time. In [three saves](bench/RESULTS.md#2d-tree-prefetch-stellaris-462)
  the walk itself took about half as long, not the entire frame.

- **Particle batches in large battles** (`particle_batch`, default `1`). The engine draws neighbouring emitters of one
  particle type together only while their two scale values are bit for bit the same. In a large fight most of them
  differ only by rounding (at most 4 steps of a float), so nearly every emitter becomes its own draw call. The plugin
  keeps such emitters in one batch. It does this only for particle types whose every layer it has just seen drawn
  as purely additive, without depth writes, in the same pass; all others keep the engine's batches. No particle is
  skipped, simplified, reordered within its layer or reused from an earlier frame. Mode `2` also compares every
  instance and matrix with the engine's own batches (slow, for testing).
- **Particle scales computed once** (`particle_scale_once`, default `1`). For an attached emitter the engine computed
  the scale twice in a row and overwrote the first result unread. The first computation is skipped. Mode `2` checks this at
  every emitter.
- **Memory hints while drawing particles** (`particle_prefetch`, default `1`). The loop over a type's emitters spends
  most of its time waiting for memory. The plugin asks the CPU in advance for the data of the next four emitters. These are
  hints only: what is drawn, and in which order, does not change.

  With all three, frames in the two measured extreme battles (about 2,000 ships fighting in the larger one, 370–800 ms
  per frame) were about 30% shorter: 377 to 254 ms paused and 515 to 363 ms running in the cleaner of the two. The
  gain falls with the number of particle emitters on screen (about 10% with the camera close in), and in ordinary views
  there is no measurable difference. Most of it comes from the batches and the memory hints. Measured on one machine
  (Ryzen 9 7950X).

- **Galaxy map interpolation** (`galaxy_decouple`, on by default). On the galaxy map the game draws a source frame
  ten times a second (`galaxy_keyframe_hz=10`), and a second D3D11 device fills in between two of them at the
  display's rate, so the picture stays smooth however long the game's own frames take. It is for the picture only: no
  faster simulation could be measured, neither against native drawing nor with 10 against 30 source frames. While there is
  input in the game's window or the camera moves, the source rate is at least 30 Hz. Icon groups move together, the
  sky is treated separately and the HUD is the newest one. The picture stops at the last frame if the game stalls.
  Set `galaxy_decouple=0` to return to native rendering; allow about two seconds for a reload. This does not change
  the normal `render_rate` setting, which applies wherever the game draws by itself (inside systems only with
  `scene_thread=0`, see below).

  Allow roughly 0.5–0.6 GiB of extra video memory at 1080p. The prototype measured about 47 ms of
  additional camera latency (68 vs 21 ms). During a pan, clicks can miss by tens of pixels because the
  engine still picks against its current camera. Stop before selecting. Heavy mods may see no speedup.
  Requires windowed or borderless DX11 and DirectComposition. System views, exclusive fullscreen,
  unsupported layouts or devices and insufficient memory use native rendering. Compatibility
  with overlays (Steam's included) is not guaranteed: what they draw may stay hidden behind the interpolated map.
  The video memory is given back 3 seconds after you leave the map, or 8 seconds if at least 1 GiB is spare, so that a
  short look into a system does not set everything up again. When the map cannot be interpolated, the log says why.
- **The inside of a system on its own thread** (`scene_thread`, on by default). While a star system is in view, the game's
  main thread no longer draws: its Direct3D calls are written down, and a thread of the plugin plays them at the
  display's rate, with the camera, ships, turrets, strike crafts, their trails and flames moved on between the last two
  frames of the game. The game itself hands over ten frames a second (`scene_keyframe_hz=10`), at least 30 while there is
  input in its window or the camera moves, and has the rest of its time for the simulation. Measured with the option
  switched on and off in turn within one session, speed 5, all other options on in both, Ryzen 9 7950X, 60 Hz
  ([measurements](bench/RESULTS.md#the-inside-of-a-system-on-its-own-thread-scene_thread-stellaris-462)):

  | Scene | shown fps | ms per game day |
  |---|---|---|
  | calm system, late save | 44 → 60 | 274 → 220 |
  | ordinary battle (225 ships) | 35 → 60 | 177 → 158 |
  | ships with very many turrets, 230 enemy ships | 15 → 60 | 1064 → 840 |
  | battle with many thousand strike crafts, from the start to the end | 16 → 60 | 1390 → 950 (two battles: 0.64 and 0.76 times) |

  Saves made at the same moment with the option on, off and on again are byte for byte the same. What is shown is one
  frame of the game later than without the option (up to 0.1 s, at most about 0.03 s while you touch the view); the
  interface moves at the game's own frames. Private memory grows by about 50 MB in a calm system, 100 to 200 MB in
  most battles and up to about 500 MB at the height of the last one, and is given back when the system is left.

  Nothing depends on which shaders or models a mod brings: what is recorded are the calls themselves.
  On both views, temporary memory pressure or a display interruption hands drawing back to the game. The plugin
  retries automatically after 2 seconds, doubling the delay up to 60 seconds. A minute of stable presentation
  resets it. Hidden, minimized or occluded windows pause instead, without increasing the delay. Returning to a
  visible or foreground window during backoff allows one early attempt, never more than one start per second.
  Unsupported calls, incompatible devices, device loss and playback errors do not retry automatically.
  See `logs/stellaris_perf.log` for the reason. Turning the affected option off and back on resets its retry state.
  Plug-ins that hook `IDXGISwapChain::Present`, as the MCP bridge does, are still called on the game's main thread, once
  for every frame the game hands over; so in a system they get their turn ten times a second instead of at every picture.
  An overlay or recorder sees the pictures only if it hooks `Present1`, too: that is what the plugin's thread shows them with.
  Exclusive fullscreen is left to the game. On the galaxy map the module is not in place at all: `galaxy_decouple`
  has the map, `scene_thread` the systems, and each gives the device back before the other takes over.
  On device loss `gpu_trace` logs separate histories of graphics operations (including compressed runs of successful
  presents), recent memory samples and the driver version. Please attach the log to a report. Memory read after a loss
  is not a reliable estimate of usage before it. A playback cursor is not the GPU's fault address.
- **System icon motion** (`scene_icon_smooth=1`). Matched icon groups move with the interpolated view. The rows of a stack, including shield, armour and health bars, share one displacement.
  The setting can be changed while playing. It needs `scene_thread`, not galaxy interpolation. Fixed windows and
  hit testing stay at their native positions. During a quick pan a click can be tens of pixels off. New, unrecognized
  or ambiguous icons stay at source-frame positions; motion cannot recover pixels already clipped at a screen edge.
- **No repeated updates while paused** (`scene_pause_idle`, on by default, only with `scene_thread`). The main loop runs far
  more often than frames are handed over, and used to bring every ship, entity and particle up to date each time. While
  the game is paused, a pass without a frame leaves that to the next one, which makes up for the time. While it runs
  nothing is left out: every shot and every turn of a turret is seen.

### Optional

- **Extra cap inside ticks** (`tick_render_fps`, default `0`, off). With frame smoothing on, the engine can insert
  frames during a simulation tick. A positive value limits those frames per second, not ordinary draws. This can
  make motion noticeably choppy: at speed 5 in a late save, the old 10/1 combination lowered 22.7 to 14.9 fps and
  raised the share of intervals of at least 100 ms from 1.1% to 17.4% ([measurements](bench/RESULTS.md#frame-rate-during-play-stellaris-462)).

- **Extend the extra cap between ticks** (`render_cap_between_ticks`, default `0`, off). With `tick_render_fps`
  positive, `1` also caps inserted frames between ticks while the simulation runs (a tick ended in the last 250 ms).
  If your existing INI still specifies `10` and `1`, set both to `0` to remove the extra limits.

- **Frame smoothing** (`frame_smoothing`). Sets the engine's own `g_bFrameSmoothing` (the `smooth` console command):
  with it on, the game renders frames in the middle of a tick (smoother UI, slower simulation). `-1` leaves the game's
  setting alone.

### Older settings files

The daily `opinion_cache` and `rule_cache` keys are ignored with a single log notice. The new rule options never carry answers across passes.

### Experimental (off)

- **Modifier graph flush fast path** (`modifier_flush`, `modifier_flush_max`). The engine flushes its modifier node
  graph after every effect block and command with a roughly 100-task parallel job, even when one node is dirty. This
  rebuilds a small, fully known dirty set serially on the main thread. It follows the engine's category order, and
  mode `2` verifies the result node by node against the engine's own flush. Not recommended for play.

### Diagnostics

- `design_batch=2` checks every fitting cache hit and, if `ai_weight_cache` is on, every AI phase cache hit.
  In `logs/stellaris_perf.log`, `checked` counts comparisons, `value_diff` counts different answers and `rng_diff`
  counts checks during which the global random counter changed. A change does not tell you which call advanced
  that counter. The log separates `ai_phase`, AI and non-AI creation and refits, and the component table
  (`components_*`). These checks do not require `design_profile`.
  With both caches enabled, the ordinary `ai_weight_cache` hit count includes AI fittings; `design_batch`
  counts non-AI fittings. Neither total includes hits served directly by the component table.
- Set `design_profile=1` before the DLL loads for detailed design timings. In `logs/design_stats.json`,
  `design_self` gives milliseconds per stage accumulated across fittings, excluding timed child calls.
- `ui_probe=1` logs outer frame function (`CGameIdler::Idle`) and tick call rates and mean durations about
  every 10 seconds. These are calls, not displayed frames or game days. Enable it with `phase_profile=1` to
  include the outer `frame` phase in the phase report.
- `frame_wait_profile=1` together with `phase_profile=1` records inserted frames, consecutive refresh polls,
  blocking joins and per-country AI intervals in `logs/stellaris_perf_waits.csv`. The main log's
  `IsRenderNeeded` counters show refresh checks (`asks`), positive answers (`due`) and calls from the outer and
  nested sites. Off by default. This is a
  diagnostic, not a scheduler: a frame between two chunks is not necessarily idle time. The file starts over on
  the first activation in a session and can grow quickly. See [the measurement](bench/RESULTS.md#waiting-and-inserted-frames-stellaris-462).

- With `phase_profile=1`, `phase_report.py` also shows ship graphics, GUI input and 2D tree traversal per
  inserted frame. These times are already included in rendering. The optional `inserted_walks` array in the
  phase JSON stores the day and those three TSC counts in that order. Only the root of a recursive walk is timed.

- `profile` times every call of the hooked functions whose cache is off, split into the main thread and the other
  threads, per game day (written to the log).
- `rule_profile` writes calls and cycles per game rule and per path (engine, bypass, hit, miss) to
  `logs\stellaris_perf_rules.csv` every ~30 s.
- `scope_profile` times event-target resolution (`CEventTarget::GetScope`, dynamic `name@target` flags, scope copies).
  The colony and planet modifier rebuild counters (`node_rebuilds_*`) run only with `node_trace` or `phase_profile`.
  The plugin switches these rebuild and scope hooks at the next simulation tick.
- `phase_profile` times the engine's phases per game day with rdtsc at their entry points: the tick and its parts (micro
  update, daily, monthly and yearly update, the AI update including the wait for the workers, the autosave), the frames
  drawn inside a tick and between ticks, and the frame function's own GUI update and draw. Every phase gets its exclusive
  time. One record per game day goes to `logs\stellaris_perf_phases.json`; `python bench\scripts\phase_report.py` groups
  the days (normal, first of a month, 1 January, 1 July) and prints ms per day and the share of the wall time, so the
  month-start and autosave spikes are visible instead of averaged away. `phase_extra` (`0xRVA[=name], ...`) adds any
  functions of the exe to the timing while the game runs (only function starts are accepted), to drill into a phase
  without rebuilding; `phase_callers` (`0xRVA` of one timed function) records that function's calls and time per call
  site, for normal and first-of-month days separately.
- The current settings and counters are also published in a read-only shared-memory block
  (`Local\stellaris_perf_stats_<pid>`, layout in `perf/include/perf_shared.hpp`) that the benchmark scripts read.

### Investigated, not shipped

Measured with the stress-test tooling and left alone because they did not pay off: event-target and dynamic-name
lookup (the profiler stays as `scope_profile`), month-start pop job assignment and migration, and memoizing modifier
clones.

## Settings reference

| Key | Default | Meaning |
|---|---|---|
| `frame_smoothing` | `-1` | `-1` leave the game's setting, `0` off, `1` on |
| `sim_prefetch` | 1 | Serial simulation memory hints. 0 off, 1 on; per-loop distances: 0, 4, 8 or 16 objects. sim_prefetch_ship=8, sim_prefetch_fleet=8, sim_prefetch_collect=16, sim_prefetch_post=8, sim_prefetch_planet=4, sim_prefetch_aura=16, sim_prefetch_ship_deep=1. 1 also hints the validated first ship section; 0 keeps ship-body hints only. |
| `sim_prefetch_sail` | 1 | During parallel ship movement, prefetch the next ship in the same work chunk. Requires `sim_prefetch=1`. 0 disables it; look ahead 1, 2, 4, 8 or 16 ships. No change to ship order, jobs or frame rate settings. |
| `ship_parallel_chunk` | `16` | ships per chunk of the per-ship parallel update (`0` = the engine's `ships / tasks / 3`); the old key `fleet_parallel_grain1` is still read (`1` = this default, `0` = off) |
| `gateway_index` | `1` | Search-local gateway membership checks: `0` native, `1` indexed, `2` verify both paths |
| `gateway_profile` | `0` | `1` kernel timing histograms, `2` also log border queries (large diagnostic files) |
| `failed_path_proof` | `1` | After a fleet failed on the preceding movement pass, try to prove the same destination unreachable using current incoming edges. Never reuse an answer. 0 off, 1 use only closed proofs, 2 check against the engine and keep its result. Unknown inputs or exhausted budgets use native search. |
| `fleet_sources` | `1` | Settled paths for the same fleet during one AI assignment scan; no reuse across fleet or country changes. 0 native, 1 use, 2 verify. Enable before launch. |
| `bypass_access_once` | `1` | Reuse read-only endpoint checks within one military scan, including validated pairs of natural wormholes. An unknown predicate runs normally and discards previous answers and paths. 0 native, 1 use, 2 verify. Enable before launch. |
| `star_sources` | `1` | Reuse settled hop-count prefixes within a weekly AI domestic update. 0 off, 1 use, 2 verify. Select before launch. |
| `military_border_sources` | `1` | Reuse settled country-distance prefixes within a weekly AI military update. 0 off, 1 use, 2 verify. Select before launch. |
| `decision_prefix` | `1` | Reject decisions requiring a local owner on proven ownerless AI planet targets. 0 native, 1 use, 2 verify. Enable before launch. |
| `border_sources` | `1` | Border search prefixes: `0` native, `1` reuse finalized nodes, `2` verify. Timings via `gateway_profile=1` |
| `gateway_prune` | `1` | Ordinary gateway rows: `0` native, `1` prune dominated rows, `2` verify paths and cache writes |
| `design_static` | `1` | Static design predicates: `0` native, `1` specialize, `2` verify and return native |
| `sensor_storm_once` | `1` | Share the known solar-storm check per system within one daily sensor pass. Other scripts use the engine. Set before launch: `0` off, `2` verify and return engine answers |
| `market_rule_once` | `1` | Reuse a country's market eligibility within one component candidate scan, never the resource, price or trade. Changed inputs take the native path. Set before launch: `0` off, `2` verify and return engine answers |
| `species_scratch_fill` | `1` | Clear only the new suffix of a private species array. 0 = native, 1 = on, 2 = verify (native results). |
| `modifier_scan_simd` | `1` | Vectorize the two first-match modifier ID searches after a head miss. 0 = native, 1 = on, 2 = verify (native results). |
| `utility_slot_prefix` | `1` | Reuse the ordered static utility-slot prefix within a fit on tables with at least 2,048 entries. 0 = native, 1 = on, 2 = verify (native results). |
| `aura_fleet_chunk` | `1` | Cap only the fleet aura chunk at 32. Ship chunks are unchanged. 0 = native, 1 = on, 2 = verify (native results). |
| `design_batch` | `1` | Weights within one fitting (AI or not): `0` off, `1` reuse, `2` verify all hits including the enabled AI phase cache and return engine answers |
| `opinion_prefix` | `1` | Reject only an actor-only prefix that failed in this strategy scan; requires trigger_eval=1 without profiling. 0 off, 1 use, 2 verify and use normal results. |
| `ship_override_span` | `1` | Daily fleet leader check: read component pointers in place, in order, without caching the result. `0` off, `1` on, `2` verify and use the engine answer |
| `design_available` | 1 | Component build checks within one AI fitting only. 0 off, 1 reuse, 2 compare and return the engine result. Not default designs, slot checks, or power. |
| `design_defaults_parallel` | 1 | Default designs: 0 off, 1 parallel first fitting with a spot check, 2 shadow only, 3 use and verify every result. The two direct creation refreshes require matching serial grants. Federation and awakened-empire reuse require 48 requests. For other standard empires, first batches may use an observed order only for exact sizes already in the recipient's own designs and seen in another standard empire. At least 48 matches and two-thirds coverage are required. An order or cursor miss discards the unused wave. Three consecutive pre-dispatch refusals pause work for 30 game days. A spot-check mismatch disables this feature for the rest of the process. Registration, roles and real random draws stay on the main thread. |
| `design_profile` | `0` | Set `1` before loading the DLL for intrusive design timings in `logs/design_stats.json` |
| `trigger_eval` | `1` | script triggers evaluated by one loop per tree; `2` verify (every tree also evaluated by the engine, answers compared, both timed); node counts require `profile=1` |
| `fleet_daily_dead_code` | `1` | the fleets' daily update without an array nobody reads and a leader lookup whose result is dropped |
| `ship_combat_only` | `0` | experimental: the per-ship update for the fighting ships alone; `2` verify, `3` / `4` measurements; measured no gain over `ship_parallel_chunk` |
| `ship_combat_only_max` | `16` | with `ship_combat_only`: up to this many fighting ships run on the main thread, more through the engine's parallel-for |
| `alloc_cache` | `1` | large-block recycler for the engine's `operator new` / `free` |
| `alloc_cache_mb` | `8` | most memory each thread keeps cached (MB, `0` = off) |
| `combat_no_copy` | `1` | share the combat participants table's object instead of copying it per ship |
| `combat_target_wake` | `1` | Fewer initial signals for immediately joined combat target selection (speed 5, 15 workers); 0 = off, 1 = on. A restart is required if disabled at launch. |
| `carrier_full_fastpath` | `1` | skip non-combat strike craft updates at both current limits; 0 engine, 1 fast, 2 verify and use engine results |
| `participant_empty_build` | `1` | construct empty combat participant entries in vacant home slots; 0 engine, 1 fast, 2 verify and use engine results |
| `colony_monthly_batch` | `2` | colony monthly pass: `1` forced refreshes once at the end, flush held; `2` also the colony's node frozen during its pass |
| `pop_jobs_single_pass` | `1` | monthly pop-job assignment once instead of twice (the engine's second call is one more iteration over the first's result) |
| `pop_faction_batch` | `2` | a faction's support and approval recomputed once per faction at the end of a window instead of after every pop move in it: `1` each pop-job pass, `2` the whole monthly colony update; `0` the engine's calls; `3` / `4` verify |
| `pop_jobs_node_batch` | `2` | the two modifier refreshes forced for every pop group a promotion creates: `2` skipped, the nodes left to their next reader; `1` done once each when the pass ends (no gain); `0` the engine's; `3` measurement |
| `pop_jobs_flush_first` | `0` | experimental: the pass's serial colony refresh loop: `1` the modifier manager's parallel flush first (costs more), `2` the loop skipped (not the engine's result, more rebuilds later); measurement only |
| `modifier_cascade_gate` | `2` | the country's and the relay network node's invalidations rebuild the node at once and invalidate its children only when its content changed: `2` every invalidation, `1` main-thread ones only, `3` count only, `0` the engine's cascades |
| `node_trace` | `0` | measurement: the modifier graph's work by source per 30 game days (invalidations by call site and cascade root, rebuilds by category and context, the flush), written to the log |
| `ai_parallel_lpt` | `0` | experimental: daily AI update with the countries processed heaviest first; measured no gain |
| `ai_weight_cache` | `1` | Scripted weights within one daily AI phase, outside fitting and without local objects: `0` off, `1` on. Fitting uses `design_batch` instead |
| `ai_nested_inline` | `0` | experimental: a parallel-for started inside a country's AI update runs on that thread; measured within noise |
| `save_fast_format` | `1` | the numbers of a save file formatted by plain integer code instead of the runtime's printf (same text) |
| `save_fast_writer` | `1` | the text of a save file put into the memory file without the engine's per-token temporaries, virtual size query, append and runtime memcpy (same bytes) |
| `render_rate` | `60` | in-game refresh timer: `0` use the engine's timer, `-1` use `refreshRate`, positive = Hz |
| `galaxy_decouple` | `1` | galaxy map interpolation: `0` native, `1` enable when supported |
| `galaxy_keyframe_hz` | `10` | source rate while nobody touches the map: `10`, `20`, `30` or `60` Hz; other values use 10. At least 30 during input or camera movement |
| `galaxy_pin_batch` | `1` | Batch the middle star-pin constant uploads on the decoupled galaxy map; preserve every draw. 0 native, 1 on (requires D3D11.1 constant offsets), 2 compare each row and native bindings without batching |
| `galaxy_profile` | `0` | set to `1` for per-frame diagnostics in `logs/galaxy.csv`; turn off after testing |
| `scene_thread` | `1` | the inside of systems drawn by a thread of the plugin at the display's rate: `0` the game draws, `1` on |
| `scene_icon_smooth` | `1` | Move matched system icons, including stable stacks, with the interpolated camera and objects. Unmatched icons and fixed UI stay as drawn. Hit testing uses the latest source frame; fast motion can separate a click from what is shown. `0` off, `1` on. |
| `scene_create_serial` | `0` | diagnostic: keep game-thread resource creation apart from scene playback; requires the resident device observer, may stall; not an established device-loss fix |
| `scene_keyframe_hz` | `10` | with it, the game's own frames per second while nobody touches the view: `10`, `20`, `30` or `60`; other values use 10. At least 30 during input or camera movement |
| `scene_pause_idle` | `1` | with it, while paused: ships, entities and particles updated only for frames that are drawn: `0` off, `1` on |
| `system_exit_batch` | `1` | leaving a system: its objects taken out of the game's lists in one pass: `0` off, `1` on, `2` on with a full comparison |
| `craft_trail_batch` | `1` | strike craft trails joined into a few draw calls: `0` off, `1` on, `2` the game's own drawing with a full comparison |
| `craft_lookup` | `1` | the graphics of a strike craft that shoots, found through a table: `0` off, `1` on, `2` every answer compared |
| `craft_display` | `2` | strike crafts on screen: `0` the game, `1` the game's paths on several threads, `2` flocks, `3` the game, compared with `1` |
| `flock_spacing`, `flock_separation`, `flock_alignment`, `flock_cohesion`, `flock_chase`, `flock_leash`, `flock_turn`, `flock_accel`, `flock_cruise`, `flock_orbit`, `flock_bank` | see the file | how the flocks fly; explained in the settings file |
| `craft_exhaust` | `1` | engine flames of strike crafts, where they are particles: `0` the game, `1` drawn by the graphics card from place and time |
| `turret_store` | `1` | ships with very many turrets kept in a compact table: `0` off, `1` on, `2` the game does everything and the table is compared |
| `turret_store_from` | `16` | turrets a ship section must have for `turret_store` |
| `mesh_instances` | `1` | models: values of all objects written at once, alike neighbours in one draw call: `0` off, `1` on, `2` on, now and then drawn both ways and compared |
| `frame_tree_prefetch` | `1` | 2D tree memory hints in inserted frames: `0` off, `1` on, `2` on with address-order checks |
| `particle_batch` | `1` | additive particle emitters whose scales differ only by rounding share a draw call: `0` off, `1` on, `2` on with a full comparison |
| `particle_scale_once` | `1` | skip the first of two scale computations per attached emitter: `0` off, `1` on, `2` on with checks |
| `particle_prefetch` | `1` | memory hints for the next few emitters while drawing particles: `0` off, `1` on |
| `tick_render_fps` | `0` | extra fps cap on inserted frames inside a tick (`0` = off) |
| `render_cap_between_ticks` | `0` | extend that cap to inserted frames between ticks while running (`0` off, `1` on) |
| `fleet_manager_cache` | `1` | cache fleet military power in the fleet manager window |
| `fleet_manager_reinforce_ms` | `1000` | minimum ms between reinforcement recalculations (`0` = the game's own throttle) |
| `ui_power_cache` | `1` | cache the fleet military power the rest of the in-game GUI asks for (fleet window, outliner rows, tooltips) |
| `fleet_upgrade_cache` | `1` | fleet window: keep the upgrade button's affordability check for up to 1 s: `0` off, `1` on, `2` verify |
| `cursor_path_cache` | `1` | galaxy view: keep the cursor's and hover indicator's path check for up to 0.5 s: `0` off, `1` on, `2` verify |
| `design_upkeep_once` | `1` | a ship design's upkeep (it decides which design is the latest): a component category's multipliers once per design instead of once per component (same result): `0` off, `1` on, `2` verify |
| `latest_design_cache` | `1` | the GUI's "which design is this ship's latest" kept for up to 1 s: `0` off, `1` on, `2` verify |
| `startup_log_linear` | `1` | game start: the logger's line breaks in one pass instead of one replace per line (same text): `0` off, `1` on |
| `startup_file_cache` | `1` | game start: the game folder, the workshop mods and the mod folder listed once per folder; "does this file exist" answered from the listings and the open of a missing file refused at once, until the main menu (same answers): `0` off, `1` on, `2` verify |
| `startup_lookup_hash` | `1` | game start (and after): modifier definitions and global @variables found by hash, effect instances removed by a scan from the back, no walk over the pending database references for a destroyed script object that owns none (same results): `0` off, `1` on, `2` verify |
| `startup_script_reader` | `1` | game start (and after): traits and static modifiers found by key through a hash, the reader's second scan of the global @variables, the arguments of a scripted effect or trigger put into its text in one pass, `ReplaceAll` in one pass (inline scripts), the lexer's table of token names extended instead of rebuilt (same results): `0` off, `1` on, `2` verify |
| `tooltip_cache` | `1` | keep a tooltip's content while nothing that could change it happened: `0` off, `1` on, `2` verify |
| `tooltip_cache_ms` | `250` | the longest a tooltip is kept, in ms of real time |
| `wide_flags` | `1` | Route excess script flag names to a private 32-bit table once the shared name count reaches 60,000. 0: off; 1: on (default); 2: verify by spelling (slow). Requires `name_id_guard=1` and `variable_names` before InitGame. Restart before changing the setting or DLL. Saves still use names; without the plugin a full native table can lose them. Event targets and unclassified uses remain limited. Multiplayer unverified. |
| `variable_names` | `1` | Separate 32-bit variable names. 0: native; 2: check values, spellings and the callers still passing 16-bit IDs. Requires `name_id_guard=1` and installation before InitGame. Startup only: **exit the game before changing the setting or DLL**. Out of memory after activation cannot safely switch back to narrow keys and may prevent updates or saving. Multiplayer is unverified: all peers need the same build and settings. Other plugins reading or writing the old variable layout can conflict. Legitimate names survive, but previously lost names cannot be reconstructed. |
| `name_id_guard` | `1` | Startup only. Treat the invalid 16-bit name ID as missing for variables and saved event targets; reject writes. A literal ERROR_FLAG_INDEX in a save is handled as a name, not deleted. Logs 80%, 95% and full usage plus the largest numeric name families when full. Does not increase capacity or recover lost values. Use the same setting on all peers. `0`: original behavior. |
| `flag_simd` | `1` | `0` engine scan, `1` SSE2 scan, `2` verify |
| `flag_expiry_skip` | `1` | skip daily expiry on containers without timed flags |
| `modifier_flush` | `0` | `0` engine, `1` serial fast path, `2` verify, `3` control |
| `modifier_flush_max` | `32` | largest dirty set that takes the serial path |
| `profile`, `rule_profile`, `scope_profile`, `phase_profile` | `0` | diagnostics |
| `ui_probe` | `0` | `1` log outer frame function and tick timings; with `phase_profile` also time the `frame` phase |
| `frame_wait_profile` | `0` | frame-site and wait timeline; requires `phase_profile=1` |

## How it is built to be safe

- Inline hooks use [MinHook](https://github.com/TsudaKageyu/minhook); only the game's own threads ever run engine code.
  There is no pipe, no console access and no cross-thread call into the engine.
- Raw memory reads sit behind SEH guards, so a bad pointer is skipped (and counted) instead of crashing the game.
- Per-thread cache tables, with counters kept per thread and published in batches, so the bookkeeping does not
  become the cost it is trying to remove.
- Unloading is done by the DLL itself: the hooks are removed, in-flight detours are drained, then the DLL frees itself.
  Nothing calls `FreeLibrary` from outside while a game thread may still be inside a detour.

## Multiplayer

Stellaris multiplayer is lock-step: every client simulates the same game and compares checksums. The plugin is meant to
be used the way a gameplay mod is: **every player in the game runs it, with the same settings**. There is no
multiplayer-specific code in it, and a game where only some players have the plugin is not a supported setup.

What the plugin has to guarantee is that two clients that both run it compute the same results. Every optimization that
is on by default returns the engine's own answer (or an answer that does not depend on which thread or in which order it
was computed), so the simulation stays identical. The experimental modifier fast path (`modifier_flush`) remains off by default.
A settings file that differs between players changes the plugin's behaviour on one
client only, so keep the files the same.

## Building

Requirements: Visual Studio 2022 (MSVC x64 including the MASM assembler `ml64`) and CMake 3.20+. MinHook is fetched by CMake.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release        # build\Release\stellaris_perf.dll, stellaris_bench.dll
build\Release\tooltip_test.exe              # the tooltip cache against a stand-in for the engine's code; no game needed
```

The build also assembles the plugin folder, `build\plugin\stellaris-perf` (manifest, DLL, `defaults\`). Install it with
`stl plugin install build\plugin\stellaris-perf`, or work on it in place with `stl plugin install --link
build\plugin\stellaris-perf` (then `config\` and `logs\` are created inside the build folder). `python
tools\check_plugin.py [--dir build\plugin\stellaris-perf]` checks the manifest against the plugin spec and the SDK.

For development, `stl inject build\plugin\stellaris-perf\stellaris_perf.dll` loads a build into the running game by
hand (the DLL then reads `config\` and writes `logs\` in that build folder), and `python bench\scripts\dllctl.py
unload perf` asks the DLL to unload itself (it removes its hooks, waits for calls in flight and frees itself), so a
new build can be loaded without restarting the game. Players do not need either: the launcher loads the plugin.

After a game patch, regenerate the SDK in the
[Stellaris MCP repository](https://github.com/Yidhar/stellaris-mcp) (`python tools/sdk_dumper/dump.py`), then:

```powershell
python tools\extract_sdk.py <path to the full stellaris_sdk.hpp>   # rewrites sdk\stellaris_sdk.hpp
```

and rebuild. Which game build a release was made for is printed in its release notes.

## Releases and CI

Releases: <https://github.com/Yidhar/stellaris-perf/releases>. The latest one is built by CI from its
tag, with both zips and their SHA-256 files attached.

`.github/workflows/build-release.yml` builds both DLLs on every push and pull request, runs `tooltip_test.exe` (the
tooltip cache's call-site hooks and logic, no game needed), checks the plugin folder with
`tools/check_plugin.py` (manifest schema 2, the exe build matches the SDK, no stray files) and keeps the packaged zips
as workflow artifacts. Pushing a tag `v<version>`, where the version is the one in `plugin/stl-plugin.json` (for
example `git tag v0.2.0 && git push origin v0.2.0`; a different tag fails the check), makes the same workflow publish a
GitHub Release with both zips, their SHA-256 files and release notes that state the game build the DLLs were made for.
A tag with a `-` in it (such as `v0.2.0-rc1`) is published as a pre-release.

## Benchmarks and stress testing

[`bench/`](bench/README.md) holds an automated A/B benchmark (ABBA-ordered runs of two settings in one game
session, with automatic save loading), a generator for a stress-test mod built from load shapes seen in popular
mods (modifier storms, large fleet battles, event-target-heavy triggers, extra AI population), and profiling helpers.

## License

MIT, see [LICENSE](LICENSE).
