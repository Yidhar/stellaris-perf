#pragma once
#include <atomic>
#include <cstdint>

// Transitions only. Reasons must be string literals, never exception strings,
// game pointers or temporary buffers. No filesystem or formatting on a hot path.
namespace perf {
struct Settings;
namespace state {
enum class Id {
    MeshPass, MeshDevice, MeshThread, MeshPair, ExhaustFilm, ExhaustEvent, ExhaustThread, ExhaustHook,
    GalaxyShader, GalaxyHook, PinDevice, PinHook, AiClass, AiInstall, Nested, NodesDelegate, NodesGate,
    NodeInstall, TargetWake, Override, MicroCarrier, MicroParticipant, SimPF, Utility, Species, Modifier,
    Aura, Defaults, Design, Available, Batch, Trigger, Weight, Market, Storm, Colony, PopJobs, PopFaction,
    Gateway, Border, Prune, Combat, Flock, Turret, Particle, Scale, Hint, Trail, Craft, Exit, Tree,
    File, Newlines, Hash, Reader, Fm, UiPower, Reinforce, Upgrade, Path, Tooltip, Latest, Once, Format,
    Writer, Alloc, Render, Tick, Chunk, Dead, Flag, Expiry, Flush, Ships, PopNode, CheckParticipant, NodeLimit, AiLimit,
    FlockEnable, TurretEnable, ExhaustShader, MeshRest, ExhaustRest, ShipBody, LoadObserver,
    Opinion, Rule, ExhaustDrain, FleetSources, DecisionPrefix, BypassAccess, AiContext, FleetVerify,
    PopFlush, ShipsRecords, TrailRest, TurretAhead, TurretAheadSwitch, SceneIdle, SceneRate, DesignTimers,
    FrameWait, UiProbe, ProbeSwitch, NodeTrace, Phase, PhaseSwitch, ScopeSwitch, GatewayTrace,
    AppUpdate, MicroPhase, DailyPhase, BypassGuards, DefaultsCooldown, FailedPath, NameGuard, VariableNames, WideFlags,
    OpinionPrefix, OpinionTrigger, OpinionProfile, ScriptProfiler, StarSources, MilitaryBorder,
    MilitaryIndex, MilitaryPrune, RouteProfile, ProofFleetVerify, Count
};
enum class Level : unsigned { Normal, Paused, Waiting, Partial, Locked };
struct Status {
    Level level{};
    const char* reason{};
    uint64_t count{};
    unsigned retrySeconds{};
};
struct Slot {
    std::atomic<uint64_t> count{};
    std::atomic<const char*> why{};
    std::atomic<Level> level{};
};
inline constinit Slot slots[static_cast<unsigned>(Id::Count)]{};
inline Slot& At(Id id) noexcept { return slots[static_cast<unsigned>(id)]; }
inline void Note(Id id, Level level, const char* reason) noexcept {
    auto& e = At(id);
    e.count.fetch_add(1, std::memory_order_relaxed);
    e.why.store(reason, std::memory_order_relaxed);
    e.level.store(level, std::memory_order_release);
}
inline void Check(Id id, bool ok, const char* reason = "hook_or_layout", Level level = Level::Locked) noexcept {
    if (!ok) Note(id, level, reason);
}
// The base access hook still works without the optional proof paths.
// Closed-border validation runs only if the paired-wormhole proof passes.
inline void BypassProof(bool access, bool paired, bool closed) noexcept {
    if (!access) return;
    if (!paired) Note(Id::BypassGuards, Level::Partial, "paired_wormhole_guard");
    else if (!closed) Note(Id::BypassGuards, Level::Partial, "closed_borders_guard");
}
inline void Clear(Id id) noexcept { At(id).level.store(Level::Normal, std::memory_order_release); }
inline Status Read(Id id) noexcept {
    auto& e = At(id);
    return {e.level.load(std::memory_order_acquire), e.why.load(std::memory_order_relaxed),
            e.count.load(std::memory_order_relaxed)};
}
// Optional T74 adapter: on the settings worker return copies of published
// scalar state only. A static reason is required, the two outputs are independent.
using DisplayReader = void(*)(Status& galaxy, Status& system) noexcept;
inline constinit std::atomic<DisplayReader> displayReader{};
inline void SetDisplayReader(DisplayReader fn) noexcept { displayReader.store(fn, std::memory_order_release); }
// Display owners publish transitions, not pointers. A single atomic word
// gives the INI worker a coherent level, reason, retry tier and counter.
// A pending notification must never downgrade a lock raised by the player.
class DisplaySlot {
    std::atomic<uint64_t> value{};
public:
    Status Read() const noexcept;
    void Pause(bool occluded) noexcept;
    void Fail(const char* why, unsigned retrySeconds = 0) noexcept;
    void Resume() noexcept;
    void Reset() noexcept;
private:
    void Publish(Level, unsigned reason, unsigned delay) noexcept;
};
inline constinit DisplaySlot galaxyDisplay, systemDisplay;
void ReadDisplays(Status& galaxy, Status& system) noexcept;

// View-only dependencies are not permanent fuses. Only record changes;
// polling the same disabled state must not inflate the reason count.
inline void Dependency(Id id, bool available, const char* why) noexcept {
    if (available) {
        if (Read(id).level != Level::Normal) Clear(id);
    } else if (Read(id).level == Level::Normal) {
        Note(id, Level::Waiting, why);
    }
}

// These modes belong to the existing gateway and fleet hooks, not to
// star_sources. A country border verification is not a military index failure.
inline void RouteModes(int index, int prune, int profile) noexcept {
    Dependency(Id::MilitaryIndex, index == 1, "requires_gateway_index_1");
    Dependency(Id::MilitaryPrune, prune != 2, "gateway_prune_verify");
    Dependency(Id::RouteProfile, profile == 0, "gateway_profile");
}

void Service(const Settings& settings, uint64_t ms);
void ObserveGame(uintptr_t game, uintptr_t idler) noexcept;
} // namespace state
} // namespace perf
