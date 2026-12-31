#pragma once
#include "perf_boids.hpp"
#include "perf_turrets.hpp"


#include <cstdint>
#include <string>

namespace perf {

// Where the log files go: <plugin folder>\logs (stellaris_perf.log, stellaris_perf_rules.csv). Set once by the DLL
// entry, before the first Log; with no folder nothing is written (the game folder is never used).
void SetLogDirectory(const std::wstring& dir);
std::wstring LogDirectory();
void Log(const char* fmt, ...);
// The ship parallel-for's chunk size (ship_parallel_chunk): 0 = the engine's own. A 5-byte code patch.
void SetShipChunk(int chunk);
struct SharedStats;
SharedStats* Shared();  // the published statistics (perf_shared.hpp), null before Install or after Uninstall

// The identity of a CEventScope for caches keyed by it: the self, from, root and prev slots (object type, id and
// local object pointer each). False when the scope carries parameters or saved event targets (a script may read them)
// or a read faults. The layout is the one the rule cache uses (perf_tweaks.cpp).
struct ScopeKey {
    uint64_t type[4];
    uint64_t local[4];
    uint32_t id[4];
};
bool BuildScopeKey(const void* scope, ScopeKey* key);
// A zeroed per-thread table of the given size, freed by Uninstall once no detour runs any more.
void* RegisterTable(size_t bytes);
// The caches' generation: it moves when the game date changes (checked after every tick) and when a setting changes.
uint64_t Generation();
void PrepareDecision(int level);
void PrepareSensorStorm(int mode);

// Runtime performance tweaks (config\stellaris_perf.ini of the plugin folder):
//  * frame_smoothing: the engine global g_bFrameSmoothing (the `smooth` console command). When on,
//    the game renders frames in the middle of a tick (smoother UI, a slower simulation).
//  * sensor_storm_once and market_rule_once: exact checks within one joined
//    sensor pass and one component candidate scan respectively.
struct Settings {
    int frame_smoothing = -1;  // -1 = leave the game's setting alone, 0 = off, 1 = on
    // Reserved for old stats readers. Legacy daily tables are never enabled from the ini.
    bool opinion_cache = false;
    int rule_cache = 0;
    int sensor_storm_once = 1;  // 0 native, 1 reuse, 2 verify with native answers
    // Fleet manager window: caches CFleet::CalcMilitaryPower inside CFleetManagerView::Update for at
    // most one real-time second and one game day (the template list recomputes every ship's stats
    // each frame otherwise).
    bool fleet_manager_cache = true;
    // Fleet manager window: recalculate the ships to reinforce at most every this many ms instead of
    // every 80 ms (0 = the game's own throttle).
    int fleet_manager_reinforce_ms = 1000;
    // The rest of the in-game GUI: the same cache for the fleet power its per-frame updates ask for (the fleet
    // window's entries, the outliner's fleet rows, map icons, tooltips), which the engine sums from every ship's
    // stats each time.
    bool ui_power_cache = true;
    // Fleet window: the upgrade button's affordability check (every ship's upgrade cost against the treasury, each
    // frame) answered from the last one for the same fleet, game day and input state, for at most a second
    // (perf_gui.hpp); 0 = off, 1 = on, 2 = verify
    int fleet_upgrade_cache = 1;
    // Galaxy view: the cursor's and the hover indicator's "can the selected fleets move there" (a path search each
    // frame) answered from the last one for the same fleet and system, for at most half a second (perf_gui.hpp);
    // 0 = off, 1 = on, 2 = verify
    int cursor_path_cache = 1;
    // "Which design is this ship's latest" (perf_design.hpp): the answers the per-frame GUI asks for again (the fleet
    // window's upgrade button, the outliner's fleet rows) kept for at most a second, a game day and until 100 ms
    // after a key or mouse button changed; 0 = off, 1 = on, 2 = verify
    int latest_design_cache = 1;
    // A ship design's upkeep of one resource, which decides that question: the upkeep multipliers of a component
    // category computed once per design instead of once per component (perf_design.hpp); the same result for every
    // caller; 0 = off, 1 = on, 2 = verify
    int design_upkeep_once = 1;
    // The game start, between the full loading bar and the main menu (perf_startup.hpp): the logger's newline
    // conversion in one pass (same text), 0 = off, 1 = on
    int startup_log_linear = 1;
    // "Does this file exist" answers for the game folder, the workshop mods and the mod folder kept until the main
    // menu (the same answers); 0 = off, 1 = on
    int startup_file_cache = 1;
    // Modifier definitions, global @variables: hash lookups instead of linear scans; effect instances removed by a scan
    // from the back; no walk over the pending references for an object that owns none (same results); 0 = off, 1 = on,
    // 2 = verify
    int startup_lookup_hash = 1;
    // The script reader's own slow spots: traits and static modifiers found by key through a hash, the reader's second
    // scan of the global @variables, a scripted effect's or trigger's arguments put into its text in one pass,
    // ReplaceAll in one pass (inline scripts), the lexer's token names extended instead of rebuilt (same results);
    // 0 = off, 1 = on, 2 = verify
    int startup_script_reader = 1;
    // Tooltips: 0 = built every frame (the game's behaviour), 1 = kept while nothing that could change the content has
    // happened (perf_tooltip.hpp), 2 = verify (built every frame and compared with what the cache would have shown)
    int tooltip_cache = 1;
    // The longest a tooltip is kept, in ms of real time
    int tooltip_cache_ms = 250;
    // has_*_flag: 0 = the game's scan, 1 = SSE2 scan of the same ids (same answer), 2 = verify
    // (the game answers, the SSE2 scan runs too and mismatches are counted)
    int flag_simd = 1;
    int wide_flags = 1; // Startup only: spill script flag names to the private table.
    int variable_names = 1; // 0 native, 1 separate 32-bit variable names, 2 check by spelling
    bool name_id_guard = true; // startup only: never let unresolved script names overwrite one another
    // Daily flag expiry: skip containers without a timed flag (the game changes nothing there).
    bool flag_expiry_skip = true;
    // Times every call of the hooked functions whose cache is off, split into the main thread and
    // the others, per game day (reported by StatsLine).
    bool profile = false;
    // Per-rule profile of CScriptedRule::Evaluate: calls / cycles per rule index and path, written to
    // logs\stellaris_perf_rules.csv of the plugin folder every ~30 s.
    bool rule_profile = false;
    // Modifier graph flush: 0 = the game's parallel job always, 1 = rebuild small, fully known dirty
    // sets serially on the main thread, 2 = verify (both, node contents compared)
    int modifier_flush = 0;
    // Ship parallel-for (each micro tick): this many ships per chunk instead of ships / tasks / 3, so a
    // battle is not one thread's chunk while the others idle; 0 = the engine's (a 5-byte code patch,
    // restored when 0)
    int ship_parallel_chunk = 16;
    int sim_prefetch = 1;
    int sim_prefetch_ship = 8;
    int sim_prefetch_fleet = 8;
    int sim_prefetch_collect = 16;
    int sim_prefetch_post = 8;
    int sim_prefetch_planet = 4;
    int sim_prefetch_aura = 16;
    int sim_prefetch_sail = 1;
    int sim_prefetch_ship_deep = 1;
    // Fleet daily update: an array nobody reads is not filled and a leader lookup whose result is
    // dropped is not made (two one-byte code patches, restored when off)
    bool fleet_daily_dead_code = true;
    // Large-block recycler (perf_alloc.hpp): the engine's big temporary arrays get back the block the same
    // thread freed last, still warm in that core's cache. alloc_cache_mb is what each thread keeps cached.
    bool alloc_cache = true;
    int alloc_cache_mb = 8;
    // Parallel ship update: pass the combat participants table's own SCombatParticipants to CShip::MicroUpdateParallel
    // instead of a deep copy per ship (perf_combat.hpp)
    bool combat_no_copy = true;
    bool combat_target_wake = true;
    int carrier_full_fastpath = 1;
    int participant_empty_build = 1;
    // Colony monthly pass: 1 = the forced modifier refreshes done once at the end of the pass and the manager's flush
    // held during it, 2 = also the colony's node frozen during its pass (perf_colony.hpp); 0 = off
    int colony_monthly_batch = 2;
    // Monthly pop-job assignment once instead of twice: the engine's second UpdatePopJobs call, one more iteration
    // over the first's result, is skipped (perf_jobs.hpp)
    bool pop_jobs_single_pass = true;
    // Month start: a faction's support and approval recomputed once per faction at the end of a window instead of
    // after every pop move inside it (perf_jobs.hpp); 0 = the engine's calls, 1 = each pop-job pass, 2 = the whole
    // monthly colony update, 3 / 4 = verify (the engine's calls, then a check from the final state over the window of 1 / 2)
    int pop_faction_batch = 2;
    // Monthly pop-job pass: the two modifier refreshes the engine forces for every pop group a promotion creates
    // (perf_colony.hpp); 2 = left to the node's next reader, 1 = done once per node when the pass ends (no gain),
    // 0 = the engine's refreshes, 3 = measurement
    int pop_jobs_node_batch = 2;
    // Experimental, off (measurement only): the serial refresh of every colony's modifier node at the start of the
    // monthly pop-job pass (perf_jobs.hpp); 1 = the modifier manager's parallel flush runs before the pass instead
    // (costs more), 2 = the refreshes skipped (not the engine's result), 0 = the engine's loop
    int pop_jobs_flush_first = 0;
    // The country's and the relay network node's invalidations rebuild the node at once and invalidate its children
    // only when its content changed (perf_nodes.hpp); 2 = every invalidation (the default), 1 = main-thread ones only,
    // 3 = count only, 0 = the engine's cascades
    int modifier_cascade_gate = 2;
    // Measurement only: the modifier graph's work by source (invalidations by call site and cascade root, rebuilds by
    // category and context, the manager's flush), written to the log per 30 game days (perf_nodes.hpp)
    int node_trace = 0;
    // Daily AI update: the countries processed heaviest first (by the cost measured the day before) (perf_ai.hpp).
    // Measured: no gain, the phase is the heaviest country's own update, which starts first anyway; off. The
    // per-country measurement in the stats line is on regardless.
    bool ai_parallel_lpt = false;
    // Daily AI update: scripted weight factors (ai_weight and the like) memoised per (weight, scope) within one phase
    // (perf_weight.hpp); same results
    bool ai_weight_cache = true;
    // Daily AI update: a parallel-for started inside a country's update runs on that thread instead of forking tasks
    // the other busy workers do not take (perf_ai.hpp); same results. Measured: within noise (the inlined work
    // replaces the wait one for one), so off.
    bool ai_nested_inline = false;
    // Script triggers: a tree is evaluated by one loop that calls the leaves directly and asks the scope's IsValid
    // once, instead of the engine's Evaluate / IsScopeOk / ActualEvaluate calls per node (perf_trigger.hpp); same
    // results. 0 off, 1 on, 2 verify (every tree also evaluated by the engine, the answers compared)
    int opinion_prefix = 1;
    int trigger_eval = 1;
    int gateway_index = 1;   // 0 native, 1 search-local inverse ranks, 2 verify and return native
    int gateway_profile = 0; // 1 histograms, 2 also record border queries
    int star_sources = 1;
    int military_border_sources = 1;
    int failed_path_proof = 1;
    int fleet_sources = 1;
    int bypass_access_once = 1;
    int decision_prefix = 1;
    int border_sources = 1;  // 0 native, 1 share settled prefixes in a border pair, 2 verify
    int design_static = 1;
    int design_profile = 0;
    // Component and factor caches per top-level Create or separate Populate, including AI. 0 off, 1 on, 2 verify.
    int design_batch = 1;
    int ship_override_span = 1;  // borrow component pointers in the daily leader check; 2 verifies
    int design_defaults_parallel = 1;
    int market_rule_once = 1;  // only a proven country predicate inside one Candidates pass
    int species_scratch_fill = 1;
    int modifier_scan_simd = 1;
    int utility_slot_prefix = 1;
    int aura_fleet_chunk = 1;
    int design_available = 1;  // AI fittings only. 2 compares every hit with the original, 0 disables.
    int gateway_prune = 1;
    // Micro update: on ticks with few fighting ships the per-ship step runs for those ships alone on the main thread,
    // with the random numbers the engine's batch would have given them, instead of a parallel-for over every ship of
    // the game (perf_ships.hpp); same results. 0 off, 1 on, 2 verify (the engine's ticks compared with the prediction)
    int ship_combat_only = 0;
    int ship_combat_only_max = 16;
    // Save files: the numbers formatted by plain integer code instead of the C runtime's printf (perf_save.hpp);
    // same text, checked against the runtime at install
    bool save_fast_format = true;
    // Save files: the text put into the memory file without the engine's per-token temporaries, virtual size query,
    // append and runtime memcpy (perf_writer.hpp); same bytes
    bool save_fast_writer = true;
    // In-game display timer, not a change to the saved graphics settings. -1 = refreshRate, 0 = engine.
    int render_rate = 60;
    bool galaxy_decouple = true;
    int galaxy_keyframe_hz = 10;
    bool galaxy_profile = false;
    int galaxy_pin_batch = 1;
    // The inside of a system is drawn by a thread of the plugin, at the display's own rate (perf_scene.hpp)
    bool scene_thread = true;
    bool scene_create_serial = false;
    bool scene_icon_smooth = true;
    bool scene_pause_idle = true;
    int scene_keyframe_hz = 10;
    // Leaving a system: the particles, meshes and strike crafts destroyed in one go are taken out of the engine's arrays
    // in one pass (perf_view.hpp); 0 = off, 1 = on, 2 = verify
    int system_exit_batch = 1;
    // The strike crafts' trails joined into a few large buffers and draws (perf_trails.hpp); 0 = off, 1 = on, 2 = verify
    int craft_trail_batch = 1;
    // A strike craft's graphics found through a table when it shoots (perf_craft_lookup.hpp); 0 = off, 1 = on, 2 = verify
    int craft_lookup = 1;
    // Meshes: joined constants and instanced draws (perf_instances.hpp); 0 = off, 1 = on, 2 = on, now and then drawn twice and compared
    int mesh_instances = 1;
    // The strike crafts' display taken over (perf_flock.hpp); 0 = off, 1 = flying as the engine has it, 2 = flocking,
    // 3 = the engine's, with what 1 would write compared. The default comes from plugin/defaults/stellaris_perf.ini (CMakeLists.txt).
    int craft_display = PERF_CRAFT_DISPLAY;
    boids::Params flock;
    // Their engine flames drawn from place and time alone (perf_exhaust.hpp); 0 = off, 1 = on. Needs craft_display 1 or 2 and particle_batch
    int craft_exhaust = 1;
    // Ships with very many turrets kept in a compact table (perf_turrets.hpp); 0 = off, 1 = on, 2 = verify; from: turrets a section needs
    int turret_store = 1;
    int turret_store_from = turrets::kLeastDefault;
    // Inserted frames: memory hints only. 0 = off, 1 = prefetch, 2 = also audit the predictions.
    int frame_tree_prefetch = 1;
    // Large battles (perf_particles.hpp): 0 = off, 1 = on, 2 = on and every decision checked
    int particle_batch = 1;
    int particle_scale_once = 1;
    int particle_prefetch = 1;  // memory hints only: 0 or 1
    // Optional extra cap for frames drawn in the middle of a tick (frame smoothing); 0 = no extra cap.
    int tick_render_fps = 0;
    // Logs how often the engine's frame function runs against the ticks (perf_ui.hpp); measurement only
    bool ui_probe = false;
    // Also apply the tick_render_fps cap to the frames drawn between ticks while the simulation runs (perf_ui.hpp)
    bool render_cap_between_ticks = false;
    // Per-game-day timing of the engine's phases by kind of day, written to logs\stellaris_perf_phases.json
    // (perf_phase.hpp; bench\scripts\phase_report.py prints it); measurement only
    bool phase_profile = false;
    bool frame_wait_profile = false; // with phase_profile: frame callers, idle polling, blocking joins and AI timelines
    // Extra functions timed by phase_profile: "0xRVA[=name], ..." (perf_phase.hpp)
    std::string phase_extra;
    // Record the call sites of one timed function: "0xRVA" (perf_phase.hpp)
    std::string phase_callers;
    // Profile of scope resolution (CEventTarget::GetScope, CEventScope::Copy) per game day
    bool scope_profile = false;
    int modifier_flush_max = 32;  // largest dirty set taking the serial path
    bool operator==(const Settings&) const = default;
};

// The settings from the ini. Applies them and returns true when the settings in effect changed.
bool SetUserSettings(const Settings& s);

// Checks the exe against the SDK and installs the hooks (they pass through while disabled).
bool Install(uintptr_t base);
void Uninstall();
void Apply(const Settings& s);
std::string StatsLine();
// Refreshes the slower counters in the shared statistics (perf_shared.hpp).
void Publish();
bool OnTickThread();
// Runs the modifier manager's flush (CModifierNodeManager::Update: every dirty node rebuilt, in parallel) on the
// manager last seen by its hook; false when none was seen yet. *had_invalid = the manager had dirty nodes registered.
bool FlushModifierNodes(bool* had_invalid);

} // namespace perf
