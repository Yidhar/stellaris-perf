// Health is a property of a feature, not of an individual query. A normal
// uncached query, no eligible object this frame, or a cold start is not a fuse.
#include "perf_state.hpp"
#include "perf_tweaks.hpp"
#include <string>
#include <utility>
#include <cstring>

namespace perf::state {
namespace {
enum Cause : unsigned {
    None, Hidden, Occluded, Latency, Present, Vram, Memory, Lost, Format, Foreign,
    Playback, Matching, Readback, Unsupported, Window, Fence, Pose, Buffer, Map, Startup,
    Unstable, Rejected, Timer, Native, Surface, Unknown
};
constexpr const char* names[] = {
    "", "window_hidden", "occluded", "latency_timeout", "present", "vram", "memory",
    "device_lost", "format", "foreign_context", "playback", "matching", "readback",
    "unsupported", "window", "fence", "pose", "buffer", "map", "startup",
    "unstable_display", "capture_rejected", "timer", "native_present", "surface", "display_error"
};
static_assert(Unknown + 1 == sizeof(names) / sizeof(*names));
// Existing diagnostics can be dynamically formatted (including HRESULT).
// Translate at the failure boundary and never retain their storage.
Cause classify(const char* why) noexcept {
    if (!why) return Unknown;
    auto has = [why](const char* s){ return std::strstr(why,s) != nullptr; };
    if (has("latency timeout")) return Latency;
    if (has("native presentation")) return Native;
    if (has("lost") || has("removed") || has("887A0005") || has("887A0006") || has("887A0007")) return Lost;
    if (has("VRAM") || has("budget")) return Vram;
    if (has("memory") || has("allocation") || has("allocate")) return Memory;
    if (has("another thread uses")) return Foreign;
    if (has("read") && has("graphics card")) return Readback;
    if (has("played")) return Playback;
    if (has("matched")) return Matching;
    if (has("format")) return Format;
    if (has("unsupported") || has("no Direct3D") || has("no Present1") ||
        has("one thread only") || has("not one context")) return Unsupported;
    if (has("window") || has("full screen") || has("Alt+Enter")) return Window;
    if (has("fence")) return Fence;
    if (has("pose")) return Pose;
    if (has("Present") || has("cannot be shown") || has("queue did not advance")) return Present;
    if (has("buffer") || has("Buffer")) return Buffer;
    if (has("map")) return Map;
    if (has("timer")) return Timer;
    if (has("unstable")) return Unstable;
    if (has("capture rejection")) return Rejected;
    if (has("create") || has("setup") || has("initialization") || has("thread creation")) return Startup;
    if (has("display:") || has("galaxy ") || has("compose.")) return Surface;
    if (has("metadata")) return Rejected;
    if (has("exception") || has("seal")) return Playback;
    return Unsupported; // Recorder::Cannot reports a static unsupported operation
}
}
void DisplaySlot::Publish(Level level, unsigned why, unsigned delay) noexcept {
    uint64_t old = value.load(std::memory_order_relaxed);
    for (;;) {
        if (Level(old & 255) == Level::Locked) return;
        const uint64_t next = (((old >> 24) + 1) << 24) | (uint64_t(delay) << 16) |
                              (uint64_t(why) << 8) | unsigned(level);
        if (value.compare_exchange_weak(old,next,std::memory_order_release,std::memory_order_relaxed)) return;
    }
}
void DisplaySlot::Pause(bool occluded) noexcept {
    Publish(Level::Paused, occluded ? Occluded : Hidden, 0);
}
void DisplaySlot::Fail(const char* why, unsigned seconds) noexcept {
    Publish(seconds ? Level::Waiting : Level::Locked, classify(why), seconds);
}
void DisplaySlot::Resume() noexcept {
    uint64_t old = value.load(std::memory_order_relaxed);
    while (Level(old & 255) != Level::Locked && (old & 255) &&
           !value.compare_exchange_weak(old, old & ~0xffffffull, std::memory_order_release,
                                        std::memory_order_relaxed)) {}
}
void DisplaySlot::Reset() noexcept { value.store(0,std::memory_order_release); }
Status DisplaySlot::Read() const noexcept {
    const uint64_t x = value.load(std::memory_order_acquire);
    return {Level(x & 255), names[(x >> 8) & 255], x >> 24, unsigned(x >> 16) & 255};
}
void ReadDisplays(Status& galaxy, Status& system) noexcept {
    galaxy = galaxyDisplay.Read();
    system = systemDisplay.Read();
}

namespace {
std::atomic<uint64_t> live{};
// AppUpdate sees the current game's idler even while simulation is paused.
// Compare identities only here. Never publish them to the settings thread.
struct Epoch {
    uintptr_t lastGame{}, lastIdler{};
    uint64_t serial{};
    unsigned frames{};
    void see(uintptr_t game, uintptr_t idler) noexcept {
        if (!game || !idler || game != lastGame || idler != lastIdler) {
            if (frames) live.store(0, std::memory_order_release);
            lastGame = game;
            lastIdler = idler;
            frames = game && idler ? 1 : 0;
        } else if (frames < 3 && ++frames == 3) {
            live.store(++serial, std::memory_order_release);
        }
    }
};
Epoch mainThread;

struct List {
    unsigned n = 0;
    std::string text;
    void add(const char* feature, const std::string& reasons) {
        if (n++) text += ',';
        text += feature;
        if (!reasons.empty()) text += '(' + reasons + ')';
    }
};
struct Snapshot {
    List normal, off, wait, partial, locked, paused;
    std::string key; // omit ages, cumulative counters, deadlines and instantaneous hit rates
    void add(bool enabled, const char* name, std::initializer_list<Id> ids, Status extra = {}) {
        if (!enabled) {
            off.add(name, {});
            key += '0';
            return;
        }
        std::string reasons;
        Level worst = Level::Normal;
        auto append = [&](Status st) {
            if (st.level == Level::Normal) return;
            if (st.level > worst) worst = st.level;
            const char* why = st.reason ? st.reason : "unknown";
            if (!reasons.empty()) reasons += '+';
            reasons += why;
            reasons += '#';
            reasons += std::to_string(st.count);
            key += char('a' + unsigned(st.level));
            key += why;
            if (st.retrySeconds) {
                const auto tier = ":retry=" + std::to_string(st.retrySeconds) + "s";
                key += tier; // tier changes matter, elapsed seconds and counts do not
                reasons += tier;
            }
            key += ';';
        };
        for (auto id : ids) append(Read(id));
        append(extra);
        key += '1';
        auto& group = worst == Level::Normal ? normal : worst == Level::Waiting ? wait :
                      worst == Level::Partial ? partial : worst == Level::Paused ? paused : locked;
        group.add(name, reasons);
    }
    std::string format(uint64_t serial, bool connected) const {
        std::string s = "perf_state load=" + std::to_string(serial);
        auto emit = [&](const char* name, const List& l) {
            s += ' '; s += name; s += '='; s += std::to_string(l.n);
            if (l.n) s += '[' + l.text + ']';
        };
        emit("locked",locked); emit("partial",partial); emit("waiting",wait);
        emit("paused",paused);
        emit("off",off); emit("normal",normal);
        if (!connected) s += " display_reader=unlinked";
        return s;
    }
};
} // namespace

void ObserveGame(uintptr_t game, uintptr_t idler) noexcept { mainThread.see(game,idler); }

void Service(const Settings& s, uint64_t ms) {
    static uint64_t lastLoad{}, due{};
    static std::string previous;
    uint64_t load = live.load(std::memory_order_acquire);
    // No trustworthy load boundary if even the fallback callbacks failed.
    // Still publish the installation snapshot, explicitly labelled load=0.
    if (!load && Read(Id::LoadObserver).level != Level::Locked) return;
    if (load == lastLoad && ms < due) return;
    Snapshot a;
    Status galaxy{}, system{};
    auto read = displayReader.load(std::memory_order_acquire);
    if (read) read(galaxy,system);
    if (Read(Id::LoadObserver).level != Level::Normal)
        a.add(true, "load_observer", {Id::LoadObserver});
    a.add(s.name_id_guard,"name_id_guard",{Id::NameGuard});
    a.add(s.wide_flags != 0,"wide_flags",{Id::NameGuard,Id::VariableNames,Id::WideFlags});
    a.add(s.variable_names != 0,"variable_names",{Id::NameGuard,Id::VariableNames});
    a.add(s.galaxy_decouple,"galaxy_decouple",{Id::GalaxyHook,Id::GalaxyShader,Id::Render},galaxy);
    a.add(s.scene_thread,"scene_thread",{Id::AppUpdate,Id::SceneRate},system);
    a.add(s.galaxy_decouple && s.galaxy_pin_batch,"galaxy_pin_batch",{Id::PinHook,Id::PinDevice});
    a.add(s.mesh_instances,"mesh_instances",{Id::MeshPass,Id::MeshDevice,Id::MeshThread,Id::MeshPair,Id::MeshRest});
    a.add(s.craft_exhaust,"craft_exhaust",{Id::ExhaustHook,Id::ExhaustFilm,Id::ExhaustEvent,Id::ExhaustThread,Id::ExhaustShader,Id::ExhaustRest});
    if (Read(Id::ExhaustDrain).level != Level::Normal)
        a.add(true, "craft_exhaust_drain", {Id::ExhaustDrain});
    a.add(s.modifier_cascade_gate,"modifier_cascade_gate",{Id::NodeInstall,Id::NodesDelegate,Id::NodesGate,Id::NodeLimit});
    a.add(s.ai_parallel_lpt,"ai_parallel_lpt",{Id::AiInstall,Id::AiClass,Id::AiLimit});
    a.add(s.ai_weight_cache,"ai_weight_cache",{Id::AiInstall,Id::AiClass,Id::AiLimit,Id::Weight});
    a.add(s.ai_nested_inline,"ai_nested_inline",{Id::AiInstall,Id::AiClass,Id::AiLimit,Id::Nested});
    a.add(s.design_available,"design_available",{Id::Design,Id::Available,Id::AiInstall,Id::AiClass,Id::AiLimit});
    a.add(s.design_defaults_parallel,"design_defaults_parallel",{Id::Design,Id::Defaults,Id::DefaultsCooldown});
    a.add(s.design_batch,"design_batch",{Id::Design,Id::Batch,Id::Weight});
    a.add(s.market_rule_once,"market_rule_once",{Id::Design,Id::Market});
    a.add(s.pop_jobs_node_batch,"pop_jobs_node_batch",{Id::Colony,Id::PopNode,Id::PopJobs});
    a.add(s.pop_faction_batch,"pop_faction_batch",{Id::PopJobs,Id::PopFaction});
    if (s.pop_jobs_flush_first==2)
        a.add(true,"pop_jobs_flush_first",{Id::PopJobs,Id::PopFlush});
    else a.add(s.pop_jobs_flush_first,"pop_jobs_flush_first",{Id::PopJobs});
    a.add(s.scene_thread && s.scene_pause_idle,"scene_pause_idle",{Id::AppUpdate,Id::Render,Id::SceneIdle});
    a.add(s.sim_prefetch==1,"sim_prefetch",{Id::SimPF});
    // These loops share one fail-closed install. The individual keys
    // encode distance, not a separate hook/verification mode.
    auto hint = [](int k){ return k==4 || k==8 || k==16; };
    a.add(s.sim_prefetch==1 && hint(s.sim_prefetch_ship),"sim_prefetch_ship",{Id::SimPF});
    a.add(s.sim_prefetch==1 && hint(s.sim_prefetch_fleet),"sim_prefetch_fleet",{Id::SimPF});
    a.add(s.sim_prefetch==1 && hint(s.sim_prefetch_post),"sim_prefetch_post",{Id::SimPF});
    a.add(s.sim_prefetch==1 && hint(s.sim_prefetch_collect),"sim_prefetch_collect",{Id::SimPF});
    a.add(s.sim_prefetch==1 && hint(s.sim_prefetch_planet),"sim_prefetch_planet",{Id::SimPF});
    a.add(s.sim_prefetch==1 && hint(s.sim_prefetch_aura),"sim_prefetch_aura",{Id::SimPF});
    a.add(s.sim_prefetch==1 && hint(s.sim_prefetch_ship) && s.sim_prefetch_ship_deep==1,"sim_prefetch_ship_deep",{Id::SimPF});
    a.add(s.sim_prefetch==1 && (s.sim_prefetch_sail==1 || s.sim_prefetch_sail==2 || hint(s.sim_prefetch_sail)),
          "sim_prefetch_sail",{Id::SimPF});
    Dependency(Id::OpinionTrigger, s.trigger_eval==1, "requires_trigger_eval_1");
    Dependency(Id::OpinionProfile, !s.profile, "profile");
    a.add(s.opinion_prefix,"opinion_prefix",{Id::OpinionPrefix,Id::Trigger,Id::OpinionTrigger,Id::OpinionProfile,Id::ScriptProfiler});
    a.add(s.star_sources,"star_sources",{Id::StarSources,Id::AiInstall,Id::AiClass,Id::AiLimit,Id::AiContext,Id::ScriptProfiler});
    a.add(s.military_border_sources,"military_border_sources",
          {Id::MilitaryBorder,Id::Border,Id::FleetSources,Id::AiInstall,Id::AiClass,Id::AiLimit,Id::AiContext,
           Id::MilitaryIndex,Id::MilitaryPrune,Id::RouteProfile,Id::ScriptProfiler});
    a.add(s.failed_path_proof,"failed_path_proof",
          {Id::FailedPath,Id::FleetVerify,Id::ProofFleetVerify,Id::RouteProfile,Id::ScriptProfiler});
    a.add(s.fleet_sources,"fleet_sources",{Id::FleetSources,Id::AiInstall,Id::AiClass,Id::AiLimit,Id::AiContext,Id::FleetVerify});
    a.add(s.decision_prefix,"decision_prefix",{Id::DecisionPrefix,Id::AiInstall,Id::AiClass,Id::AiLimit,Id::AiContext});
    a.add(s.bypass_access_once,"bypass_access_once",{Id::BypassAccess,Id::BypassGuards,Id::AiInstall,Id::AiClass,Id::AiLimit,Id::AiContext,Id::FleetVerify});
#define ITEM(name, slot) a.add(s.name != 0, #name, {Id::slot})
    ITEM(opinion_cache,Opinion); ITEM(rule_cache,Rule);
    ITEM(fleet_manager_cache,Fm); ITEM(ui_power_cache,UiPower); ITEM(fleet_manager_reinforce_ms,Reinforce);
    ITEM(fleet_upgrade_cache,Upgrade); ITEM(cursor_path_cache,Path);
    ITEM(latest_design_cache,Latest); ITEM(design_upkeep_once,Once);
    ITEM(startup_log_linear,Newlines); ITEM(startup_file_cache,File);
    ITEM(startup_lookup_hash,Hash); ITEM(startup_script_reader,Reader);
    ITEM(tooltip_cache,Tooltip); ITEM(flag_simd,Flag); ITEM(flag_expiry_skip,Expiry);
    ITEM(modifier_flush,Flush); ITEM(ship_parallel_chunk,Chunk); ITEM(fleet_daily_dead_code,Dead);
    a.add(s.alloc_cache && s.alloc_cache_mb > 0,"alloc_cache",{Id::Alloc}); ITEM(combat_no_copy,Combat); a.add(s.combat_target_wake, "combat_target_wake", {Id::TargetWake,Id::MicroPhase});
    a.add(s.carrier_full_fastpath,"carrier_full_fastpath",{Id::MicroCarrier,Id::MicroPhase});
    if (s.participant_empty_build == 2)
        a.add(true, "participant_empty_build", {Id::MicroParticipant,Id::CheckParticipant,Id::ShipBody,Id::MicroPhase});
    else a.add(s.participant_empty_build,"participant_empty_build",{Id::MicroParticipant,Id::MicroPhase});
    ITEM(colony_monthly_batch,Colony); ITEM(pop_jobs_single_pass,PopJobs); ITEM(trigger_eval,Trigger);
    ITEM(gateway_index,Gateway); ITEM(border_sources,Border); ITEM(gateway_prune,Prune);
    ITEM(design_static,Design); a.add(s.ship_override_span,"ship_override_span",{Id::Override,Id::DailyPhase}); ITEM(sensor_storm_once,Storm);
    ITEM(species_scratch_fill,Species); ITEM(modifier_scan_simd,Modifier);
    ITEM(utility_slot_prefix,Utility); ITEM(aura_fleet_chunk,Aura);
    if (s.ship_combat_only==2) a.add(true, "ship_combat_only", {Id::Ships,Id::ShipBody,Id::ShipsRecords});
    else ITEM(ship_combat_only,Ships);
    ITEM(save_fast_format,Format); ITEM(save_fast_writer,Writer); ITEM(render_rate,Render);
    ITEM(system_exit_batch,Exit); ITEM(craft_lookup,Craft);
    a.add(s.craft_trail_batch,"craft_trail_batch",{Id::Trail},s.craft_trail_batch==1 ? Read(Id::TrailRest) : Status{});
    a.add(s.craft_display, "craft_display", {Id::Flock,Id::FlockEnable});
    if (s.turret_store==1 && s.scene_thread)
        a.add(true, "turret_store", {Id::Turret,Id::TurretEnable,Id::TurretAhead,Id::TurretAheadSwitch});
    else a.add(s.turret_store, "turret_store", {Id::Turret,Id::TurretEnable});
    a.add(s.frame_tree_prefetch,"frame_tree_prefetch",{Id::Tree,Id::Tick});
    ITEM(particle_batch,Particle); ITEM(particle_scale_once,Scale); ITEM(particle_prefetch,Hint);
    ITEM(tick_render_fps,Tick);
    a.add(s.tick_render_fps > 0 && s.render_cap_between_ticks,"render_cap_between_ticks",{Id::Tick});
    a.add(s.ui_probe,"ui_probe",{Id::UiProbe,Id::ProbeSwitch});
    a.add(s.node_trace,"node_trace",{Id::NodeTrace,Id::NodesDelegate,Id::NodeLimit});
    a.add(s.phase_profile,"phase_profile",{Id::Phase,Id::PhaseSwitch});
    a.add(s.phase_profile && s.frame_wait_profile,"frame_wait_profile",{Id::FrameWait});
    ITEM(scope_profile,ScopeSwitch);
    a.add(s.gateway_profile,"gateway_profile",{Id::Gateway},s.gateway_profile==2 ? Read(Id::GatewayTrace) : Status{});
    a.add(s.design_profile,"design_profile",{Id::Design,Id::DesignTimers});
#undef ITEM
    if (live.load(std::memory_order_acquire) != load) return;
    due = ms + 300000;
    if (lastLoad != load || a.key != previous) {
        Log("%s", a.format(load,read!=nullptr).c_str());
        lastLoad = load;
        previous = std::move(a.key);
    }
}
} // namespace perf::state
