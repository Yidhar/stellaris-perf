#include "perf_ships.hpp"
#include "perf_state.hpp"
#include "perf_micro.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace perf::ships {
namespace {

// UpdateShipParallel(ship array, combat participants map): the Windows build has both baked in as statics and only
// spills the arguments.
using UpdateFn = void (*)(void*, void*);
// CShipUpdateParallelFunc::operator()(closure {ship array object*, random array object*, map*}, {begin, end})
using FunctorFn = void (*)(void* closure, const int32_t* range);
using BodyFn = void (*)(void* ship, uint32_t rng, const void* participants);
using HasCombatFn = uint8_t (*)(const void* ship);
using RandomFn = void (*)(const char* file, uint32_t line, int32_t* out, uint32_t count);
using RandomLogGetFn = unsigned char* (*)();

// CPdxParallelForDescriptor's constructor and the two forms of the parallel-for over the per-chunk function.
using DescriptorFn = void* (*)(void* descriptor, int begin, int end, int job_type, int max_tasks, const void* scheduler_priority);
using RunFn = void (*)(void* descriptor, void* closure);
using RunRangeFn = void (*)(void* closure, int begin, int end, int job_type);

// Up to this many fighting ships run on the main thread; more go through the engine's parallel-for (a ship's step is
// 5 to 8 microseconds, a parallel region costs the main thread 100 to 150 to start and to wait for).
std::atomic<int> g_serial_max{ 16 };
// Above this many fighting ships the numbers come from one batch for every ship instead of one call each.
constexpr int kBatchFrom = 512;

uintptr_t g_base = 0;
UpdateFn g_orig = nullptr;
BodyFn g_orig_body = nullptr;
FunctorFn g_functor = nullptr;
HasCombatFn g_has_combat = nullptr;
RandomFn g_random = nullptr;
DescriptorFn g_descriptor = nullptr;
RunFn g_run = nullptr;
RunRangeFn g_run_range = nullptr;
bool g_installed = false, g_body_hook = false, g_body_enabled = false;
std::atomic<int> g_mode{ 0 };

std::atomic<uint64_t> g_ticks{ 0 }, g_taken{ 0 }, g_parallel{ 0 }, g_logging{ 0 }, g_fighting{ 0 }, g_fighting_max{ 0 }, g_ships{ 0 };
std::atomic<uint64_t> g_own_cycles{ 0 }, g_engine_cycles{ 0 }, g_engine_ticks{ 0 }, g_scan_cycles{ 0 }, g_run_cycles{ 0 };

// measurement (mode 4): each tick takes the next of these settings, timed apart
constexpr int kSweep[] = { 0, 1, 4, 8, 16, 32, 64, 128, -1 };  // ships per chunk, 0 = the engine's, -1 = the fighting ships alone
constexpr int kSweepCount = (int)(sizeof kSweep / sizeof kSweep[0]);
std::atomic<uint64_t> g_sweep_cycles[kSweepCount], g_sweep_ticks[kSweepCount];
int g_sweep_at = 0, g_setting_chunk = 0;
bool g_sweep_dirty = false;

// verify
struct Record {
    void* ship;
    uint32_t rng;
    uint32_t fights;
};
constexpr uint32_t kRecords = 1u << 20;
Record* g_records = nullptr;
std::atomic<uint32_t> g_record_count{ 0 };
std::atomic<bool> g_recording{ false };
std::atomic<uint64_t> g_verify_ticks{ 0 }, g_verify_ships{ 0 }, g_bad_number{ 0 }, g_bad_set{ 0 }, g_bad_counter{ 0 }, g_bad_calls{ 0 };

template <class T>
inline T& Global(uintptr_t rva) {
    return *(T*)(g_base + rva);
}

bool Logging() {
    if (Global<uint8_t>(sdk::glob::CRandom_LogEnabled) | Global<uint8_t>(sdk::glob::CRandom_HistoryEnabled)) return true;
    const unsigned char* log = ((RandomLogGetFn)(g_base + sdk::fn::CRandomLog_Get))();
    return (*(const int32_t*)(log + sdk::rt::CRandomLog_config) & 1) != 0;
}

inline void TimedEngine(void* a, void* b) {
    const uint64_t t0 = __rdtsc();
    g_orig(a, b);
    g_engine_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    g_engine_ticks.fetch_add(1, std::memory_order_relaxed);
}

// The indices of the ships whose fleet is in combat, in order. Ships of a fleet follow each other in the array and the
// test depends on the fleet alone, so it is asked once per run of a fleet.
int Scan(void* const* ships, int n, int* idx) {
    int m = 0;
    uint32_t last_fleet = 0;
    bool have = false, fights = false;
    for (int i = 0; i < n; ++i) {
        if (i + 8 < n) _mm_prefetch((const char*)ships[i + 8] + sdk::ent::CShip::fleet, _MM_HINT_T0);
        const void* ship = ships[i];
        const uint32_t fleet = *(const uint32_t*)((const char*)ship + sdk::ent::CShip::fleet);
        if (!have || fleet != last_fleet) {
            have = true;
            last_fleet = fleet;
            fights = g_has_combat(ship) != 0;
        }
        if (fights) idx[m++] = i;
    }
    return m;
}

void Verify(void* a, void* b) {
    const unsigned char* array = (const unsigned char*)(g_base + sdk::glob::CGameState_ShipArray);
    const int n = *(const int32_t*)(array + sdk::rt::CPdxArray_count);
    void* const* ships = *(void* const* const*)(array + sdk::rt::CPdxArray_data);
    if (n <= 0 || !g_records || Logging()) {
        g_orig(a, b);
        return;
    }
    static std::vector<int> idx;
    static std::vector<int32_t> numbers;
    static std::vector<uint8_t> fights, seen;
    idx.resize((size_t)n);
    numbers.resize((size_t)n);
    fights.assign((size_t)n, 0);
    seen.assign((size_t)n, 0);
    const int m = Scan(ships, n, idx.data());
    for (int j = 0; j < m; ++j) fights[(size_t)idx[j]] = 1;
    // the whole batch from the engine's generator, then its counters put back
    uint32_t& counter = Global<uint32_t>(sdk::glob::CRandom_counter);
    uint32_t& shadow = Global<uint32_t>(sdk::glob::CSystem_RandomCount);
    uint8_t& forbidden = Global<uint8_t>(sdk::glob::CRandom_Forbidden);
    const uint32_t c0 = counter, shadow0 = shadow;
    const uint8_t forbidden0 = forbidden;
    forbidden = 0;
    g_random("", 0, numbers.data(), (uint32_t)n);
    forbidden = forbidden0;
    counter = c0;
    shadow = shadow0;

    g_record_count.store(0);
    g_recording.store(true);
    TimedEngine(a, b);
    g_recording.store(false);

    uint64_t bad_number = 0, bad_set = 0, bad_calls = 0;
    if (counter != c0 + (uint32_t)n || shadow != c0 + (uint32_t)n) g_bad_counter.fetch_add(1);
    const uint32_t count = g_record_count.load();
    if (count != (uint32_t)n) ++bad_calls;
    static std::unordered_map<const void*, int> index;
    index.clear();
    index.reserve((size_t)n * 2);
    for (int i = 0; i < n; ++i) index[ships[i]] = i;
    for (uint32_t k = 0; k < count && k < kRecords; ++k) {
        const Record& r = g_records[k];
        const auto it = index.find(r.ship);
        if (it == index.end() || seen[(size_t)it->second]) {
            ++bad_calls;
            continue;
        }
        const size_t i = (size_t)it->second;
        seen[i] = 1;
        if (r.rng != (uint32_t)numbers[i]) ++bad_number;
        if ((r.fights != 0) != (fights[i] != 0)) ++bad_set;
    }
    g_bad_number.fetch_add(bad_number);
    g_bad_set.fetch_add(bad_set);
    g_bad_calls.fetch_add(bad_calls);
    g_verify_ticks.fetch_add(1);
    g_verify_ships.fetch_add((uint64_t)n);
    g_fighting.fetch_add((uint64_t)m);
    g_ships.fetch_add((uint64_t)n);
    if ((uint64_t)m > g_fighting_max.load()) g_fighting_max.store((uint64_t)m);
    if ((bad_number || bad_set || bad_calls) && g_verify_ticks.load() < 50)
        Log("ship_combat_only: MISMATCH on a tick of %d ships (%d fighting): numbers %llu, fighting %llu, calls %llu (%u recorded)", n, m,
            (unsigned long long)bad_number, (unsigned long long)bad_set, (unsigned long long)bad_calls, count);
}

void Fighting(void* a, void* b);

void Detour(void* a, void* b) {
    micro::BeforeShips();
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 4) {
        g_ticks.fetch_add(1, std::memory_order_relaxed);
        const int k = g_sweep_at;
        g_sweep_at = (g_sweep_at + 1) % kSweepCount;
        g_sweep_dirty = true;
        if (kSweep[k] >= 0) SetShipChunk(kSweep[k]);
        const uint64_t t0 = __rdtsc();
        if (kSweep[k] >= 0) g_orig(a, b);
        else Fighting(a, b);
        g_sweep_cycles[k].fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
        g_sweep_ticks[k].fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (g_sweep_dirty) {
        g_sweep_dirty = false;
        SetShipChunk(g_setting_chunk);
    }
    if (mode == 0) {
        g_orig(a, b);
        return;
    }
    g_ticks.fetch_add(1, std::memory_order_relaxed);
    if (mode == 2) {
        Verify(a, b);
        return;
    }
    if (mode == 3) {  // measurement: the engine's tick, timed
        TimedEngine(a, b);
        return;
    }
    Fighting(a, b);
}

// The tick for the fighting ships alone.
void Fighting(void* a, void* b) {
    const uint64_t t0 = __rdtsc();
    const unsigned char* array = (const unsigned char*)(g_base + sdk::glob::CGameState_ShipArray);
    const int n = *(const int32_t*)(array + sdk::rt::CPdxArray_count);
    void* const* ships = *(void* const* const*)(array + sdk::rt::CPdxArray_data);
    if (n <= 0 || Logging()) {
        g_logging.fetch_add(1, std::memory_order_relaxed);
        TimedEngine(a, b);
        return;
    }
    static std::vector<int> idx;  // the micro update is the main thread's
    static std::vector<void*> fighting;
    static std::vector<int32_t> numbers, batch;
    if (idx.size() < (size_t)n) idx.resize((size_t)n), fighting.resize((size_t)n), numbers.resize((size_t)n);
    const int m = Scan(ships, n, idx.data());
    const uint64_t t1 = __rdtsc();
    uint32_t& counter = Global<uint32_t>(sdk::glob::CRandom_counter);
    uint32_t& shadow = Global<uint32_t>(sdk::glob::CSystem_RandomCount);
    uint8_t& forbidden = Global<uint8_t>(sdk::glob::CRandom_Forbidden);
    const uint8_t forbidden0 = forbidden;
    const uint32_t c0 = counter;
    forbidden = 0;  // as the engine does around its batch
    if (m >= kBatchFrom) {  // the engine's batch, and the fighting ships' numbers out of it
        if (batch.size() < (size_t)n) batch.resize((size_t)n);
        g_random("", 0, batch.data(), (uint32_t)n);
        for (int j = 0; j < m; ++j) fighting[(size_t)j] = ships[idx[(size_t)j]], numbers[(size_t)j] = batch[(size_t)idx[(size_t)j]];
    } else {
        for (int j = 0; j < m; ++j) {
            fighting[(size_t)j] = ships[idx[(size_t)j]];
            counter = c0 + (uint32_t)idx[(size_t)j];  // the engine's generator, at this ship's place in the batch
            g_random("", 0, &numbers[(size_t)j], 1);
        }
    }
    counter = c0 + (uint32_t)n;  // where the batch of n ends
    shadow = c0 + (uint32_t)n;
    const uint64_t t2 = __rdtsc();
    if (m > 0) {
        // the engine's per-chunk function over the fighting ships: it reads the two array objects' data pointers
        alignas(8) unsigned char ship_array[64] = {}, number_array[64] = {}, closure[64] = {};
        *(void**)(ship_array + sdk::rt::CPdxArray_data) = fighting.data();
        *(int32_t*)(ship_array + sdk::rt::CPdxArray_count) = m;
        *(void**)(number_array + sdk::rt::CPdxArray_data) = numbers.data();
        *(int32_t*)(number_array + sdk::rt::CPdxArray_count) = m;
        *(void**)(closure + sdk::rt::CShipUpdateParallelFunc_ships) = ship_array;
        *(void**)(closure + sdk::rt::CShipUpdateParallelFunc_rand) = number_array;
        *(void**)(closure + sdk::rt::CShipUpdateParallelFunc_map) = (void*)(g_base + sdk::glob::CombatParticipantsPerFleet);
        forbidden = 1;  // no random numbers inside the per-ship phase
        if (m <= g_serial_max.load(std::memory_order_relaxed)) {
            const int32_t range[2] = { 0, m };
            g_functor(closure, range);
        } else {
            g_parallel.fetch_add(1, std::memory_order_relaxed);
            if (Global<int32_t>(sdk::glob::g_nTicksPerTurn) == 1) {
                // the engine's descriptor for the main pool, with one fighting ship per chunk
                alignas(8) unsigned char descriptor[64] = {};
                const struct {
                    void* scheduler;  // null: the primary one
                    int32_t priority;
                } pool = { nullptr, 1 };
                g_descriptor(descriptor, 0, m, 1, -1, &pool);
                *(int32_t*)(descriptor + sdk::rt::CPdxParallelForDescriptor_chunk) = 1;
                g_run(descriptor, closure);
            } else {
                g_run_range(closure, 0, m, 1);
            }
        }
    }
    forbidden = forbidden0;
    g_taken.fetch_add(1, std::memory_order_relaxed);
    g_fighting.fetch_add((uint64_t)m, std::memory_order_relaxed);
    g_ships.fetch_add((uint64_t)n, std::memory_order_relaxed);
    if ((uint64_t)m > g_fighting_max.load(std::memory_order_relaxed)) g_fighting_max.store((uint64_t)m, std::memory_order_relaxed);
    const uint64_t t3 = __rdtsc();
    g_own_cycles.fetch_add(t3 - t0, std::memory_order_relaxed);
    g_scan_cycles.fetch_add(t1 - t0, std::memory_order_relaxed);
    g_run_cycles.fetch_add(t3 - t2, std::memory_order_relaxed);
}

void BodyDetour(void* ship, uint32_t rng, const void* participants) {
    micro::ShipRead(ship, participants);
    if (g_recording.load(std::memory_order_relaxed)) {
        const uint32_t k = g_record_count.fetch_add(1, std::memory_order_relaxed);
        if (k < kRecords) g_records[k] = Record{ ship, rng, g_has_combat(ship) };
    }
    g_orig_body(ship, rng, participants);
}

}  // namespace

bool Install(uintptr_t base) {
    g_base = base;
    g_functor = (FunctorFn)(base + sdk::fn::CShipUpdateParallelFunc_operator);
    g_has_combat = (HasCombatFn)(base + sdk::fn::CShip_HasCombat);
    g_random = (RandomFn)(base + sdk::fn::CRandom_GetIntegersForMacro);
    g_descriptor = (DescriptorFn)(base + sdk::fn::CPdxParallelForDescriptor_Ctor);
    g_run = (RunFn)(base + sdk::fn::CShipUpdateParallelFunc_Run);
    g_run_range = (RunRangeFn)(base + sdk::fn::CShipUpdateParallelFunc_RunRange);
    const LPVOID target = (LPVOID)(base + sdk::fn::CGameState_UpdateShipParallel);
    if (MH_CreateHook(target, (LPVOID)&Detour, (LPVOID*)&g_orig) != MH_OK || perf::EnableHook(target) != MH_OK) {
        Log("ships: could not hook UpdateShipParallel; ship_combat_only unavailable");
        return false;
    }
    // for the verify mode only, enabled with it
    g_body_hook = MH_CreateHook((LPVOID)(base + sdk::fn::CShip_MicroUpdateParallel), (LPVOID)&BodyDetour, (LPVOID*)&g_orig_body) == MH_OK;
    g_installed = true;
    Log("ships: hooked UpdateShipParallel (ship_combat_only)%s", g_body_hook ? "" : "; no hook on the per-ship function, the verify mode is unavailable");
    return true;
}

double g_ms_per_cycle = 0;
std::string Stats(double ms_per_cycle);

bool BodyEnabled() { return g_body_enabled; }

void SetMode(int mode, int serial_max, int chunk, bool verify_participants) {
    g_setting_chunk = chunk;
    if (!g_installed) return;
    if (serial_max < 0) serial_max = 0;
    if (mode < 0 || mode > 4 || (mode == 2 && !g_body_hook)) mode = 0;
    if ((mode != g_mode.load() || serial_max != g_serial_max.load()) && g_ticks.load()) {
        // the counters are per setting: say what the last one did, then start again
        Log("ships: until now %s", Stats(g_ms_per_cycle).c_str());
        for (std::atomic<uint64_t>* c : { &g_ticks, &g_taken, &g_parallel, &g_logging, &g_fighting, &g_fighting_max, &g_ships, &g_own_cycles,
                                          &g_engine_cycles, &g_engine_ticks, &g_scan_cycles, &g_run_cycles })
            c->store(0);
        for (int k = 0; k < kSweepCount; ++k) g_sweep_cycles[k].store(0), g_sweep_ticks[k].store(0);
    }
    g_serial_max.store(serial_max);
    const bool want_body = mode == 2 || (verify_participants && g_body_hook);
    if (mode == 2 && !g_records) {
        g_records = (Record*)VirtualAlloc(nullptr, sizeof(Record) * kRecords, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (g_records) state::Clear(state::Id::ShipsRecords);
        else state::Note(state::Id::ShipsRecords, state::Level::Locked, "verify_record_allocation");
    }
    if (want_body != g_body_enabled) {
        const LPVOID body = (LPVOID)(g_base + sdk::fn::CShip_MicroUpdateParallel);
        if (want_body) {
            g_body_enabled = MH_EnableHook(body) == MH_OK;
            if (!g_body_enabled) mode = 0;
        } else {
            g_mode.store(mode);  // the detour stops recording before its hook goes
            MH_DisableHook(body);
            g_body_enabled = false;
        }
    }
    if (g_mode.exchange(mode) != mode) Log("ship_combat_only=%d", mode);
}

bool Installed() { return g_installed; }

std::string Stats(double ms_per_cycle) {
    if (!g_installed) return "ship_combat_only=unavailable";
    g_ms_per_cycle = ms_per_cycle;
    const uint64_t taken = g_taken.load(), engine = g_engine_ticks.load(), ships = g_ships.load(), counted = taken + g_verify_ticks.load();
    char buf[1024];
    int len = snprintf(buf, sizeof buf,
                       "ship_combat_only=%d(serial_max=%d ticks=%llu taken=%llu parallel=%llu logging=%llu ships/tick=%.0f fighting/tick=%.1f max=%llu "
                       "us/tick own=%.1f (scan %.1f, run %.1f) engine=%.1f",
                       g_mode.load(), g_serial_max.load(), (unsigned long long)g_ticks.load(), (unsigned long long)taken,
                       (unsigned long long)g_parallel.load(), (unsigned long long)g_logging.load(), counted ? (double)ships / (double)counted : 0.0,
                       counted ? (double)g_fighting.load() / (double)counted : 0.0, (unsigned long long)g_fighting_max.load(),
                       taken ? (double)g_own_cycles.load() * ms_per_cycle * 1000.0 / (double)taken : 0.0,
                       taken ? (double)g_scan_cycles.load() * ms_per_cycle * 1000.0 / (double)taken : 0.0,
                       taken ? (double)g_run_cycles.load() * ms_per_cycle * 1000.0 / (double)taken : 0.0,
                       engine ? (double)g_engine_cycles.load() * ms_per_cycle * 1000.0 / (double)engine : 0.0);
    if (g_verify_ticks.load())
        len += snprintf(buf + len, sizeof buf - len, " verified ticks=%llu ships=%llu mismatches: number=%llu fighting=%llu counter=%llu calls=%llu",
                        (unsigned long long)g_verify_ticks.load(), (unsigned long long)g_verify_ships.load(), (unsigned long long)g_bad_number.load(),
                        (unsigned long long)g_bad_set.load(), (unsigned long long)g_bad_counter.load(), (unsigned long long)g_bad_calls.load());
    if (g_sweep_ticks[0].load()) {
        len += snprintf(buf + len, sizeof buf - len, " us/tick by ships per chunk:");
        for (int k = 0; k < kSweepCount; ++k) {
            const uint64_t ticks = g_sweep_ticks[k].load();
            const double us = ticks ? (double)g_sweep_cycles[k].load() * ms_per_cycle * 1000.0 / (double)ticks : 0.0;
            if (kSweep[k] < 0) len += snprintf(buf + len, sizeof buf - len, " fighting=%.0f", us);
            else if (kSweep[k] == 0) len += snprintf(buf + len, sizeof buf - len, " engine=%.0f", us);
            else len += snprintf(buf + len, sizeof buf - len, " %d=%.0f", kSweep[k], us);
        }
    }
    snprintf(buf + len, sizeof buf - len, ")");
    return std::string(buf);
}

}  // namespace perf::ships
