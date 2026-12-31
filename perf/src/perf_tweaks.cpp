#include "perf_gpu_trace.hpp"
#include "perf_opinion_prefix.hpp"
#include "perf_state.hpp"
#include "perf_sim_prefetch.hpp"
#include "perf_tweaks.hpp"
#include "perf_hooks.hpp"
#include "perf_name_ids.hpp"
#include "perf_name_wide.hpp"
#include "wide_flag_rows.hpp"
#include "perf_ship_override_span.hpp"
#include "perf_engine.hpp"
#include "perf_shared.hpp"
#include "perf_phase.hpp"
#include "perf_alloc.hpp"
#include "perf_combat.hpp"
#include "perf_colony.hpp"
#include "perf_jobs.hpp"
#include "perf_nodes.hpp"
#include "perf_ai.hpp"
#include "perf_weight.hpp"
#include "perf_trigger.hpp"
#include "perf_ships.hpp"
#include "perf_save.hpp"
#include "perf_writer.hpp"
#include "perf_render.hpp"
#include "perf_frame_walks.hpp"
#include "perf_view.hpp"
#include "perf_trails.hpp"
#include "perf_craft_lookup.hpp"
#include "perf_exhaust.hpp"
#include "perf_flock.hpp"
#include "perf_instances.hpp"
#include "perf_pool.hpp"
#include "perf_particles.hpp"
#include "perf_frame_wait.hpp"
#include "perf_autodesign.hpp"
#include "perf_galaxy.hpp"
#include "galaxy/pins.hpp"
#include "perf_sim_passes.hpp"
#include "perf_scene.hpp"
#include "perf_micro.hpp"
#include "perf_gateway.hpp"
#include "perf_ui.hpp"
#include "perf_tooltip.hpp"
#include "perf_gui.hpp"
#include "perf_design.hpp"
#include "perf_startup.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include "perf_count.hpp"
#include <algorithm>
#include <windows.h>
#include <intrin.h>
#include <emmintrin.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace perf {

// ---- log ----------------------------------------------------------------------------------

namespace {
std::mutex g_log_mutex;
FILE* g_log = nullptr;
std::wstring g_log_dir;  // <plugin folder>\logs; empty = no files
}

void SetLogDirectory(const std::wstring& dir) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    g_log_dir = dir;
}

std::wstring LogDirectory() {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    return g_log_dir;
}

void Log(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (!g_log) {
        if (g_log_dir.empty()) return;
        CreateDirectoryW(g_log_dir.c_str(), nullptr);
        g_log = _wfopen((g_log_dir + L"\\stellaris_perf.log").c_str(), L"a");
        if (!g_log) return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    gpu_trace::SetLog(g_log);
}

namespace {

using FnHandleTurnTick = void (*)(void* game_state, void* commands);
using FnCalcOpinion = int (*)(const void* country, const void* other, void* reason);
using FnRuleEvaluate = bool (*)(const void* rule, void* scope, void* reason, uint8_t show_tooltip, bool flag);
using FnFleetManagerUpdate = void (*)(void* view);
using FnFleetViewEntryUpdate = void (*)(void* entry);
using FnTemplateGridUpdate = int (*)(void* controller, const void* templates, void* window, void* grid);
using FnHasFlag = bool (*)(const void* trigger, void* scope);
using FnGetFlags = const void* (*)(const void* trigger, void* scope);
using FnUpdateFlags = void (*)(void* flags);
using FnAddInvalid = void (*)(void* mgr, uint32_t node_id, uint32_t category);
using FnManagerUpdate = void (*)(void* mgr);
using FnNodeUpdate = void (*)(void* node);
using FnRandomLogGet = unsigned char* (*)();
using FnGetScope = void* (*)(const void* target, void* out_scope, const void* in_scope, const char* location);
using FnScopeCopy = void (*)(void* dst, const void* src);
using FnGetDynamicFlag = uint16_t* (*)(uint16_t* out, void* scope, const void* target, const void* base, const void* where,
                                       bool log);
using FnFleetPower = int64_t* (*)(const void* fleet, int64_t* out, int type, bool flag);

uintptr_t g_base = 0;
bool g_installed = false;
FnHandleTurnTick g_orig_turn_tick = nullptr;
FnCalcOpinion g_orig_opinion = nullptr;
FnRuleEvaluate g_orig_rule = nullptr;
FnFleetManagerUpdate g_orig_fm_update = nullptr;
FnFleetViewEntryUpdate g_orig_fv_update = nullptr;
FnTemplateGridUpdate g_orig_grid_update = nullptr;
FnHasFlag g_orig_has_flag = nullptr;
FnUpdateFlags g_orig_update_flags = nullptr;
FnAddInvalid g_orig_add_invalid = nullptr;
FnManagerUpdate g_orig_mgr_update = nullptr;
FnGetScope g_orig_get_scope = nullptr;
FnScopeCopy g_orig_scope_copy = nullptr;
FnGetDynamicFlag g_orig_dyn_flag = nullptr;
std::atomic<bool> g_scope_wanted{false}, g_scope_active{false};
uintptr_t g_scope_targets[3]{};
FnFleetPower g_orig_fleet_power = nullptr;

// Cache generation: bumped when the game date changes (checked after every HandleTurnTick) and
// when a setting changes. Entries of an older generation count as empty, so nothing is cleared.
std::atomic<uint64_t> g_gen{ 1 };
uint32_t g_last_day = 0;  // only the main thread (HandleTurnTick) touches it
// Unload drains the tick detour exactly (it spans a whole tick) and waits for ticks to pass.
std::atomic<int> g_in_tick{ 0 };
std::atomic<uint64_t> g_ticks_done{ 0 };
std::atomic<bool> g_opinion_on{ false };
std::atomic<bool> g_rule_on{ false };
// 0 = off, 1 = every rule, 2 = adaptive (only rules measured to gain from it)
std::atomic<int> g_rule_mode{ 0 };

struct Stats {
    std::atomic<uint64_t> hits{ 0 }, misses{ 0 }, bypass{ 0 };
};
Stats g_opinion_stats, g_rule_stats, g_fm_stats, g_fv_stats, g_reinforce_stats;
// flags: hits = static checks answered by the SIMD scan, misses = dynamic flag@scope checks left to
// the original, bypass = containers the hook could not read (left to the original)
Stats g_flag_stats;
// expiry: hits = UpdateFlags calls skipped (no timed flag), misses = passed to the original
Stats g_expiry_stats;
std::atomic<uint64_t> g_flag_mismatch{ 0 };

// Counting 30M+ calls a minute on shared atomics would itself cost more than the cache saves:
// each thread counts locally and publishes every 4096 events.
struct LocalCounts {
    uint32_t hits = 0, misses = 0, bypass = 0;
    void Tick(Stats& to) {
        if (hits + misses + bypass >= 4096) Flush(to);
    }
    void Flush(Stats& to) {
        to.hits.fetch_add(hits, std::memory_order_relaxed);
        to.misses.fetch_add(misses, std::memory_order_relaxed);
        to.bypass.fetch_add(bypass, std::memory_order_relaxed);
        hits = misses = bypass = 0;
    }
};
thread_local LocalCounts t_opinion_counts, t_rule_counts, t_fm_counts, t_fv_counts, t_flag_counts, t_expiry_counts;

// ---- profile: what the hooked functions cost, split into the main (tick) thread and the others --

// Only while the hook's cache is off: then every call goes to the original and is timed. Nested
// calls (a rule evaluating rules) count once, in the outermost call.
std::atomic<bool> g_profile{ false };
std::atomic<DWORD> g_main_tid{ 0 };
double g_ms_per_cycle = 0;
std::atomic<uint64_t> g_tick_cycles{ 0 };
uint32_t g_profile_day0 = 0;  // game day when profiling started (0 until a game is loaded)
uint32_t g_scope_day0 = 0;    // same for scope_profile

struct Prof {
    std::atomic<uint64_t> calls[2]{}, cycles[2]{};  // [0] = main thread, [1] = others
    void Reset() {
        for (int i = 0; i < 2; ++i) calls[i] = 0, cycles[i] = 0;
    }
};
Prof g_opinion_prof, g_rule_prof;

struct LocalProf {
    uint64_t calls[2] = {}, cycles[2] = {};
    uint32_t pending = 0;
    int depth = 0;
    void Flush(Prof& to) {
        for (int i = 0; i < 2; ++i) {
            to.calls[i].fetch_add(calls[i], std::memory_order_relaxed);
            to.cycles[i].fetch_add(cycles[i], std::memory_order_relaxed);
            calls[i] = cycles[i] = 0;
        }
        pending = 0;
    }
};
thread_local LocalProf t_opinion_prof, t_rule_prof;

template <class F>
auto Timed(LocalProf& lp, Prof& to, F&& call) {
    if (lp.depth++ != 0) {
        auto r = call();
        --lp.depth;
        return r;
    }
    const uint64_t t0 = __rdtsc();
    auto r = call();
    const uint64_t dt = __rdtsc() - t0;
    --lp.depth;
    const int bucket = GetCurrentThreadId() == g_main_tid.load(std::memory_order_relaxed) ? 0 : 1;
    ++lp.calls[bucket];
    lp.cycles[bucket] += dt;
    if (++lp.pending >= 1024) lp.Flush(to);
    return r;
}

// A quarter of one core's L2 cache (unified or data), in 64-byte sets, as a power of two in
// [1024, 32768]; 4096 (256 KB) when the size cannot be read.
size_t RuleSetsForL2() {
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
    std::vector<unsigned char> buf(len);
    size_t l2 = 0;
    if (len && GetLogicalProcessorInformationEx(RelationCache, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len)) {
        for (DWORD off = 0; off < len;) {
            auto* info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + off);
            if (info->Relationship == RelationCache && info->Cache.Level == 2 &&
                (info->Cache.Type == CacheUnified || info->Cache.Type == CacheData)) {
                l2 = info->Cache.CacheSize;
                break;
            }
            off += info->Size;
        }
    }
    size_t sets = 4096;
    if (l2) {
        sets = 1024;
        while (sets * 2 * 64 <= l2 / 4 && sets < 32768) sets *= 2;
    }
    Log("rule cache: L2 %zu KB -> %zu sets (%zu KB per thread)", l2 / 1024, sets, sets * 64 / 1024);
    return sets;
}

double CalibrateMsPerCycle() {
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    const uint64_t c0 = __rdtsc();
    Sleep(200);
    const uint64_t c1 = __rdtsc();
    QueryPerformanceCounter(&b);
    return (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart / (double)(c1 - c0);
}

inline uint64_t Mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xFF51AFD7ED558CCDull;
}

// Every per-thread table, so Uninstall can free them once no detour runs any more.
std::mutex g_tables_mutex;
std::vector<void*> g_tables;

template <class T>
T* Table(T*& slot, size_t n) {
    if (!slot) {
        slot = (T*)calloc(n, sizeof(T));  // gen 0 = empty; generations start at 1
        std::lock_guard<std::mutex> lock(g_tables_mutex);
        g_tables.push_back(slot);
    }
    return slot;
}

// ---- opinion: direct-mapped per-thread table ----------------------------------------------

struct OpinionEntry {
    uint64_t gen;
    const void* a;
    const void* b;
    int value;
};
constexpr size_t kOpinionSlots = 1u << 14;  // 16K entries, 512 KB per thread
thread_local OpinionEntry* t_opinion = nullptr;

// ---- rules: 4-way set-associative per-thread table ----------------------------------------

// Identity of one scope slot: object type, local object pointer (set for local scopes), and id.
struct ScopeId {
    uint64_t type;
    uint64_t local;
    uint32_t id;
    uint32_t pad;
};
struct RuleKey {
    const void* rule;
    ScopeId self, from, root, prev;
};
// A day has ~100K distinct (rule, scope) keys, so entries keep only a 64-bit hash of the key: four
// 16-byte entries share one cache line. A false hit needs a 64-bit collision within one generation.
struct RuleEntry {
    uint64_t hash;
    uint32_t gen;
    uint8_t value;
    uint8_t pad[3];
};
struct alignas(64) RuleSet {
    RuleEntry way[4];
};
// Sets per thread: a quarter of one core's L2 (64-byte sets), set once at Install from
// GetLogicalProcessorInformationEx, so the table stays cache-resident on any CPU.
size_t g_rule_sets = 4096;
thread_local RuleSet* t_rules = nullptr;

uint64_t HashKey(const RuleKey& k) {
    uint64_t h = (uint64_t)k.rule;
    const ScopeId* slots[4] = { &k.self, &k.from, &k.root, &k.prev };
    for (const ScopeId* p : slots) {
        h = Mix(Mix(h, p->type), p->id);
        h = Mix(h, p->local);
    }
    return h ^ (h >> 33);  // the multiply leaves the low bits weak; they pick the set and way
}

// CEventScope, from the SDK (CEventScope::Copy's own reads): the scope type (u64), the object id (u32), the local
// object pointer; root, from and prev (each points at the scope itself when unset); the size of the
// CPdxHybridArray<CEventScopeParameter,4>.
constexpr size_t kScopeType = (size_t)sdk::rt::CEventScope_type, kScopeId = (size_t)sdk::rt::CEventScope_id;
constexpr size_t kScopeLocal = (size_t)sdk::rt::CEventScope_local, kScopeRoot = (size_t)sdk::rt::CEventScope_root;
constexpr size_t kScopeFrom = (size_t)sdk::rt::CEventScope_from, kScopePrev = (size_t)sdk::rt::CEventScope_prev;
constexpr size_t kScopeParamCount = (size_t)sdk::rt::CEventScope_param_count;

void ReadSlot(const unsigned char* s, ScopeId* out) {
    out->type = *(const uint64_t*)(s + kScopeType);
    out->id = *(const uint32_t*)(s + kScopeId);
    out->local = *(const uint64_t*)(s + kScopeLocal);
}

// Builds the cache key; false when the scope carries parameters (the rule may read them) or a
// read faults.
bool BuildRuleKey(const void* rule, const void* scope, RuleKey* key) {
    memset(key, 0, sizeof(*key));
    key->rule = rule;
    __try {
        const auto* s = (const unsigned char*)scope;
        if (*(const uint32_t*)(s + kScopeParamCount) != 0) {
            return false;
        }
        ReadSlot(s, &key->self);
        const size_t links[3] = { kScopeFrom, kScopeRoot, kScopePrev };
        ScopeId* outs[3] = { &key->from, &key->root, &key->prev };
        for (int i = 0; i < 3; ++i) {
            const auto* p = *(const unsigned char* const*)(s + links[i]);
            if (p && p != s) {
                ReadSlot(p, outs[i]);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

bool BuildScopeKey(const void* scope, ScopeKey* key) {
    memset(key, 0, sizeof(*key));
    RuleKey k;
    bool saved_targets = false;
    __try {
        saved_targets = *(void* const*)((const unsigned char*)scope + sdk::rt::CEventScope_event_targets) != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (saved_targets || !BuildRuleKey(nullptr, scope, &k)) return false;
    const ScopeId* slots[4] = { &k.self, &k.from, &k.root, &k.prev };
    for (int i = 0; i < 4; ++i) {
        key->type[i] = slots[i]->type;
        key->local[i] = slots[i]->local;
        key->id[i] = slots[i]->id;
    }
    return true;
}

void* RegisterTable(size_t bytes) {
    void* p = calloc(1, bytes);
    if (!p) return nullptr;
    try {
        std::lock_guard<std::mutex> lock(g_tables_mutex);
        g_tables.push_back(p);
    } catch (...) {
        free(p);
        return nullptr;
    }
    return p;
}

namespace {

uint32_t ReadGameDay() {
    __try {
        const uintptr_t gs = *(const uintptr_t*)(g_base + sdk::glob::g_CurrentGameState);
        return gs ? *(const uint32_t*)(gs + sdk::rt::CGameState_date_hours) / 24 : 0;  // the date is stored in hours
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

#include "decision_prefix.hpp"

// ---- fleet manager: fleet military power while the window updates ---------------------------

// CFleetManagerFleetTemplateGridEntry::Update formats every visible template's power each frame,
// and CFleet::CalcMilitaryPower recomputes every ship's full stats for it. Cache it only inside
// CFleetManagerView::Update (the AI and the simulation call the same function), for at most one
// second of real time and never across a game day, keyed also by the fleet's ship array and count
// so a merge or split shows up at once.
std::atomic<bool> g_fm_on{ false };
thread_local int t_in_fm = 0;
thread_local void* t_fm_view = nullptr;

// The rest of the in-game GUI asks the same way. The fleet window (the selected fleets): CFleetViewEntry::OnUpdate runs
// for every shown entry every frame and gets the power to show from CFleet::BuildFleetOffensivePowerString, which
// calls the same CFleet::CalcMilitaryPower with "not the cached per-ship value": every ship's hull, armor, shields,
// evasion and damage are worked out again. So do the outliner's fleet rows (ten times a second, every fleet) and a
// fleet's tooltip (the map icons ask for the cheap sum of the per-ship values, which is left alone). The same cache
// answers the "from scratch" calls under the same limits (one second of real time, never across a game day, the
// fleet's ship array and count in the key) wherever the calling thread is inside a per-frame GUI update
// (phase::GuiDepth), and every call inside a fleet window entry's update. The simulation never is in the GUI context:
// a tick suspends it, and the workers have none.
std::atomic<bool> g_fv_on{ false };
bool g_fv_hooked = false;
thread_local int t_in_fv = 0;
std::atomic<uint64_t> g_fv_cycles{ 0 };  // time inside the entries' updates (TSC), for the benchmarks

// CFleetManagerView::Update reruns CalcAllShipsToReinforce whenever its inlined
// ShouldUpdateExpensiveThisFrame(8) is true (10 ms of every 80 ms, changed or not), and it is the
// window's biggest cost while the game runs. The flag is stored at the start of Update and read
// after CFleetManagerTemplateGridController::Update, the first call in between: its detour clears
// the flag again unless g_reinforce_ms have passed since the last recalculation.
std::atomic<int> g_reinforce_ms{ 0 };

// Read-only statistics for benchmarks (perf_shared.hpp)
SharedStats* g_shared = nullptr;
HANDLE g_shared_map = nullptr;
}  // namespace
SharedStats* Shared() { return g_shared; }
namespace {

void CreateShared() {
    char name[64];
    wsprintfA(name, "Local\\stellaris_perf_stats_%lu", GetCurrentProcessId());
    g_shared_map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedStats), name);
    if (!g_shared_map) return;
    g_shared = (SharedStats*)MapViewOfFile(g_shared_map, FILE_MAP_WRITE, 0, 0, sizeof(SharedStats));
    if (!g_shared) return;
    memset(g_shared, 0, sizeof(SharedStats));
    g_shared->size = sizeof(SharedStats);
    g_shared->magic = kSharedMagic;
}

void DestroyShared() {
    SharedStats* shared = g_shared;
    g_shared = nullptr;
    if (shared) UnmapViewOfFile(shared);
    if (g_shared_map) CloseHandle(g_shared_map);
    g_shared_map = nullptr;
}
uint64_t g_last_reinforce = 0;  // GetTickCount64 of the last recalculation let through (main thread)

// A CPdxArray member: the data pointer is at the member's offset, the count a fixed distance after it (the flag
// containers' ids pointer and count, the same array type).
constexpr ptrdiff_t kArrayCount = sdk::rt::CPdxIntegerFlags_count - sdk::rt::CPdxIntegerFlags_ids;

struct FleetPowerEntry {
    const void* fleet;
    uint64_t ships;  // ship array pointer (sdk::ent::CFleet::ships)
    uint64_t stamp;  // generation << 32 | real-time second
    int32_t count;   // ship count (the array's count, kArrayCount after the pointer)
    int32_t type;
    int64_t value;
    bool flag;
};
constexpr size_t kFleetPowerSlots = 1u << 12;
thread_local FleetPowerEntry* t_fleet_power = nullptr;

// ---- detours ------------------------------------------------------------------------------

// A worker may be walking one of the affected loops during INI reload.
// Publish all four modes together and switch only on the tick owner.
std::atomic<uint32_t> g_pending_passes{0};
uint32_t g_active_passes = 0;
uint32_t passMode(int n) { return n == 1 || n == 2 ? static_cast<uint32_t>(n) : 0; }

void SyncPasses() {
    const uint32_t next = g_pending_passes.load(std::memory_order_acquire);
    if (next == g_active_passes) return;
    species_scratch_fill::Apply(next & 3u);
    modifier_scan_simd::Apply((next >> 2) & 3u);
    utility_slot_prefix::Apply((next >> 4) & 3u);
    aura_fleet_chunk::Apply((next >> 6) & 3u);
    g_active_passes = next;
}

void HandleTurnTickDetour(void* game_state, void* commands) {
    const bool scope_want = g_scope_wanted.load(std::memory_order_acquire);
    if (scope_want != g_scope_active.load(std::memory_order_relaxed)) {
        for (auto rva : g_scope_targets) {
            if (!rva) continue;
            if (scope_want) MH_QueueEnableHook((void*)(g_base + rva));
            else MH_QueueDisableHook((void*)(g_base + rva));
        }
        if (MH_ApplyQueued() == MH_OK) {
            g_scope_active.store(scope_want, std::memory_order_release);
            state::Clear(state::Id::ScopeSwitch);
        } else if (state::Read(state::Id::ScopeSwitch).level == state::Level::Normal)
            state::Note(state::Id::ScopeSwitch,state::Level::Waiting,"scope_transition");
    }
    colony::ApplyDiagnosticHooksAtTick();
    autodesign::SyncAvailableAtTick();
    autodesign::SyncDefaultsAtTick();
    g_in_tick.fetch_add(1);
    g_main_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
    SyncPasses();
    state::Dependency(state::Id::ScriptProfiler,
                      !*reinterpret_cast<const uint8_t*>(g_base + sdk::glob::g_ScriptProfiler), "script_profiler");
    opinion78::Begin();
    ship_override_span::Begin();
    sim_prefetch::Begin();
    combat::Sync();  // the worker threads are idle between ticks: the only safe moment to change code they run
    render::TickBegin();
    ui::TickBegin();
    const bool ph = phase::Enter(phase::kTick);
    const bool tick_profile = g_profile.load(std::memory_order_relaxed);
    const uint64_t t0 = tick_profile ? __rdtsc() : 0;
    const int gui = phase::SuspendGui();  // the simulation is never the GUI, wherever the tick was started from
    g_orig_turn_tick(game_state, commands);
    phase::ResumeGui(gui);
    phase::Exit(ph);
    phase::OnTickEnd();
    render::TickEnd();
    ui::TickEnd();
    if (tick_profile) g_tick_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    g_ticks_done.fetch_add(1);
    g_in_tick.fetch_sub(1);
    const uint32_t day = ReadGameDay();
    ship_override_span::End();
    // a profile switched on before a game was loaded (DLL injected at the main menu) starts now
    sim_prefetch::End();
    if (g_profile_day0 == 0) g_profile_day0 = day;
    if (g_scope_day0 == 0) g_scope_day0 = day;
    if (day != g_last_day) {
        g_last_day = day;
        g_gen.fetch_add(1, std::memory_order_relaxed);
        nodes::OnDay(day);
    }
}

int CalcOpinionDetour(const void* country, const void* other, void* reason) {
    if (!g_opinion_on.load(std::memory_order_relaxed)) {
        if (g_profile.load(std::memory_order_relaxed)) {
            return Timed(t_opinion_prof, g_opinion_prof, [&] { return g_orig_opinion(country, other, reason); });
        }
        if (auto* w = opinion78::window)
            return opinion78::directed(w, uintptr_t(_ReturnAddress()), g_orig_opinion, country, other, reason);
        return g_orig_opinion(country, other, reason);
    }
    LocalCounts& counts = t_opinion_counts;
    if (reason) {
        ++counts.bypass;
        counts.Tick(g_opinion_stats);
        return g_orig_opinion(country, other, reason);
    }
    const uint64_t gen = g_gen.load(std::memory_order_relaxed);
    OpinionEntry& e = Table(t_opinion, kOpinionSlots)[(Mix((uint64_t)country, (uint64_t)other) >> 40) & (kOpinionSlots - 1)];
    if (e.gen == gen && e.a == country && e.b == other) {
        ++counts.hits;
        counts.Tick(g_opinion_stats);
        return e.value;
    }
    ++counts.misses;
    counts.Tick(g_opinion_stats);
    const int value = g_orig_opinion(country, other, reason);
    e.gen = gen;
    e.a = country;
    e.b = other;
    e.value = value;
    return value;
}

// Per-rule profile (rule_profile=1): calls and cycles per rule index (the int at the start of a
// CScriptedRule) and per path taken: the game's evaluation with the cache off, bypass (reason or
// scope parameters), cache hit, cache miss. It shows which rules are worth caching and whether a
// cache hit (key build + table probe) is actually cheaper than evaluating the rule.
enum RulePath { kRuleOrig, kRuleBypass, kRuleHit, kRuleMiss, kRulePaths };
constexpr int kRuleIndexSlots = 1024;
std::atomic<bool> g_rule_profile{ false };
std::atomic<uint64_t> g_rule_prof_calls[kRulePaths][kRuleIndexSlots];
std::atomic<uint64_t> g_rule_prof_tcalls[kRulePaths][kRuleIndexSlots];  // calls that were timed
std::atomic<uint64_t> g_rule_prof_cycles[kRulePaths][kRuleIndexSlots];

struct LocalRuleProf {
    uint64_t calls[kRulePaths][kRuleIndexSlots];
    uint64_t tcalls[kRulePaths][kRuleIndexSlots];
    uint64_t cycles[kRulePaths][kRuleIndexSlots];
    uint32_t pending;
    uint32_t tick;
};

// Adaptive mode. Per rule index: is the cache used for it. Rules start uncached. Every ~30 s a
// learning window of ~4 s sends every rule through the cache; at its end each rule is judged on
// what was measured since the last decision: the expected cost with the cache,
// h * hit + (1 - h) * miss, against the cost of the game's evaluation (from 1/32 of all calls,
// which always skip the cache, plus the uncached rules' own calls). Enabled when it is below 85%
// of the evaluation cost, disabled again above 95%. 1/8 of the calls are timed with rdtsc.
std::atomic<bool> g_rule_learning{ false };
std::atomic<uint8_t> g_rule_enabled[kRuleIndexSlots];
std::atomic<int> g_rule_enabled_count{ 0 };
std::atomic<double> g_rule_saving_ns_per_s{ 0.0 };
thread_local LocalRuleProf* t_rule_detail = nullptr;

void FlushRuleProf(LocalRuleProf* lp) {
    for (int p = 0; p < kRulePaths; ++p) {
        for (int i = 0; i < kRuleIndexSlots; ++i) {
            if (lp->calls[p][i]) {
                g_rule_prof_calls[p][i].fetch_add(lp->calls[p][i], std::memory_order_relaxed);
                g_rule_prof_tcalls[p][i].fetch_add(lp->tcalls[p][i], std::memory_order_relaxed);
                g_rule_prof_cycles[p][i].fetch_add(lp->cycles[p][i], std::memory_order_relaxed);
                lp->calls[p][i] = lp->tcalls[p][i] = lp->cycles[p][i] = 0;
            }
        }
    }
    lp->pending = 0;
}

bool RuleEvaluateCached(const void* rule, void* scope, void* reason, uint8_t show_tooltip, bool flag, int* path) {
    LocalCounts& counts = t_rule_counts;
    RuleKey key;
    if (reason || !BuildRuleKey(rule, scope, &key)) {
        ++counts.bypass;
        counts.Tick(g_rule_stats);
        *path = kRuleBypass;
        return g_orig_rule(rule, scope, reason, show_tooltip, flag);
    }
    const uint32_t gen = (uint32_t)g_gen.load(std::memory_order_relaxed);
    const uint64_t hash = HashKey(key);
    RuleSet& set = Table(t_rules, g_rule_sets)[(hash >> 7) & (g_rule_sets - 1)];
    RuleEntry* victim = &set.way[hash & 3];  // all four live: evict a pseudo-random way
    for (RuleEntry& e : set.way) {
        if (e.gen != gen) {
            victim = &e;
        } else if (e.hash == hash) {
            ++counts.hits;
            counts.Tick(g_rule_stats);
            *path = kRuleHit;
            return e.value != 0;
        }
    }
    ++counts.misses;
    counts.Tick(g_rule_stats);
    *path = kRuleMiss;
    const bool value = g_orig_rule(rule, scope, reason, show_tooltip, flag);
    // Reuse the generation read before the call: a day change during it makes the entry stale.
    victim->hash = hash;
    victim->gen = gen;
    victim->value = value ? 1 : 0;
    return value;
}

bool RuleEvaluateCore(const void* rule, void* scope, void* reason, uint8_t show_tooltip, bool flag, int* path) {
    if (!g_rule_on.load(std::memory_order_relaxed)) {
        *path = kRuleOrig;
        return g_orig_rule(rule, scope, reason, show_tooltip, flag);
    }
    return RuleEvaluateCached(rule, scope, reason, show_tooltip, flag, path);
}

int RuleIndex(const void* rule) {
    int index = 0;
    __try {
        index = *(const int32_t*)((const char*)rule + sdk::rt::CScriptedRule_index);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        index = 0;
    }
    return (index < 0 || index >= kRuleIndexSlots) ? kRuleIndexSlots - 1 : index;
}

bool RuleEvaluateAdaptive(const void* rule, void* scope, void* reason, uint8_t show_tooltip, bool flag) {
    const int index = RuleIndex(rule);
    LocalRuleProf* lp = Table(t_rule_detail, 1);
    const uint32_t tick = ++lp->tick;
    const bool sample_orig = (tick & 31) == 0;
    const bool cached = !sample_orig && (g_rule_learning.load(std::memory_order_relaxed) ||
                                         g_rule_enabled[index].load(std::memory_order_relaxed));
    const bool timed = sample_orig || (tick & 7) == 1;
    int path = kRuleOrig;
    const uint64_t t0 = timed ? __rdtsc() : 0;
    const bool value = cached ? RuleEvaluateCached(rule, scope, reason, show_tooltip, flag, &path)
                              : g_orig_rule(rule, scope, reason, show_tooltip, flag);
    if (timed) {
        ++lp->tcalls[path][index];
        lp->cycles[path][index] += __rdtsc() - t0;
    }
    ++lp->calls[path][index];
    if (++lp->pending >= 8192) FlushRuleProf(lp);
    return value;
}

void DumpRuleProfile();

// Runs every ~2 s on the worker thread (Publish): opens and closes the learning window and
// re-decides after each window.
void RuleAdaptiveStep() {
    static int step = 0;
    static uint64_t prev_calls[kRulePaths][kRuleIndexSlots], prev_tcalls[kRulePaths][kRuleIndexSlots],
        prev_cycles[kRulePaths][kRuleIndexSlots];
    static double prev_time = 0;
    const int phase = step++ % 15;  // 15 steps of ~2 s
    if (phase == 13) {
        g_rule_learning = true;
        return;
    }
    if (phase != 0) return;
    g_rule_learning = false;
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    const double now = (double)c.QuadPart / (double)f.QuadPart;
    const double seconds = prev_time > 0 ? now - prev_time : 0;
    prev_time = now;
    const double ns_per_cycle = g_ms_per_cycle * 1e6;
    int enabled = 0;
    double saving = 0;
    for (int i = 0; i < kRuleIndexSlots; ++i) {
        uint64_t n[kRulePaths], t[kRulePaths], cy[kRulePaths];
        for (int p = 0; p < kRulePaths; ++p) {
            const uint64_t a = g_rule_prof_calls[p][i].load(), b = g_rule_prof_tcalls[p][i].load(),
                           d = g_rule_prof_cycles[p][i].load();
            n[p] = a - prev_calls[p][i];
            t[p] = b - prev_tcalls[p][i];
            cy[p] = d - prev_cycles[p][i];
            prev_calls[p][i] = a;
            prev_tcalls[p][i] = b;
            prev_cycles[p][i] = d;
        }
        bool on = g_rule_enabled[i].load() != 0;
        const uint64_t cached = n[kRuleHit] + n[kRuleMiss];
        if (cached >= 64 && t[kRuleHit] + t[kRuleMiss] >= 16 && t[kRuleOrig] >= 8) {
            const double h = (double)n[kRuleHit] / (double)cached;
            const double orig = cy[kRuleOrig] * ns_per_cycle / t[kRuleOrig];
            const double miss = t[kRuleMiss] ? cy[kRuleMiss] * ns_per_cycle / t[kRuleMiss] : orig * 2;
            const double hit = t[kRuleHit] ? cy[kRuleHit] * ns_per_cycle / t[kRuleHit] : miss;
            const double est = h * hit + (1 - h) * miss;
            if (on && est > 0.95 * orig) on = false;
            else if (!on && est < 0.85 * orig) on = true;
            if (on && seconds > 0) {
                const uint64_t all = n[kRuleOrig] + n[kRuleHit] + n[kRuleMiss];
                saving += (orig - est) * (double)all / seconds;
            }
        }
        g_rule_enabled[i] = on ? 1 : 0;
        enabled += on;
    }
    g_rule_enabled_count = enabled;
    g_rule_saving_ns_per_s = saving;
    if (g_rule_profile.load()) DumpRuleProfile();
}

bool RuleEvaluateDetour(const void* rule, void* scope, void* reason, uint8_t show_tooltip, bool flag) {
    if (g_rule_mode.load(std::memory_order_relaxed) == 2) {
        return RuleEvaluateAdaptive(rule, scope, reason, show_tooltip, flag);
    }
    int path = kRuleOrig;
    if (!g_rule_profile.load(std::memory_order_relaxed)) {
        if (!g_rule_on.load(std::memory_order_relaxed) && g_profile.load(std::memory_order_relaxed)) {
            return Timed(t_rule_prof, g_rule_prof,
                         [&] { return g_orig_rule(rule, scope, reason, show_tooltip, flag); });
        }
        return RuleEvaluateCore(rule, scope, reason, show_tooltip, flag, &path);
    }
    const uint64_t t0 = __rdtsc();
    const bool value = RuleEvaluateCore(rule, scope, reason, show_tooltip, flag, &path);
    const uint64_t dt = __rdtsc() - t0;
    int index = 0;
    __try {
        index = *(const int32_t*)((const char*)rule + sdk::rt::CScriptedRule_index);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        index = 0;
    }
    if (index < 0 || index >= kRuleIndexSlots) index = kRuleIndexSlots - 1;
    LocalRuleProf* lp = Table(t_rule_detail, 1);
    ++lp->tcalls[path][index];
    ++lp->calls[path][index];
    lp->cycles[path][index] += dt;
    if (++lp->pending >= 8192) FlushRuleProf(lp);
    return value;
}

// A rule's name, the way CScriptedRule::Evaluate builds "CGameRules::<name>.Evaluate": the rule's index picks a token
// (sdk::glob::CScriptedRule_TokenByIndex), whose text is the token table's entry.
bool RuleName(int index, char* out, size_t cap) {
    __try {
        const int32_t token = *(const int32_t*)(g_base + sdk::glob::CScriptedRule_TokenByIndex + (size_t)index * sizeof(int32_t));
        const unsigned char* lexer = (const unsigned char*)(g_base + sdk::glob::CStaticLexer_Instance);
        const EngineString* entries = *(const EngineString* const*)(lexer + sdk::rt::CStaticLexer_entries);
        if (!entries || token < 0 || token >= *(const int32_t*)(lexer + sdk::rt::CStaticLexer_built)) return false;
        const size_t n = entries[token].text.size();
        if (n == 0 || n >= cap) return false;
        memcpy(out, entries[token].text.data(), n);
        out[n] = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

#include "perf_sensor_storm.hpp"
bool prepareDecision = false;
bool sensorPrepared = false, sensorInstalled = false;

void DumpRuleProfile() {
    std::wstring dir;
    {
        std::lock_guard<std::mutex> lock(g_log_mutex);
        dir = g_log_dir;
    }
    if (dir.empty()) return;
    CreateDirectoryW(dir.c_str(), nullptr);
    FILE* f = _wfopen((dir + L"\\stellaris_perf_rules.csv").c_str(), L"w");
    if (!f) return;
    fprintf(f, "rule_index,path,calls,timed_calls,cycles,ns_per_timed_call,cache_enabled,rule\n");
    static const char* names[kRulePaths] = { "orig", "bypass", "hit", "miss" };
    for (int p = 0; p < kRulePaths; ++p) {
        for (int i = 0; i < kRuleIndexSlots; ++i) {
            const uint64_t n = g_rule_prof_calls[p][i].load(), t = g_rule_prof_tcalls[p][i].load(),
                           c = g_rule_prof_cycles[p][i].load();
            if (!n) continue;
            char rule[96] = "";  // the last slot collects every index beyond the table: no name
            if (i < kRuleIndexSlots - 1 && !RuleName(i, rule, sizeof rule)) rule[0] = 0;
            fprintf(f, "%d,%s,%llu,%llu,%llu,%.1f,%d,%s\n", i, names[p], (unsigned long long)n, (unsigned long long)t,
                    (unsigned long long)c, t ? c * g_ms_per_cycle * 1e6 / t : 0.0, (int)g_rule_enabled[i].load(), rule);
        }
    }
    fclose(f);
}

void FleetManagerUpdateDetour(void* view) {
    ++t_in_fm;
    void* outer = t_fm_view;
    t_fm_view = view;
    if (SharedStats* shared = g_shared) InterlockedIncrement64((volatile LONG64*)&shared->fleet_manager_updates);
    g_orig_fm_update(view);
    t_fm_view = outer;
    --t_in_fm;
}

int TemplateGridUpdateDetour(void* controller, const void* templates, void* window, void* grid) {
    const int ms = g_reinforce_ms.load(std::memory_order_relaxed);
    if (ms > 0 && t_fm_view) {
        // ~12 events a second: count straight into the shared stats
        __try {
            auto* due = (volatile uint8_t*)((char*)t_fm_view + sdk::rt::CFleetManagerView_reinforce_due);
            if (*due) {
                const uint64_t now = GetTickCount64();
                if (now - g_last_reinforce < (uint64_t)ms) {
                    *due = 0;
                    g_reinforce_stats.hits.fetch_add(1, std::memory_order_relaxed);  // skipped
                    if (SharedStats* shared = g_shared) InterlockedIncrement64((volatile LONG64*)&shared->reinforce_skipped);
                } else {
                    g_last_reinforce = now;
                    g_reinforce_stats.misses.fetch_add(1, std::memory_order_relaxed);  // let through
                    if (SharedStats* shared = g_shared) InterlockedIncrement64((volatile LONG64*)&shared->reinforce_passed);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_reinforce_stats.bypass.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return g_orig_grid_update(controller, templates, window, grid);
}

struct FleetViewScope {
    FleetViewScope() { ++t_in_fv; }
    ~FleetViewScope() { --t_in_fv; }
};

void FleetViewEntryUpdateDetour(void* entry) {
    // This entry only feeds GUI diagnostics; the normal UI cache does not need
    // a QPC sample or a shared counter on every fleet-row update.
    if (!g_fv_on.load(std::memory_order_relaxed)) {
        g_orig_fv_update(entry);
        return;
    }
    const FleetViewScope scope;
    if (SharedStats* shared = g_shared) InterlockedIncrement64((volatile LONG64*)&shared->fleet_view_updates);
    const uint64_t t0 = __rdtsc();
    g_orig_fv_update(entry);
    g_fv_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
}

int64_t* FleetPowerDetour(const void* fleet, int64_t* out, int type, bool flag) {
    const bool manager = t_in_fm != 0 && g_fm_on.load(std::memory_order_relaxed);
    // inside a fleet window entry's update; anywhere else in the GUI only the "from scratch" variant, which no
    // simulation code asks for (its callers are the windows, the outliner and the tooltips)
    const bool view = !manager && (t_in_fv != 0 || (!flag && phase::GuiDepth() > 0)) && g_fv_on.load(std::memory_order_relaxed);
    if (!manager && !view) {
        return g_orig_fleet_power(fleet, out, type, flag);
    }
    // The GUI's lookups are few (a handful per frame) and the benchmarks read their counts: those are published at
    // once (Flush), the manager's every 4096 (Tick).
    LocalCounts& counts = view ? t_fv_counts : t_fm_counts;
    Stats& stats = view ? g_fv_stats : g_fm_stats;
    uint64_t ships;
    int32_t count;
    __try {
        ships = *(const uint64_t*)((const char*)fleet + sdk::ent::CFleet::ships);
        count = *(const int32_t*)((const char*)fleet + sdk::ent::CFleet::ships + kArrayCount);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++counts.bypass;
        view ? counts.Flush(stats) : counts.Tick(stats);
        return g_orig_fleet_power(fleet, out, type, flag);
    }
    const uint64_t stamp = (g_gen.load(std::memory_order_relaxed) << 32) | (uint32_t)(GetTickCount64() / 1000);
    FleetPowerEntry& e = Table(t_fleet_power, kFleetPowerSlots)[(Mix((uint64_t)fleet, (uint64_t)type) >> 40) &
                                                                (kFleetPowerSlots - 1)];
    if (e.fleet == fleet && e.stamp == stamp && e.ships == ships && e.count == count && e.type == type &&
        e.flag == flag) {
        ++counts.hits;
        view ? counts.Flush(stats) : counts.Tick(stats);
        *out = e.value;
        return out;
    }
    ++counts.misses;
    view ? counts.Flush(stats) : counts.Tick(stats);
    int64_t* r = g_orig_fleet_power(fleet, out, type, flag);
    e.fleet = fleet;
    e.ships = ships;
    e.stamp = stamp;
    e.count = count;
    e.type = type;
    e.flag = flag;
    e.value = *r;
    return r;
}

// ---- flags: has_*_flag and daily expiry --------------------------------------------------------

// CPdxIntegerFlags keeps its flag ids (u16) in an unordered array: set appends, remove swaps with
// the last element, and a has_*_flag check scans the whole array (a miss reads every id). The
// engine's loop compares one id per iteration; ContainsU16 answers the same "is id among
// ids[0..n)" with SSE2, 8 ids per compare, and never reads at or past n.
std::atomic<int> g_flag_mode{ 0 };  // 0 = off, 1 = SIMD, 2 = verify (original answers, SIMD compared)
std::atomic<bool> g_expiry_skip{ false };

bool ContainsU16(const uint16_t* ids, int n, uint16_t id) {
    int i = 0;
    if (n >= 8) {
        const __m128i key = _mm_set1_epi16((short)id);
        for (; i + 32 <= n; i += 32) {
            const __m128i a = _mm_cmpeq_epi16(_mm_loadu_si128((const __m128i*)(ids + i)), key);
            const __m128i b = _mm_cmpeq_epi16(_mm_loadu_si128((const __m128i*)(ids + i + 8)), key);
            const __m128i c = _mm_cmpeq_epi16(_mm_loadu_si128((const __m128i*)(ids + i + 16)), key);
            const __m128i d = _mm_cmpeq_epi16(_mm_loadu_si128((const __m128i*)(ids + i + 24)), key);
            if (_mm_movemask_epi8(_mm_or_si128(_mm_or_si128(a, b), _mm_or_si128(c, d)))) return true;
        }
        for (; i + 8 <= n; i += 8) {
            if (_mm_movemask_epi8(_mm_cmpeq_epi16(_mm_loadu_si128((const __m128i*)(ids + i)), key))) return true;
        }
    }
    for (; i < n; ++i) {
        if (ids[i] == id) return true;
    }
    return false;
}

// Any days[i] > -1 (a timed flag) among days[0..n)?
bool AnyTimed(const int32_t* days, int n) {
    int i = 0;
    const __m128i minus1 = _mm_set1_epi32(-1);
    for (; i + 16 <= n; i += 16) {
        const __m128i a = _mm_cmpgt_epi32(_mm_loadu_si128((const __m128i*)(days + i)), minus1);
        const __m128i b = _mm_cmpgt_epi32(_mm_loadu_si128((const __m128i*)(days + i + 4)), minus1);
        const __m128i c = _mm_cmpgt_epi32(_mm_loadu_si128((const __m128i*)(days + i + 8)), minus1);
        const __m128i d = _mm_cmpgt_epi32(_mm_loadu_si128((const __m128i*)(days + i + 12)), minus1);
        if (_mm_movemask_epi8(_mm_or_si128(_mm_or_si128(a, b), _mm_or_si128(c, d)))) return true;
    }
    for (; i < n; ++i) {
        if (days[i] > -1) return true;
    }
    return false;
}

// Reads the static flag's container the way the original does: 0 = answered in *found,
// 1 = dynamic flag, 2 = unreadable (both left to the original).
int StaticFlagLookup(const void* trigger, void* scope, bool* found) {
    const auto* t = (const unsigned char*)trigger;
    __try {
        if (*(const uint64_t*)(t + sdk::rt::CHasFlagTrigger_dynamic_size) != 0) return 1;
        const uint16_t id = *(const uint16_t*)(t + sdk::rt::CHasFlagTrigger_flag);
        const auto get_flags = *(const FnGetFlags*)(*(const uintptr_t*)t + sdk::rt::CHasFlagTrigger_vt_GetFlags);
        const auto* flags = (const unsigned char*)get_flags(trigger, scope);
        if (!flags) return 2;
        if (id>=wide_flags::spill && name_ids::wide::flagsIssued.load(std::memory_order_acquire)) {
            *found=name_ids::wide::CheckWideStatic(trigger,flags,id);
            return 0;
        }
        const uint16_t* ids = *(const uint16_t* const*)(flags + sdk::rt::CPdxIntegerFlags_ids);
        const int n = *(const int32_t*)(flags + sdk::rt::CPdxIntegerFlags_count);
        *found = n > 0 && ContainsU16(ids, n, id);
        if(name_ids::wide::verifyFlags)name_ids::wide::CheckStatic(flags,id,*found);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 2;
    }
}

inline bool OriginalHas(const void* trigger,void* scope) {
    if(name_ids::wide::flagsIssued.load(std::memory_order_acquire))
        return name_ids::wide::CheckFlag(g_orig_has_flag,trigger,scope);
    return g_orig_has_flag(trigger,scope);
}
bool HasFlagDetour(const void* trigger, void* scope) {
    const int mode = g_flag_mode.load(std::memory_order_relaxed);
    if (mode == 0) return OriginalHas(trigger, scope);
    LocalCounts& counts = t_flag_counts;
    bool found = false;
    const int r = StaticFlagLookup(trigger, scope, &found);
    if (r != 0) {
        ++(r == 1 ? counts.misses : counts.bypass);
        counts.Tick(g_flag_stats);
        return OriginalHas(trigger, scope);
    }
    ++counts.hits;
    counts.Tick(g_flag_stats);
    if (mode == 2) {
        const bool original = OriginalHas(trigger, scope);
        if (original != found) g_flag_mismatch.fetch_add(1, std::memory_order_relaxed);
        return original;
    }
    return found;
}

// The original only touches entries with days > -1 (decrements them, removes those reaching 0);
// with none it changes nothing.
void UpdateFlagsDetour(void* flags) {
    // Overflow rows use the original days column too. No secondary
    // expiry loop or shadow owner can survive a native swap-and-pop.
    if (!g_expiry_skip.load(std::memory_order_relaxed)) return g_orig_update_flags(flags);
    LocalCounts& counts = t_expiry_counts;
    bool timed = true;
    __try {
        const auto* f = (const unsigned char*)flags;
        const int n = *(const int32_t*)(f + sdk::rt::CPdxIntegerFlags_count);
        const int32_t* days = *(const int32_t* const*)(f + sdk::rt::CPdxIntegerFlags_days);
        timed = n > 0 && AnyTimed(days, n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        timed = true;
    }
    if (!timed) {
        ++counts.hits;
        counts.Tick(g_expiry_stats);
        return;
    }
    ++counts.misses;
    counts.Tick(g_expiry_stats);
    g_orig_update_flags(flags);
}

// ---- modifier graph flush: serial fast path for small flushes ----------------------------------

// CModifierNodeManager::Update (the flush after every effect block, list effect, command and phase)
// runs a ~100-task parallel graph job over the dirty modifier nodes even when one node is dirty; the
// main thread mostly spin-waits for it. When the dirty set is small and fully known, this rebuilds
// those nodes directly on the main thread with CModifierNodeBase::Update (the engine's on-demand
// rebuild, which updates dirty parents first), under the same manager state as the engine's flush
// (busy set, has-invalid cleared, masked-invalidate cleared, RNG forbidden, random-log config |= 2).
// The game is deterministic across thread counts and schedules, so node contents cannot depend on
// the rebuild order; a serial order is one valid schedule.
//
// Knowing the dirty set: every invalidation ends in AddInvalid (inlined Invalidate tail, the only
// writer of has-invalid). Main-thread calls are recorded in a buffer. Worker-thread calls cannot be
// ordered against the flush cheaply, so any since the last full flush forces the full path: workers
// bump g_winv_begin before and g_winv_end after the engine's insert, and the full flush remembers
// g_winv_end as the base only if no insert was in flight (begin == end) when it started.
constexpr int kInvCap = 256;
constexpr uint64_t kNoBase = ~0ull;
constexpr ptrdiff_t kSlotStride = sdk::rt::CModifierNodeManager_slot_size;
constexpr uint32_t kIndexMask = (uint32_t)sdk::rt::CModifierNodeManager_index_mask;  // a node id's slot index
std::atomic<int> g_flush_mode{ 0 };      // 0 = off, 1 = fast path, 2 = verify (engine rebuilds too, compared)
std::atomic<int> g_flush_max{ 32 };
uint32_t g_inv_ids[kInvCap];              // main thread only
int g_inv_n = 0;
bool g_inv_overflow = false;
std::atomic<uint64_t> g_winv_begin{ 0 }, g_winv_end{ 0 };
uint64_t g_flush_base = kNoBase;          // main thread only
std::atomic<uint64_t> g_flush_fast{ 0 }, g_flush_full{ 0 }, g_flush_nodes{ 0 }, g_flush_mismatch{ 0 };
std::atomic<uint64_t> g_flush_fast_cycles{ 0 }, g_flush_full_cycles{ 0 };
std::atomic<uint64_t> g_flush_why[4];     // full-path reasons: worker invalidations, too many, overflow, no base
std::atomic<uint64_t> g_flush_hist[7];    // fast-path sizes: 1, 2, 3-4, 5-8, 9-16, 17-32, 33+

void AddInvalidDetour(void* mgr, uint32_t node_id, uint32_t category) {
    if (nodes::Tracing()) nodes::OnAddInvalid(mgr, node_id, category, (uintptr_t)_ReturnAddress());
    if (g_flush_mode.load(std::memory_order_relaxed) == 0) {
        g_orig_add_invalid(mgr, node_id, category);
        nodes::AfterAddInvalid(mgr, node_id);
        return;
    }
    if (GetCurrentThreadId() != g_main_tid.load(std::memory_order_relaxed)) {
        g_winv_begin.fetch_add(1);
        g_orig_add_invalid(mgr, node_id, category);
        g_winv_end.fetch_add(1);
        nodes::AfterAddInvalid(mgr, node_id);
        return;
    }
    g_orig_add_invalid(mgr, node_id, category);
    nodes::AfterAddInvalid(mgr, node_id);
    if (g_inv_n < kInvCap) g_inv_ids[g_inv_n++] = node_id;
    else g_inv_overflow = true;
}

// Category order. The engine's flush rebuilds category by category in dependency order (a node's
// calc may read nodes of the categories it depends on); the serial path follows the same order.
// Each node points at its node type (+0): the category id at +8 and the categories it depends on
// as an int range [+0x10, +0x18). Read from live nodes once per manager and checked (sane ranges,
// ids < 64, no cycle); if the check fails the fast path stays off. The category id's offset is the SDK's. The
// dependency list is the std::vector<int> that follows it (its begin and end pointers): the engine only walks it in
// code the SDK has no anchor for, so these two follow from the category's offset and the check is their guard.
constexpr int kMaxCat = 64;
constexpr ptrdiff_t kTypeCategory = sdk::rt::CModifierNodeType_category;
constexpr ptrdiff_t kTypeDepsBegin = (kTypeCategory + (ptrdiff_t)sizeof(int32_t) + (ptrdiff_t)alignof(void*) - 1) & ~((ptrdiff_t)alignof(void*) - 1);
constexpr ptrdiff_t kTypeDepsEnd = kTypeDepsBegin + (ptrdiff_t)sizeof(void*);
int8_t g_cat_rank[kMaxCat];
const void* g_rank_mgr = nullptr;
bool g_rank_ok = false;
std::atomic<uint64_t> g_flush_mismatch_cat[kMaxCat];
std::atomic<uint64_t> g_flush_nodes_cat[kMaxCat];

int NodeCategory(const void* node) {
    const unsigned char* type = *(unsigned char* const*)node;
    return (int)*(const uint32_t*)(type + kTypeCategory);
}

// Reads each category's dependency list from the live nodes (SEH-guarded; plain arrays only).
bool ReadCategoryDeps(const unsigned char* mgr, int8_t (*deps)[kMaxCat], int* ndeps) {
    bool seen[kMaxCat] = {};
    __try {
        const uint32_t count = *(const uint32_t*)(mgr + sdk::rt::CModifierNodeManager_slot_count);
        const unsigned char* slots = *(unsigned char* const*)(mgr + sdk::rt::CModifierNodeManager_slots);
        const unsigned char* last_type = nullptr;
        for (uint32_t i = 0; i < count; ++i) {
            const unsigned char* node = *(unsigned char* const*)(slots + i * kSlotStride + sdk::rt::CModifierNodeManager_slot_node);
            if (!node) continue;
            const unsigned char* type = *(unsigned char* const*)node;
            if (type == last_type) continue;
            last_type = type;
            const uint32_t cat = *(const uint32_t*)(type + kTypeCategory);
            if (cat >= kMaxCat) return false;
            if (seen[cat]) continue;
            seen[cat] = true;
            const int32_t* b = *(const int32_t* const*)(type + kTypeDepsBegin);
            const int32_t* e = *(const int32_t* const*)(type + kTypeDepsEnd);
            if ((b == nullptr) != (e == nullptr) || e < b || e - b > kMaxCat) return false;
            for (const int32_t* d = b; d < e; ++d) {
                if (*d < 0 || *d >= kMaxCat) return false;
                deps[cat][ndeps[cat]++] = (int8_t)*d;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

bool BuildCategoryRanks(const unsigned char* mgr) {
    static int8_t deps[kMaxCat][kMaxCat];
    int ndeps[kMaxCat] = {};
    if (!ReadCategoryDeps(mgr, deps, ndeps)) return false;
    // rank = longest dependency chain; a cycle fails the check
    int8_t state[kMaxCat] = {};  // 0 new, 1 on stack, 2 done
    int8_t rank[kMaxCat] = {};
    for (int root = 0; root < kMaxCat; ++root) {
        if (state[root]) continue;
        std::vector<std::pair<int, int>> stack{ { root, 0 } };
        state[root] = 1;
        while (!stack.empty()) {
            auto& [c, k] = stack.back();
            if (k < ndeps[c]) {
                const int d = deps[c][k++];
                if (state[d] == 1) return false;
                if (state[d] == 0) {
                    state[d] = 1;
                    stack.push_back({ d, 0 });
                }
                continue;
            }
            int r = 0;
            for (int i = 0; i < ndeps[c]; ++i) r = r > rank[deps[c][i]] + 1 ? r : rank[deps[c][i]] + 1;
            rank[c] = (int8_t)r;
            state[c] = 2;
            stack.pop_back();
        }
    }
    memcpy(g_cat_rank, rank, sizeof(rank));
    return true;
}

void* NodeOf(const unsigned char* mgr, uint32_t id) {
    const uint32_t index = id & kIndexMask;
    if (index >= *(const uint32_t*)(mgr + sdk::rt::CModifierNodeManager_slot_count)) return nullptr;
    const unsigned char* slot = *(unsigned char* const*)(mgr + sdk::rt::CModifierNodeManager_slots) + index * kSlotStride;
    if (*(const uint32_t*)slot != id) return nullptr;
    return *(void* const*)(slot + sdk::rt::CModifierNodeManager_slot_node);
}

// Node content for the verify mode: entries (value, type) and parent records (mult, name,
// category). A parent record's clone pointer is left out: every rebuild clones anew.
uint64_t NodeHash(const unsigned char* node) {
    const unsigned char* m = node + sdk::rt::CModifierNode_modifier;
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 0x100000001b3ull; };
    const int n = *(const int32_t*)(m + sdk::rt::CModifier_entry_count);
    const unsigned char* e = *(unsigned char* const*)(m + sdk::rt::CModifier_entries);
    mix((uint64_t)n);
    for (int i = 0; i < n; ++i)
        mix(*(const uint64_t*)(e + i * sdk::rt::CModifier_entry_size)), mix(*(const uint32_t*)(e + i * sdk::rt::CModifier_entry_size + sdk::rt::CModifierEntry_type));
    const int pn = *(const int32_t*)(m + sdk::rt::CModifier_parent_count);
    const unsigned char* pr = *(unsigned char* const*)(m + sdk::rt::CModifier_parents);
    mix((uint64_t)pn);
    for (int i = 0; i < pn; ++i) {
        mix(*(const uint64_t*)(pr + i * sdk::rt::CModifier_parent_size + sdk::rt::CModifierParent_multiplier));
        mix(*(const uint64_t*)(pr + i * sdk::rt::CModifier_parent_size + sdk::rt::CModifierParent_name));
        mix(*(const uint32_t*)(pr + i * sdk::rt::CModifier_parent_size + sdk::rt::CModifierParent_category));
    }
    return h;
}

void FullFlush(void* mgr, int why) {
    if (why >= 0) g_flush_why[why].fetch_add(1, std::memory_order_relaxed);
    // everything recorded so far is in the engine's sets and drained by this flush
    g_inv_n = 0;
    g_inv_overflow = false;
    const uint64_t begin = g_winv_begin.load(), end = g_winv_end.load();
    g_flush_base = begin == end ? end : kNoBase;
    const uint64_t t0 = __rdtsc();
    g_orig_mgr_update(mgr);
    g_flush_full_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    g_flush_full.fetch_add(1, std::memory_order_relaxed);
}

std::atomic<void*> g_mgr_seen{ nullptr };  // the manager the engine's flush was last called on
void ManagerUpdateDetour(void* mgr);

}  // namespace

bool FlushModifierNodes(bool* had_invalid) {
    void* mgr = g_mgr_seen.load(std::memory_order_relaxed);
    if (!mgr) return false;
    *had_invalid = ((const unsigned char*)mgr)[sdk::rt::CModifierNodeManager_has_invalid] != 0;
    ManagerUpdateDetour(mgr);
    return true;
}

namespace {

void ManagerUpdateDetour(void* mgr) {
    g_mgr_seen.store(mgr, std::memory_order_relaxed);
    if (colony::HoldFlush()) return;  // inside a colony's monthly pass: the next flush after it rebuilds the dirty nodes once
    const int mode = g_flush_mode.load(std::memory_order_relaxed);
    if (mode == 0 || GetCurrentThreadId() != g_main_tid.load(std::memory_order_relaxed)) {
        if (nodes::Tracing()) return nodes::TracedFlush(mgr, g_orig_mgr_update);
        return g_orig_mgr_update(mgr);
    }
    auto* m = (unsigned char*)mgr;
    // batched, busy or nothing invalid: the engine returns without collecting; keep what we recorded
    if (m[sdk::rt::CModifierNodeManager_batch] || m[sdk::rt::CModifierNodeManager_busy] ||
        !m[sdk::rt::CModifierNodeManager_has_invalid]) {
        return g_orig_mgr_update(mgr);
    }
    if (g_flush_base == kNoBase) return FullFlush(mgr, 3);
    if (g_winv_begin.load() != g_flush_base) return FullFlush(mgr, 0);
    if (g_inv_overflow) return FullFlush(mgr, 2);
    if (g_rank_mgr != mgr) {
        g_rank_mgr = mgr;
        g_rank_ok = BuildCategoryRanks(m);
        if (g_rank_ok) state::Clear(state::Id::Flush);
        else state::Note(state::Id::Flush, state::Level::Locked, "category_order");
        Log("modifier flush: category order %s", g_rank_ok ? "built" : "FAILED the check; fast path off");
    }
    if (!g_rank_ok) return FullFlush(mgr, 3);
    const int n = g_inv_n;
    if (n == 0) return FullFlush(mgr, 3);  // has-invalid set but nothing recorded: an untracked source
    if (n > g_flush_max.load(std::memory_order_relaxed)) return FullFlush(mgr, 1);

    if (mode == 3) {
        // Control for the verify mode: the engine's flush builds the recorded nodes, then builds them
        // again after they are marked dirty once more. Mismatches here mean a node's rebuild is not
        // repeatable (its calc reads state that the rebuild itself changes), so verify-mode
        // mismatches of that category say nothing about the serial path.
        void* nodes[kInvCap];
        uint32_t node_ids[kInvCap];
        int k = 0;
        for (int i = 0; i < n; ++i) {
            void* node = NodeOf(m, g_inv_ids[i]);
            bool seen = false;
            for (int j = 0; j < k && !seen; ++j) seen = nodes[j] == node;
            if (node && !seen && (((unsigned char*)node)[sdk::rt::CModifierNode_dirty] & 1)) {
                node_ids[k] = g_inv_ids[i];
                nodes[k++] = node;
            }
        }
        FullFlush(mgr, -1);
        uint64_t hashes[kInvCap];
        for (int i = 0; i < k; ++i) hashes[i] = NodeHash((unsigned char*)nodes[i]);
        for (int i = 0; i < k; ++i) {
            // dirty again and back into the engine's invalid set, as Invalidate does (the first
            // flush drained the set; a dirty node missing from it is a state the engine never has)
            InterlockedExchange8((volatile char*)&((unsigned char*)nodes[i])[sdk::rt::CModifierNode_dirty], 1);
            g_orig_add_invalid(mgr, node_ids[i], (uint32_t)NodeCategory(nodes[i]));
        }
        FullFlush(mgr, -1);
        for (int i = 0; i < k; ++i) {
            const int cat = NodeCategory(nodes[i]);
            g_flush_nodes_cat[cat].fetch_add(1, std::memory_order_relaxed);
            if (NodeHash((unsigned char*)nodes[i]) != hashes[i]) {
                g_flush_mismatch.fetch_add(1);
                g_flush_mismatch_cat[cat].fetch_add(1, std::memory_order_relaxed);
            }
        }
        return;
    }

    const uint64_t t0 = __rdtsc();
    uint32_t ids[kInvCap];
    memcpy(ids, g_inv_ids, n * sizeof(uint32_t));
    g_inv_n = 0;
    InterlockedExchange8((volatile char*)&m[sdk::rt::CModifierNodeManager_busy], 1);
    InterlockedExchange8((volatile char*)&m[sdk::rt::CModifierNodeManager_has_invalid], 0);
    const unsigned char masked = m[sdk::rt::CModifierNodeManager_masked];
    m[sdk::rt::CModifierNodeManager_masked] = 0;
    auto* forbidden = (volatile unsigned char*)(g_base + sdk::glob::CRandom_Forbidden);
    const unsigned char forbidden_was = *forbidden;
    *forbidden = 1;
    unsigned char* rlog = ((FnRandomLogGet)(g_base + sdk::fn::CRandomLog_Get))();
    const int32_t rlog_was = *(int32_t*)(rlog + sdk::rt::CRandomLog_config);
    *(int32_t*)(rlog + sdk::rt::CRandomLog_config) = rlog_was | 2;

    // dirty recorded nodes, deduplicated, in category dependency order (insertion sort, n <= max)
    void* nodes[kInvCap];
    uint32_t node_ids[kInvCap];
    int ranks[kInvCap];
    int rebuilt = 0;
    for (int i = 0; i < n; ++i) {
        void* node = NodeOf(m, ids[i]);
        if (!node || !(((unsigned char*)node)[sdk::rt::CModifierNode_dirty] & 1)) continue;
        bool seen = false;
        for (int j = 0; j < rebuilt && !seen; ++j) seen = nodes[j] == node;
        if (seen) continue;
        const int r = g_cat_rank[NodeCategory(node)];
        int j = rebuilt++;
        for (; j > 0 && ranks[j - 1] > r; --j) nodes[j] = nodes[j - 1], ranks[j] = ranks[j - 1], node_ids[j] = node_ids[j - 1];
        nodes[j] = node;
        ranks[j] = r;
        node_ids[j] = ids[i];
    }
    for (int i = 0; i < rebuilt; ++i) ((FnNodeUpdate)(g_base + sdk::fn::CModifierNodeBase_Update))(nodes[i]);

    *(int32_t*)(rlog + sdk::rt::CRandomLog_config) = rlog_was;
    *forbidden = forbidden_was;
    m[sdk::rt::CModifierNodeManager_masked] = masked;
    InterlockedExchange8((volatile char*)&m[sdk::rt::CModifierNodeManager_busy], 0);
    g_flush_fast_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    g_flush_fast.fetch_add(1, std::memory_order_relaxed);
    g_flush_nodes.fetch_add(rebuilt, std::memory_order_relaxed);
    const int bucket = n <= 1 ? 0 : n <= 2 ? 1 : n <= 4 ? 2 : n <= 8 ? 3 : n <= 16 ? 4 : n <= 32 ? 5 : 6;
    g_flush_hist[bucket].fetch_add(1, std::memory_order_relaxed);

    if (mode == 2 && rebuilt) {
        // Verify: hash what the fast path built, mark the nodes dirty again (their ids are still in
        // the engine's per-thread sets) and let the engine's own flush rebuild them; compare.
        uint64_t hashes[kInvCap];
        for (int i = 0; i < rebuilt; ++i) hashes[i] = NodeHash((unsigned char*)nodes[i]);
        for (int i = 0; i < rebuilt; ++i) {
            // dirty again and back into the engine's invalid set, as Invalidate does (the first
            // flush drained the set; a dirty node missing from it is a state the engine never has)
            InterlockedExchange8((volatile char*)&((unsigned char*)nodes[i])[sdk::rt::CModifierNode_dirty], 1);
            g_orig_add_invalid(mgr, node_ids[i], (uint32_t)NodeCategory(nodes[i]));
        }
        FullFlush(mgr, -1);
        for (int i = 0; i < rebuilt; ++i) {
            const int cat = NodeCategory(nodes[i]);
            g_flush_nodes_cat[cat].fetch_add(1, std::memory_order_relaxed);
            if (NodeHash((unsigned char*)nodes[i]) != hashes[i]) {
                g_flush_mismatch.fetch_add(1);
                g_flush_mismatch_cat[cat].fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
}

// ---- ship parallel-for: the chunk size -------------------------------------------------------

// Each micro tick UpdateShipParallel runs a parallel-for over every ship of the game (the per-ship
// step, which does its work only for ships whose fleet is in combat): tasks = threads + 1, and each
// task takes chunks of max(1, ships / tasks / 3) ships from a shared index. The ships of a fleet,
// and fleets created together, sit next to each other in the array, so one chunk (about 180 ships
// on a late save) can hold a whole battle while the other threads idle and the main thread waits:
// 13 to 16 ms per tick in a 2,000-ship battle, against 5 to 6 ms with chunks of 1 to 32 ships. One
// ship per chunk costs a claim and a call per ship instead, 17,000 a tick on a late save, which
// more than doubles the tick's cost outside battles (0.9 ms against 0.4 to 0.6); 16 ships per
// chunk is as good as 1 in a battle and the cheapest outside one. The inlined
// `cmp edx, eax; cmovg eax, edx` (chunk = max(1, ships / tasks / 3)) is replaced by `mov eax, N`.
// Same results: the partition only decides which thread updates which ship; the phase runs with
// the RNG forbidden, ships are updated independently, and the engine already partitions by each
// machine's thread count while multiplayer stays in sync.
constexpr uint8_t kGrainClamp[5] = { 0x3B, 0xD0, 0x0F, 0x4F, 0xC2 };  // cmp edx, eax; cmovg eax, edx
uint8_t g_grain_now[5] = { 0x3B, 0xD0, 0x0F, 0x4F, 0xC2 };  // what the site holds
int g_grain_chunk = 0;                                       // 0 = the engine's clamp

// Replaces n bytes at addr (all inside one aligned 8-byte word) with one atomic 8-byte write,
// after checking they still hold `from`.
bool PatchCode(uintptr_t addr, const uint8_t* from, const uint8_t* to, size_t n) {
    const uintptr_t word = addr & ~(uintptr_t)7;
    const size_t off = addr - word;
    if (off + n > 8) return false;
    DWORD old;
    if (!VirtualProtect((void*)word, 8, PAGE_EXECUTE_READWRITE, &old)) return false;
    volatile LONG64* p = (volatile LONG64*)word;
    const LONG64 cur = *p;
    uint8_t b[8];
    memcpy(b, (const void*)&cur, 8);
    bool ok = memcmp(b + off, from, n) == 0;
    if (ok) {
        memcpy(b + off, to, n);
        LONG64 next;
        memcpy(&next, b, 8);
        ok = InterlockedCompareExchange64(p, next, cur) == cur;
    }
    DWORD ignored;
    VirtualProtect((void*)word, 8, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), (void*)word, 8);
    return ok;
}

}  // namespace

void SetShipChunk(int chunk) {
    if (chunk < 0) chunk = 0;
    if (!g_base || chunk == g_grain_chunk) return;
    const uintptr_t site = g_base + sdk::glob::UpdateShipParallel_GrainClamp;
    uint8_t to[5] = { 0xB8, 0, 0, 0, 0 };  // mov eax, chunk
    if (chunk == 0) memcpy(to, kGrainClamp, 5);
    else memcpy(to + 1, &chunk, 4);
    if (PatchCode(site, g_grain_now, to, 5)) {
        memcpy(g_grain_now, to, 5);
        state::Clear(state::Id::Chunk);
        g_grain_chunk = chunk;
        if (chunk) Log("ship parallel-for: %d ship%s per chunk", chunk, chunk == 1 ? "" : "s");
        else Log("ship parallel-for: the engine's chunk size");
    } else {
        state::Note(state::Id::Chunk, state::Level::Locked, "patch_failed");
        Log("ship parallel-for chunk size: bytes at 0x%llX did not match, left alone", (unsigned long long)site);
    }
}

namespace {

// ---- fleet daily update: two steps whose results nothing uses --------------------------------

// CFleet::DailyUpdateSerial (main thread, every fleet, every day) (1) calls a function that fills a
// stack array with the fleet's ship pointers and returns, the array read by nobody (the Linux build
// has no such step: its compiler dropped it), and (2) when the fleet's origin is valid asks for the
// fleet's leader (CFleet::GetLeader walks the ships, and for a fleet without one also their armies,
// with a temporary array from the heap) and calls a getter on it whose result is dropped. With the
// option on the function of (1) returns at its first byte (it has this one caller) and the `je`
// over (2) is a `jmp`. Both only read game state, so nothing changes.
bool g_dead_array_patched = false, g_dead_leader_patched = false;
uint8_t g_dead_array_byte = 0;

void SetFleetDailyDeadCode(bool on) {
    if (!g_base) return;
    const uint8_t je = 0x74, jmp = 0xEB, ret = 0xC3;
    const uintptr_t entry = g_base + sdk::fn::CFleet_DeadShipArray;
    const uintptr_t branch = g_base + sdk::glob::CFleet_DailyUpdateSerial_LeaderBranch;
    if (on != g_dead_array_patched) {
        const uint8_t first = on ? *(const uint8_t*)entry : ret;
        const uint8_t to = on ? ret : g_dead_array_byte;
        if (first != to && PatchCode(entry, &first, &to, 1)) {
            if (on) g_dead_array_byte = first;
            g_dead_array_patched = on;
            Log("fleet daily update: the unread ship array is %s", on ? "skipped" : "filled again");
        } else {
            state::Note(state::Id::Dead, state::Level::Partial, "ship_array");
            Log("fleet daily update: the ship array function at 0x%llX was left alone", (unsigned long long)entry);
        }
    }
    if (on != g_dead_leader_patched) {
        if (PatchCode(branch, on ? &je : &jmp, on ? &jmp : &je, 1)) {
            g_dead_leader_patched = on;
            Log("fleet daily update: the unused leader lookup is %s", on ? "skipped" : "made again");
        } else {
            state::Note(state::Id::Dead, state::Level::Partial, "leader_branch");
            Log("fleet daily update: the byte at 0x%llX did not match, left alone", (unsigned long long)branch);
        }
    }
}

// ---- scope resolution profile (scope_profile=1) -----------------------------------------------

// CEventTarget::GetScope resolves every scope switch (owner, from, prev, event_target:x, ...): it
// copy-constructs the result from the input scope, and the copy deep-copies the chain base's event
// target container (local event targets + local_ variables) when there is one. Counted per game day,
// split into event_target resolutions vs other switches, chain base with / without a container,
// main thread vs others (outermost call timed, nested segments included). CEventScope::Copy is
// counted separately: deep copies (source has a container) vs plain ones.
std::atomic<bool> g_scope_profile{ false };
// [event_target][has container][main]
std::atomic<uint64_t> g_gs_calls[2][2][2], g_gs_cycles[2][2][2];
std::atomic<uint64_t> g_copy_calls[2][2], g_copy_cycles[2][2];  // [deep][main]
std::atomic<uint64_t> g_dyn_calls[2], g_dyn_cycles[2], g_dyn_miss[2];  // [main]; miss = name not in the table
thread_local int t_gs_depth = 0;

struct LocalScopeProf {
    uint64_t gs_calls[2][2][2] = {}, gs_cycles[2][2][2] = {}, copy_calls[2][2] = {}, copy_cycles[2][2] = {};
    uint32_t pending = 0;
    void Tick() {
        if (++pending < 4096) return;
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b) {
                for (int c = 0; c < 2; ++c) {
                    g_gs_calls[a][b][c].fetch_add(gs_calls[a][b][c], std::memory_order_relaxed);
                    g_gs_cycles[a][b][c].fetch_add(gs_cycles[a][b][c], std::memory_order_relaxed);
                    gs_calls[a][b][c] = gs_cycles[a][b][c] = 0;
                }
                g_copy_calls[a][b].fetch_add(copy_calls[a][b], std::memory_order_relaxed);
                g_copy_cycles[a][b].fetch_add(copy_cycles[a][b], std::memory_order_relaxed);
                copy_calls[a][b] = copy_cycles[a][b] = 0;
            }
        pending = 0;
    }
};
thread_local LocalScopeProf t_scope_prof;

// Does the chain base of `scope` (follow `from` until it points at itself) hold a container?
bool ChainBaseHasContainer(const unsigned char* scope) {
    __try {
        for (int i = 0; i < 64 && scope; ++i) {
            const unsigned char* from = *(unsigned char* const*)(scope + sdk::rt::CEventScope_from);
            if (!from || from == scope) return *(void* const*)(scope + sdk::rt::CEventScope_event_targets) != nullptr;
            scope = from;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

void* GetScopeDetour(const void* target, void* out_scope, const void* in_scope, const char* location) {
    // GetScope is extremely hot. Disabled profiling must not touch TLS depth.
    if (!g_scope_profile.load(std::memory_order_relaxed))
        return g_orig_get_scope(target, out_scope, in_scope, location);
    if (t_gs_depth++ != 0) {
        void* r = g_orig_get_scope(target, out_scope, in_scope, location);
        --t_gs_depth;
        return r;
    }
    int et = 0;
    __try {
        et = ((const unsigned char*)target)[sdk::rt::CEventTarget_is_event_target] ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    const int container = ChainBaseHasContainer((const unsigned char*)in_scope) ? 1 : 0;
    const int main = GetCurrentThreadId() == g_main_tid.load(std::memory_order_relaxed) ? 1 : 0;
    const uint64_t t0 = __rdtsc();
    void* r = g_orig_get_scope(target, out_scope, in_scope, location);
    LocalScopeProf& lp = t_scope_prof;
    ++lp.gs_calls[et][container][main];
    lp.gs_cycles[et][container][main] += __rdtsc() - t0;
    lp.Tick();
    --t_gs_depth;
    return r;
}

uint16_t* GetDynamicFlagDetour(uint16_t* out, void* scope, const void* target, const void* base, const void* where,
                               bool log) {
    if (name_ids::wide::Active())
        return name_ids::wide::DynamicGet(g_orig_dyn_flag, (uintptr_t)_ReturnAddress(), out, scope, target, base, where, log);
    if (!g_scope_profile.load(std::memory_order_relaxed)) return g_orig_dyn_flag(out, scope, target, base, where, log);
    const int main = GetCurrentThreadId() == g_main_tid.load(std::memory_order_relaxed) ? 1 : 0;
    const uint64_t t0 = __rdtsc();
    uint16_t* r = g_orig_dyn_flag(out, scope, target, base, where, log);
    g_dyn_cycles[main].fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    g_dyn_calls[main].fetch_add(1, std::memory_order_relaxed);
    if (r && *r == 0xFFFF) g_dyn_miss[main].fetch_add(1, std::memory_order_relaxed);
    return r;
}

void ScopeCopyDetour(void* dst, const void* src) {
    if (!g_scope_profile.load(std::memory_order_relaxed)) return g_orig_scope_copy(dst, src);
    int deep = 0;
    __try {
        deep = *(void* const*)((const unsigned char*)src + sdk::rt::CEventScope_event_targets) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    const int main = GetCurrentThreadId() == g_main_tid.load(std::memory_order_relaxed) ? 1 : 0;
    const uint64_t t0 = __rdtsc();
    g_orig_scope_copy(dst, src);
    LocalScopeProf& lp = t_scope_prof;
    ++lp.copy_calls[deep][main];
    lp.copy_cycles[deep][main] += __rdtsc() - t0;
    lp.Tick();
}

std::string ScopeStats() {
    if (!g_scope_profile.load()) return "scope_profile=0";
    const double days = (double)(ReadGameDay() - g_scope_day0);
    if (days <= 0) return "scope_profile=1 (no day yet)";
    const double k = g_ms_per_cycle / days;
    std::string out = "scope_profile=1 per day over " + std::to_string((int)days) + " days:";
    static const char* kind[2] = { "switch", "event_target" };
    static const char* base[2] = { "", "+container" };
    char buf[160];
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b) {
            snprintf(buf, sizeof(buf), " %s%s main %.0f calls %.2f ms / other %.0f calls %.2f ms;", kind[a], base[b],
                     g_gs_calls[a][b][1].load() / days, g_gs_cycles[a][b][1].load() * k,
                     g_gs_calls[a][b][0].load() / days, g_gs_cycles[a][b][0].load() * k);
            out += buf;
        }
    snprintf(buf, sizeof(buf), " dynamic name@target main %.0f calls (%.0f unknown) %.2f ms / other %.0f calls (%.0f unknown) %.2f ms;",
             g_dyn_calls[1].load() / days, g_dyn_miss[1].load() / days, g_dyn_cycles[1].load() * k,
             g_dyn_calls[0].load() / days, g_dyn_miss[0].load() / days, g_dyn_cycles[0].load() * k);
    out += buf;
    static const char* copy[2] = { "copy", "deep copy" };
    for (int a = 0; a < 2; ++a) {
        snprintf(buf, sizeof(buf), " %s main %.0f calls %.2f ms / other %.0f calls %.2f ms;", copy[a],
                 g_copy_calls[a][1].load() / days, g_copy_cycles[a][1].load() * k, g_copy_calls[a][0].load() / days,
                 g_copy_cycles[a][0].load() * k);
        out += buf;
    }
    return out;
}

bool Hook(uintptr_t target, void* detour, void** original, const char* name) {
    if (MH_CreateHook((LPVOID)target, detour, original) != MH_OK || perf::EnableHook((LPVOID)target) != MH_OK) {
        Log("could not hook %s at 0x%llX", name, (unsigned long long)target);
        return false;
    }
    Log("hooked %s at 0x%llX", name, (unsigned long long)target);
    return true;
}

bool ExeMatchesSdk(uintptr_t base) {
    auto dos = (PIMAGE_DOS_HEADER)base;
    auto nt = (PIMAGE_NT_HEADERS)(base + dos->e_lfanew);
    const uint32_t stamp = nt->FileHeader.TimeDateStamp;
    if (stamp != sdk::kExeTimestamp) {
        Log("exe TimeDateStamp 0x%08X does not match the SDK (0x%08X); not installing. "
            "Rebuild after running tools/sdk_dumper/dump.py.", stamp, sdk::kExeTimestamp);
        return false;
    }
    return true;
}

} // namespace

void PrepareDecision(int level) { prepareDecision = level == 1 || level == 2; }
void PrepareSensorStorm(int mode) { sensorPrepared = mode == 1 || mode == 2; }

bool Install(uintptr_t base) {
    if (!ExeMatchesSdk(base)) return false;
    g_base = base;
    CreateShared();
    g_ms_per_cycle = CalibrateMsPerCycle();
    g_rule_sets = RuleSetsForL2();
    const MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        Log("MH_Initialize failed (%d)", (int)st);
        return false;
    }
    // first: when the launcher loads the plugin the game is still starting, and these act on the start
    startup::Install(base);
    instances::InstallEarly(base);   // before the game makes its shaders, and before anybody changes the functions it checks
    // the rest is queued and enabled at the end with one thread suspension (perf_hooks.hpp)
    t_hook_batch = true;
    t_hook_queued = 0;
    galaxy::pins::Install(base);
    if (sensorPrepared) sensorInstalled = sensor_storm::Install(base);
    bool ok = Hook(base + sdk::fn::CGameState_HandleTurnTick, (void*)&HandleTurnTickDetour,
                   (void**)&g_orig_turn_tick, "CGameState::HandleTurnTick");
    ok = Hook(base + sdk::fn::CCountry_CalcOurOpinionOfOther, (void*)&CalcOpinionDetour,
              (void**)&g_orig_opinion, "CCountry::CalcOurOpinionOfOther") && ok;
    ok = Hook(base + sdk::fn::CScriptedRule_Evaluate, (void*)&RuleEvaluateDetour,
              (void**)&g_orig_rule, "CScriptedRule::Evaluate") && ok;
    ok = Hook(base + sdk::fn::CFleetManagerView_Update, (void*)&FleetManagerUpdateDetour,
              (void**)&g_orig_fm_update, "CFleetManagerView::Update") && ok;
    ok = Hook(base + sdk::fn::CFleet_CalcMilitaryPower, (void*)&FleetPowerDetour,
              (void**)&g_orig_fleet_power, "CFleet::CalcMilitaryPower") && ok;
    ok = Hook(base + sdk::fn::CFleetManagerTemplateGridController_Update, (void*)&TemplateGridUpdateDetour,
              (void**)&g_orig_grid_update, "CFleetManagerTemplateGridController::Update") && ok;
    ok = Hook(base + sdk::fn::CHasFlagTrigger_ActualEvaluate, (void*)&HasFlagDetour, (void**)&g_orig_has_flag,
              "CHasFlagTrigger::ActualEvaluate") && ok;
    ok = Hook(base + sdk::fn::CPdxIntegerFlags_UpdateFlags, (void*)&UpdateFlagsDetour, (void**)&g_orig_update_flags,
              "CPdxIntegerFlags::UpdateFlags") && ok;
    ok = Hook(base + sdk::fn::CModifierNodeManager_AddInvalid, (void*)&AddInvalidDetour, (void**)&g_orig_add_invalid,
              "CModifierNodeManager::AddInvalid") && ok;
    ok = Hook(base + sdk::fn::CModifierNodeManager_Update, (void*)&ManagerUpdateDetour, (void**)&g_orig_mgr_update,
              "CModifierNodeManager::Update") && ok;
    ok = Hook(base + sdk::fn::CEventTarget_GetScope, (void*)&GetScopeDetour, (void**)&g_orig_get_scope,
              "CEventTarget::GetScope") && ok;
    ok = Hook(base + sdk::fn::CEventScope_Copy, (void*)&ScopeCopyDetour, (void**)&g_orig_scope_copy,
              "CEventScope::Copy") && ok;
    ok = Hook(base + sdk::fn::GetDynamicFlag, (void*)&GetDynamicFlagDetour, (void**)&g_orig_dyn_flag, "GetDynamicFlag") && ok;
    g_scope_targets[0] = sdk::fn::CEventTarget_GetScope;
    g_scope_targets[1] = sdk::fn::CEventScope_Copy;
    g_scope_targets[2] = name_ids::wide::Requested() ? 0 : sdk::fn::GetDynamicFlag;
    for (auto rva : g_scope_targets) if (rva) MH_QueueDisableHook((void*)(base + rva));
    g_installed = ok;
    if (ok) {  // not essential: without them only these optimizations are missing
        g_fv_hooked = Hook(base + sdk::fn::CFleetViewEntry_OnUpdate, (void*)&FleetViewEntryUpdateDetour, (void**)&g_orig_fv_update,
                           "CFleetViewEntry::OnUpdate");
        state::Check(state::Id::Tooltip, tooltip::Install(base), "hook_or_layout");
        gui::Install(base);
        scene::InstallImGui(base);
        design::Install(base);
        state::Check(state::Id::Alloc, alloc::Install(base), "hook_or_layout");
        state::Check(state::Id::Combat, combat::Install(base), "hook_or_layout");
        state::Check(state::Id::Colony, colony::Install(base), "hook_or_layout");
        const bool nodesReady = nodes::Install(base);
        state::Check(state::Id::NodeInstall, nodesReady, "hook_or_layout");
        state::Check(state::Id::NodeTrace, nodesReady, "node_hooks");
        state::Check(state::Id::PopJobs, jobs::Install(base), "hook_or_layout");
        state::Check(state::Id::AiInstall, ai::Install(base), "hook_or_layout");
        state::Check(state::Id::Weight, weight::Install(base), "hook_or_layout");
        state::Check(state::Id::Trigger, trigger::Install(base), "hook_or_layout");
        state::Check(state::Id::Ships, ships::Install(base), "hook_or_layout");
        state::Check(state::Id::Format, save::Install(base), "hook_or_layout");
        state::Check(state::Id::Writer, writer::Install(base), "hook_or_layout");
        state::Check(state::Id::Tick, render::Install(base), "hook_or_layout");
        walks::Install(base);
        view::Install(base);
        flock::Install(base);
        exhaust::Install(base);
        turrets::Install(base);   // before anybody changes the functions it checks
        trails::Install(base);
        crafts::Install(base);
        particles::Install(base);
        frame_wait::Install(base);
        gateway::Install(base);
        autodesign::Install(base);
        if (prepareDecision) decision_prefix::Install(base);
        state::Check(state::Id::DecisionPrefix, decision_prefix::installed,
                     prepareDecision ? "hook_or_layout" : "not_prepared");
        micro::Install(base);
        species_scratch_fill::Install(base);
        modifier_scan_simd::Install(base);
        utility_slot_prefix::Install(base);
        aura_fleet_chunk::Install(base);
        state::Check(state::Id::UiProbe,ui::Install(base));
        state::Check(state::Id::UiPower, g_fv_hooked, "entry_hook", state::Level::Partial);
        phase::Install(base);
        state::Check(state::Id::Latest, design::CacheInstalled(), "hook_or_command_context");
        state::Check(state::Id::Once, design::OnceInstalled());
        state::Check(state::Id::Storm, sensorInstalled, sensorPrepared ? "hook_or_layout" : "not_prepared");
        state::Check(state::Id::Render, render::RateInstalled(), "rate_check");
        state::Check(state::Id::SceneRate, render::RateInstalled(), "rate_check", state::Level::Partial);
        ship_override_span::Install(base);
        opinion78::Install(base);
        sim_prefetch::Install(base);  // after all checks of the original loop bodies
    }
    if (ok) { name_ids::Install(base); name_ids::wide::Install(base); }
    t_hook_batch = false;
    const uint64_t t0 = GetTickCount64();
    const MH_STATUS applied = MH_ApplyQueued();
    name_ids::Commit(applied == MH_OK);
    name_ids::wide::Commit(applied == MH_OK);
    if (applied != MH_OK) {
        Log("could not enable the %d queued hooks (MinHook status %d); the plugin stays idle", t_hook_queued, (int)applied);
        return false;
    }
    Log("%d hooks enabled in one pass (%llu ms)", t_hook_queued, (unsigned long long)(GetTickCount64() - t0));
    return ok;
}

void Uninstall() {
    SetShipChunk(0);
    SetFleetDailyDeadCode(false);
    if (!g_installed) return;
    g_opinion_on = false;
    g_rule_on = false;
    combat::Want(false);  // restored by the tick detour at the start of the next tick
    for (int i = 0; i < 300 && combat::Patched(); ++i) Sleep(10);
    gateway::Drain();
    view::Drain();
    flock::Drain();
    turrets::Drain();
    trails::Drain();
    instances::Drain();
    MH_DisableHook(MH_ALL_HOOKS);
    // A thread can still be inside a detour (or its trampoline) that it entered before the disable.
    // The tick detour lasts a whole tick: wait until it has left and two more ticks completed (or
    // 2 s pass while paused). The opinion/rule detours last micro- to milliseconds; the margin covers
    // them, since they run on the main thread inside a tick or on workers the tick joins.
    const uint64_t done = g_ticks_done.load();
    for (int i = 0; i < 200 && (g_in_tick.load() != 0 || g_ticks_done.load() < done + 2); ++i) Sleep(10);
    for (int i = 0; i < 1000 && g_in_tick.load() != 0; ++i) Sleep(10);
    Sleep(500);
    species_scratch_fill::Shutdown();
    modifier_scan_simd::Shutdown();
    utility_slot_prefix::Shutdown();
    aura_fleet_chunk::Shutdown();
    opinion78::Finish();
    ship_override_span::Report();
    frame_wait::Shutdown();
    flock::Shutdown();
    trails::Shutdown();
    exhaust::Shutdown();
    instances::Shutdown();
    StopThreads();
    gateway::Shutdown();
    combat::ForceRestore();  // paused game: no tick came; the workers are idle
    startup::Uninstall();
    alloc::Shutdown();  // the cached blocks go back to the heap while the original free is still reachable
    MH_Uninitialize();
    {
        std::lock_guard<std::mutex> lock(g_tables_mutex);
        for (void* t : g_tables) free(t);
        g_tables.clear();
    }
    g_installed = false;
    DestroyShared();
}

uint64_t Generation() { return g_gen.load(std::memory_order_relaxed); }
bool OnTickThread() { return GetCurrentThreadId() == g_main_tid.load(std::memory_order_relaxed); }

bool autodesign::MarketAllowed() {
    return g_in_tick.load(std::memory_order_relaxed) && !g_rule_on.load(std::memory_order_relaxed) &&
           !g_rule_profile.load(std::memory_order_relaxed) && !g_profile.load(std::memory_order_relaxed);
}

void Apply(const Settings& s) {
    if (!g_base) return;
    if (s.frame_smoothing >= 0) {
        *(volatile uint8_t*)(g_base + sdk::glob::g_bFrameSmoothing) = s.frame_smoothing ? 1 : 0;
    }
    if (!g_installed) return;
    if (s.profile && !g_profile.load()) {
        g_opinion_prof.Reset();
        g_rule_prof.Reset();
        g_tick_cycles = 0;
        g_profile_day0 = ReadGameDay();
    }
    g_profile = s.profile;
    if (g_opinion_on.exchange(s.opinion_cache) != s.opinion_cache) g_gen.fetch_add(1);
    if (g_rule_mode.exchange(s.rule_cache) != s.rule_cache) g_gen.fetch_add(1);
    g_rule_on = s.rule_cache != 0;
    if (s.sensor_storm_once && !sensorInstalled) Log("sensor_storm_once unavailable; enable before launch and check signatures");
    sensor_storm::SetMode(sensorInstalled ? s.sensor_storm_once : 0);
    if (g_fm_on.exchange(s.fleet_manager_cache) != s.fleet_manager_cache) g_gen.fetch_add(1);
    if (g_fv_on.exchange(s.ui_power_cache) != s.ui_power_cache) g_gen.fetch_add(1);
    gui::SetUpgradeMode(s.fleet_upgrade_cache);
    gui::SetPathMode(s.cursor_path_cache);
    design::SetCacheMode(s.latest_design_cache);
    design::SetOnceMode(s.design_upkeep_once);
    startup::SetModes(s.startup_log_linear, s.startup_file_cache, s.startup_lookup_hash, s.startup_script_reader);
    g_reinforce_ms = s.fleet_manager_reinforce_ms;
    tooltip::SetMode(s.tooltip_cache);
    tooltip::SetMaxAgeMs(s.tooltip_cache_ms);
    if (s.rule_profile && !g_rule_profile.load()) {
        for (int p = 0; p < kRulePaths; ++p) {
            for (int i = 0; i < kRuleIndexSlots; ++i) g_rule_prof_calls[p][i] = 0, g_rule_prof_cycles[p][i] = 0;
        }
    }
    g_rule_profile = s.rule_profile;
    g_flag_mode = s.flag_simd;
    SetShipChunk(s.ship_parallel_chunk);
    sim_prefetch::Request(s);
    SetFleetDailyDeadCode(s.fleet_daily_dead_code);
    alloc::Configure(s.alloc_cache, s.alloc_cache_mb);
    combat::Want(s.combat_no_copy);
    colony::SetMode(s.colony_monthly_batch);
    colony::SetRebuildProfile(s.node_trace || s.phase_profile);
    jobs::SetEnabled(s.pop_jobs_single_pass);
    jobs::SetFactionMode(s.pop_faction_batch);
    colony::SetJobsMode(s.pop_jobs_node_batch);
    jobs::SetFlushMode(s.pop_jobs_flush_first);
    nodes::SetGateMode(s.modifier_cascade_gate);
    nodes::SetTrace(s.node_trace);
    ai::SetEnabled(s.ai_parallel_lpt);
    ai::SetNestedInline(s.ai_nested_inline);
    weight::SetEnabled(s.ai_weight_cache);
    weight::SetDesignMode(s.design_batch);
    ship_override_span::Apply(s.ship_override_span);
    opinion78::Apply(s.opinion_prefix);
    trigger::SetMode(s.trigger_eval, s.profile);
    g_pending_passes.store(passMode(s.species_scratch_fill) | (passMode(s.modifier_scan_simd) << 2) |
                           (passMode(s.utility_slot_prefix) << 4) | (passMode(s.aura_fleet_chunk) << 6),
                           std::memory_order_release);
    if (s.decision_prefix && !prepareDecision) Log("decision_prefix: enable before launch");
    decision_prefix::Apply(s.decision_prefix);
    gateway::ApplyProof(s.failed_path_proof);
    gateway::ApplyFleet(s.fleet_sources,s.bypass_access_once);
    gateway::ApplyStar(s.star_sources);
    gateway::ApplyMilitary(s.military_border_sources);
    gateway::Apply(s.gateway_index, s.gateway_profile, s.border_sources, s.gateway_prune);
    autodesign::Apply(s.design_static,s.design_profile,s.design_batch,s.design_available);
    autodesign::SetDefaults(s.design_defaults_parallel);
    autodesign::SetMarket(s.market_rule_once);
    ships::SetMode(s.ship_combat_only, s.ship_combat_only_max, s.ship_parallel_chunk, s.participant_empty_build == 2);
    micro::SetTargetWake(s.combat_target_wake);
    if (s.ship_combat_only == 2 || s.participant_empty_build == 2) {
        if (ships::BodyEnabled()) state::Clear(state::Id::ShipBody);
        else if (state::Read(state::Id::ShipBody).level == state::Level::Normal)
            state::Note(state::Id::ShipBody, state::Level::Locked, "verify_body_hook");
    }
    micro::Apply(s.carrier_full_fastpath, s.participant_empty_build, ships::BodyEnabled());
    save::SetEnabled(s.save_fast_format);
    writer::SetEnabled(s.save_fast_writer);
    render::SetRate(s.render_rate);
    galaxy::pins::Configure(s.galaxy_decouple ? s.galaxy_pin_batch : 0);
    galaxy::TrackIcons(g_base, s.scene_thread && s.scene_icon_smooth);
    galaxy::Configure(g_base, s.galaxy_decouple, s.galaxy_keyframe_hz, s.galaxy_profile);
    scene::Configure(g_base, s.scene_thread, s.scene_pause_idle, s.scene_keyframe_hz, s.scene_create_serial);
    walks::Apply(s.frame_tree_prefetch);
    view::Apply(s.system_exit_batch);
    trails::Apply(s.craft_trail_batch);
    crafts::Apply(s.craft_lookup);
    exhaust::Apply(s.craft_exhaust, (s.craft_display == 1 || s.craft_display == 2) && s.particle_batch);
    flock::Apply(s.craft_display, s.flock);
    turrets::Apply(s.turret_store, s.turret_store_from, s.scene_thread);
    instances::Apply(s.mesh_instances, turrets::UsesPass());
    particles::Apply(s.particle_batch, s.particle_scale_once, s.particle_prefetch);
    render::SetFps(s.tick_render_fps);
    ui::SetProbe(s.ui_probe);
    ui::SetCapAll(s.render_cap_between_ticks);
    phase::SetEnabled(s.phase_profile);
    frame_wait::Apply(s.phase_profile && s.frame_wait_profile, g_ms_per_cycle);
    state::Dependency(state::Id::SceneIdle, view::Waits(), "requires_view_hooks");
    if (s.phase_profile && s.frame_wait_profile && !frame_wait::enabled.load())
        state::Note(state::Id::FrameWait, state::Level::Locked, "entry_file_or_enable");
    else state::Clear(state::Id::FrameWait);
    phase::SetExtra(s.phase_extra.c_str());
    phase::SetCallers(s.phase_callers.c_str());
    if (s.scope_profile && !g_scope_profile.load()) {
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b) {
                for (int c = 0; c < 2; ++c) g_gs_calls[a][b][c] = 0, g_gs_cycles[a][b][c] = 0;
                g_copy_calls[a][b] = 0, g_copy_cycles[a][b] = 0;
            }
        for (int m = 0; m < 2; ++m) g_dyn_calls[m] = 0, g_dyn_cycles[m] = 0, g_dyn_miss[m] = 0;
        g_scope_day0 = ReadGameDay();
    }
    g_scope_wanted.store(s.scope_profile, std::memory_order_release);
    g_scope_profile = s.scope_profile;
    g_flush_max = s.modifier_flush_max > 0 ? (s.modifier_flush_max < kInvCap ? s.modifier_flush_max : kInvCap) : 32;
    if (g_flush_mode.exchange(s.modifier_flush) != s.modifier_flush) {
        g_flush_base = kNoBase;  // the recorded set is stale: the next flush takes the full path
    }
    g_expiry_skip = s.flag_expiry_skip;
    if (SharedStats* shared = g_shared) {
        shared->frame_smoothing = s.frame_smoothing;
        shared->flag_simd = s.flag_simd;
        shared->flag_expiry_skip = s.flag_expiry_skip;
        shared->fleet_parallel_grain1 = g_grain_chunk;
        shared->opinion_cache = s.opinion_cache;
        shared->rule_cache = s.rule_cache;
        shared->fleet_manager_cache = s.fleet_manager_cache;
        shared->fleet_manager_reinforce_ms = s.fleet_manager_reinforce_ms;
        shared->ui_power_cache = s.ui_power_cache;
        shared->fleet_upgrade_cache = gui::Installed() ? s.fleet_upgrade_cache : -1;
        shared->cursor_path_cache = gui::Installed() ? s.cursor_path_cache : -1;
        shared->latest_design_cache = design::CacheInstalled() ? s.latest_design_cache : -1;
        shared->design_upkeep_once = design::OnceInstalled() ? s.design_upkeep_once : -1;
        shared->fleet_view_hooked = g_fv_hooked ? 1 : 0;
        shared->tooltip_cache = tooltip::Installed() ? s.tooltip_cache : -1;
        shared->tooltip_cache_ms = s.tooltip_cache_ms;
        shared->render_rate = render::RateInstalled() ? s.render_rate : 0;
        shared->render_rate_hooked = render::RateInstalled();
        shared->tick_render_fps = render::Installed() ? s.tick_render_fps : 0;
        shared->render_cap_between_ticks = s.render_cap_between_ticks;
        MemoryBarrier();
        InterlockedIncrement64((volatile LONG64*)&shared->applied_seq);
    }
}

// ---- the settings in effect ------------------------------------------------------------------------
namespace {

std::mutex g_cfg_mutex;
Settings g_effective;
bool g_applied_once = false;  // the first settings are applied even when they equal the built-in defaults

} // namespace

bool SetUserSettings(const Settings& s) {
    std::lock_guard<std::mutex> lock(g_cfg_mutex);
    if (g_applied_once && s == g_effective) return false;
    g_applied_once = true;
    g_effective = s;
    Apply(s);
    Log("settings: frame_smoothing=%d opinion_cache=%d rule_cache=%d fleet_manager_cache=%d "
        "fleet_manager_reinforce_ms=%d flag_simd=%d flag_expiry_skip=%d ship_parallel_chunk=%d modifier_flush=%d "
        "profile=%d ui_power_cache=%d tooltip_cache=%d tooltip_cache_ms=%d fleet_upgrade_cache=%d cursor_path_cache=%d "
        "latest_design_cache=%d design_upkeep_once=%d startup_log_linear=%d startup_file_cache=%d startup_lookup_hash=%d "
        "startup_script_reader=%d render_rate=%d tick_render_fps=%d render_cap_between_ticks=%d scene_icon_smooth=%d",
        s.frame_smoothing, (int)s.opinion_cache, s.rule_cache, (int)s.fleet_manager_cache,
        s.fleet_manager_reinforce_ms, s.flag_simd, (int)s.flag_expiry_skip, s.ship_parallel_chunk,
        s.modifier_flush, (int)s.profile, (int)s.ui_power_cache, s.tooltip_cache, s.tooltip_cache_ms, s.fleet_upgrade_cache,
        s.cursor_path_cache, s.latest_design_cache, s.design_upkeep_once, s.startup_log_linear, s.startup_file_cache,
        s.startup_lookup_hash, s.startup_script_reader, s.render_rate, s.tick_render_fps, (int)s.render_cap_between_ticks, int(s.scene_icon_smooth));
    return true;
}

void Publish() {
    frame_wait::Publish();
    gateway::Publish();
    autodesign::Publish(g_ms_per_cycle);
    static int publishes = 0;
    if (g_rule_mode.load() == 2) {
        RuleAdaptiveStep();  // dumps the profile itself after each decision
    } else if (g_rule_profile.load() && ++publishes % 15 == 0) {
        DumpRuleProfile();  // every ~30 s
    }
    static int phase_writes = 0;
    if (phase::Enabled() && ++phase_writes % 5 == 0) phase::WriteJson();  // every ~10 s
    if (SharedStats* shared = g_shared) {
        shared->fleet_power_hits = g_fm_stats.hits.load();
        shared->fleet_power_misses = g_fm_stats.misses.load();
        shared->flag_static = g_flag_stats.hits.load();
        shared->flag_dynamic = g_flag_stats.misses.load();
        shared->flag_unreadable = g_flag_stats.bypass.load();
        shared->flag_mismatch = g_flag_mismatch.load();
        shared->expiry_skipped = g_expiry_stats.hits.load();
        shared->expiry_passed = g_expiry_stats.misses.load();
        const alloc::Counters ac = alloc::Read();
        shared->alloc_hits = ac.hits;
        shared->alloc_misses = ac.misses;
        shared->alloc_evictions = ac.evictions;
        shared->alloc_rejects = ac.rejects;
        shared->alloc_cached_bytes = ac.cached_bytes;
        shared->ui_power_hits = g_fv_stats.hits.load();
        shared->ui_power_misses = g_fv_stats.misses.load();
        const gui::Counters gc = gui::Read();
        shared->upgrade_kept = gc.upgrade_kept;
        shared->upgrade_asked = gc.upgrade_asked;
        shared->upgrade_mismatches = gc.upgrade_mismatches;
        shared->upgrade_ns = (uint64_t)((double)gc.upgrade_cycles * g_ms_per_cycle * 1e6);
        shared->path_kept = gc.path_kept;
        shared->path_asked = gc.path_asked;
        shared->path_mismatches = gc.path_mismatches;
        shared->path_ns = (uint64_t)((double)gc.path_cycles * g_ms_per_cycle * 1e6);
        const design::Counters dc = design::Read();
        shared->latest_kept = dc.latest_kept;
        shared->latest_asked = dc.latest_asked;
        shared->latest_mismatches = dc.latest_mismatches;
        shared->latest_ns = (uint64_t)((double)dc.latest_cycles * g_ms_per_cycle * 1e6);
        shared->design_value_kept = dc.value_kept;
        shared->design_value_asked = dc.value_asked;
        shared->design_value_mismatches = dc.value_mismatches;
        shared->design_value_ns = (uint64_t)((double)dc.value_cycles * g_ms_per_cycle * 1e6);
        shared->upkeep_once_kept = dc.once_kept;
        shared->upkeep_once_computed = dc.once_computed;
        shared->upkeep_once_mismatches = dc.once_mismatches;
        const tooltip::Counters tc = tooltip::Read();
        shared->tooltip_kept = tc.kept;
        shared->tooltip_built = tc.built;
        shared->tooltip_bypassed = tc.bypassed;
        shared->tooltip_mismatches = tc.mismatches;
        shared->tooltip_build_ns = (uint64_t)((double)tc.build_cycles * g_ms_per_cycle * 1e6);
        shared->fleet_view_ns = (uint64_t)((double)g_fv_cycles.load() * g_ms_per_cycle * 1e6);
    }
}

std::string FlushStats() {
    const uint64_t fast = g_flush_fast.load(), full = g_flush_full.load();
    char buf[400];
    snprintf(buf, sizeof(buf),
             "modifier_flush=%d fast=%llu full=%llu (why: workers=%llu size=%llu overflow=%llu nobase=%llu) nodes=%llu "
             "sizes[1,2,<=4,<=8,<=16,<=32,>32]=%llu,%llu,%llu,%llu,%llu,%llu,%llu avg_us fast=%.1f full=%.1f mismatches=%llu",
             g_flush_mode.load(), (unsigned long long)fast, (unsigned long long)full,
             (unsigned long long)g_flush_why[0].load(), (unsigned long long)g_flush_why[1].load(),
             (unsigned long long)g_flush_why[2].load(), (unsigned long long)g_flush_why[3].load(),
             (unsigned long long)g_flush_nodes.load(), (unsigned long long)g_flush_hist[0].load(),
             (unsigned long long)g_flush_hist[1].load(), (unsigned long long)g_flush_hist[2].load(),
             (unsigned long long)g_flush_hist[3].load(), (unsigned long long)g_flush_hist[4].load(),
             (unsigned long long)g_flush_hist[5].load(), (unsigned long long)g_flush_hist[6].load(),
             fast ? g_flush_fast_cycles.load() * g_ms_per_cycle * 1000 / fast : 0.0,
             full ? g_flush_full_cycles.load() * g_ms_per_cycle * 1000 / full : 0.0,
             (unsigned long long)g_flush_mismatch.load());
    std::string out = buf;
    if (g_flush_mismatch.load()) {
        out += " mismatch_by_category(cat:bad/checked)=";
        for (int c = 0; c < kMaxCat; ++c) {
            if (g_flush_mismatch_cat[c].load()) {
                out += std::to_string(c) + ":" + std::to_string(g_flush_mismatch_cat[c].load()) + "/" +
                       std::to_string(g_flush_nodes_cat[c].load()) + " ";
            }
        }
    }
    return out;
}

std::string AllocStats() {
    const alloc::Counters c = alloc::Read();
    char buf[200];
    snprintf(buf, sizeof(buf), "alloc_cache=%s hits=%llu misses=%llu evictions=%llu rejects=%llu untracked=%llu cached=%.1fMB tracked=%llu",
             !c.installed ? "unavailable" : (c.on ? "on" : "off"), (unsigned long long)c.hits, (unsigned long long)c.misses,
             (unsigned long long)c.evictions, (unsigned long long)c.rejects, (unsigned long long)c.untracked,
             c.cached_bytes / 1048576.0, (unsigned long long)c.tracked);
    return std::string(buf);
}

std::string StatsLine() {
    auto one = [](const char* name, const Stats& st, bool on) {
        const uint64_t h = st.hits, m = st.misses, b = st.bypass;
        char buf[160];
        snprintf(buf, sizeof(buf), "%s=%s hits=%llu misses=%llu bypass=%llu hit_rate=%.1f%%", name, on ? "on" : "off",
                 (unsigned long long)h, (unsigned long long)m, (unsigned long long)b, (h + m) ? 100.0 * h / (h + m) : 0.0);
        return std::string(buf);
    };
    const int smoothing = g_base ? *(volatile uint8_t*)(g_base + sdk::glob::g_bFrameSmoothing) : -1;
    std::string prof;
    if (g_profile.load()) {
        // Per game day since profiling started. Thread-local counts publish every 1024 calls, so
        // the last few calls of each thread are missing.
        const double days = (double)(ReadGameDay() - g_profile_day0);
        const double k = days > 0 ? g_ms_per_cycle / days : 0;
        auto part = [&](const char* name, const Prof& p) {
            char buf[200];
            snprintf(buf, sizeof(buf), " | %s main %.2f ms/day %.0f calls/day, other %.2f ms/day %.0f calls/day", name,
                     p.cycles[0] * k, days > 0 ? p.calls[0] / days : 0.0, p.cycles[1] * k,
                     days > 0 ? p.calls[1] / days : 0.0);
            return std::string(buf);
        };
        char head[96];
        snprintf(head, sizeof(head), " || profile days=%.0f tick %.2f ms/day", days, g_tick_cycles.load() * k);
        prof = head + part("opinion", g_opinion_prof) + part("rule", g_rule_prof);
    }
    return "frame_smoothing=" + std::to_string(smoothing) + " | " + scene::Stats() + " | " + view::Stats(g_ms_per_cycle) + " | " + trails::Stats(g_ms_per_cycle) + " | " + crafts::Stats(g_ms_per_cycle) + " | " + flock::Stats(g_ms_per_cycle) + " | " + exhaust::Stats(g_ms_per_cycle) + " | " + turrets::Stats(g_ms_per_cycle) + " | " + instances::Stats(g_ms_per_cycle) + " | " + walks::Stats(g_ms_per_cycle) + particles::Stats(g_ms_per_cycle) + " | " +
           one("opinion_cache", g_opinion_stats, g_opinion_on) +
           " | " + one("rule_cache", g_rule_stats, g_rule_on) +
           (g_rule_mode.load() == 2 ? " adaptive: " + std::to_string(g_rule_enabled_count.load()) + " rules cached, est. saving " +
                                          std::to_string((int)(g_rule_saving_ns_per_s.load() / 1e6)) + " ms/s CPU"
                                    : std::string()) + " | " +
           one("fleet_manager_cache", g_fm_stats, g_fm_on) + " | " +
           one("ui_power_cache", g_fv_stats, g_fv_on) + " | " + tooltip::Stats(g_ms_per_cycle) + " | " + gui::Stats(g_ms_per_cycle) + " | " +
           galaxy::pins::Stats() + " | " +
           design::Stats(g_ms_per_cycle) + " | " + startup::Stats() + " | " + gateway::Stats() + " | " + gateway::FleetStats() + " | " +
           gateway::StarStats() + " | " + gateway::MilitaryStats() + " | " + decision_prefix::Stats() + " | " + autodesign::Stats(g_ms_per_cycle) + " | " +
           micro::Stats(g_ms_per_cycle) + " | " +
           sim_prefetch::Stats() + " | " +
           species_scratch_fill::Stats(g_ms_per_cycle) + " | " +
           modifier_scan_simd::Stats(g_ms_per_cycle) + " | " +
           utility_slot_prefix::Stats(g_ms_per_cycle) + " | " +
           aura_fleet_chunk::Stats(g_ms_per_cycle) + " | " +
           one("reinforce_throttle(hits=skipped)", g_reinforce_stats, g_reinforce_ms.load() > 0) + " | " +
           one("flag_simd(hits=static misses=dynamic bypass=unreadable)", g_flag_stats, g_flag_mode.load() != 0) +
           " mismatches=" + std::to_string(g_flag_mismatch.load()) + " | " +
           one("flag_expiry_skip(hits=skipped)", g_expiry_stats, g_expiry_skip.load()) +
           " | tick_render_fps=" + (render::Installed() ? std::to_string(render::Dropped()) + " dropped / " + std::to_string(render::Passed()) + " drawn" : std::string("unavailable")) + render::NeedStats() + " | combat_no_copy=" + (combat::Patched() ? "on" : (combat::Installed() ? "off" : "unavailable")) + " | " + colony::Stats() + " | " + nodes::Stats() + " | " + jobs::Stats() + " | " + ai::Stats() + " | " + weight::Stats() + " | " + trigger::Stats(g_ms_per_cycle) + " | " + ships::Stats(g_ms_per_cycle) + " | " + save::Stats() + " | " + writer::Stats() + " | " + AllocStats() + " | " + phase::Summary() + " | " + FlushStats() + " | " + ScopeStats() +
           " | gen=" + std::to_string(g_gen.load()) + prof + (sensorInstalled ? " | " + sensor_storm::Stats() : std::string());
}

} // namespace perf
