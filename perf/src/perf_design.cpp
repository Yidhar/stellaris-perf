#include "perf_design.hpp"
#include "perf_hooks.hpp"
#include "perf_input.hpp"
#include "perf_phase.hpp"
#include "perf_tweaks.hpp"
#include "perf_count.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace perf::design {
namespace {

// The two multiplier calls of a design's upkeep evaluation: a detour is entered by a jump from the function's start,
// so its return address is the caller's.
constexpr uintptr_t kGlobalReturn = sdk::site::CShipGrowthStageEconomicUnit_CalcUpkeepResource_GlobalMult + 5;
constexpr uintptr_t kResourceReturn = sdk::site::CShipGrowthStageEconomicUnit_CalcUpkeepResource_PerResourceMult + 5;
static_assert(sdk::rt::SLatestShipDesign_size == sizeof(uint64_t), "the latest design result is kept as one 64-bit value");

constexpr uint64_t kSettleMs = 100;  // a press's effect reaches the game state a frame or two later
constexpr uint64_t kAgeMs = 1000;

using FnUpkeep = int64_t* (*)(const void* unit, int64_t* out, const void* resource, int64_t mult, void* tooltip);
using FnLatest = void* (*)(const void* country, uint64_t* out, const void* size, int32_t owner, const void* name, bool auto_only,
                           bool buildable_only, const void* table, bool flag);
using FnGlobal = uint64_t (*)(void* unit, const void* category, const void* scope, const void* modifier, int64_t* sum, void* tooltip);
using FnResource = uint64_t (*)(void* unit, const void* category, const void* scope, const void* resource, const void* modifier,
                                int64_t* sum, void* tooltip);

uintptr_t g_base = 0;
uintptr_t g_global_return = 0, g_resource_return = 0;  // the return addresses of the evaluation's two multiplier calls
detail::Clock g_clock = nullptr;                        // the offline test's clock and input state
FnUpkeep g_orig_upkeep = nullptr;
FnLatest g_orig_latest = nullptr;
FnGlobal g_orig_global = nullptr;
FnResource g_orig_resource = nullptr;
bool g_cache_hooked = false, g_once_hooked = false;
std::atomic<int> g_cache_mode{ 0 }, g_once_mode{ 0 };
std::atomic<DWORD> g_thread{ 0 };  // the caches belong to the thread that runs the GUI
struct DesignCountTag{};
perf::ThreadCounter<DesignCountTag,0> g_latest_kept;
perf::ThreadCounter<DesignCountTag,1> g_latest_asked;
perf::ThreadCounter<DesignCountTag,2> g_latest_mismatches;
perf::ThreadCounter<DesignCountTag,3> g_latest_cycles;
perf::ThreadCounter<DesignCountTag,4> g_value_kept;
perf::ThreadCounter<DesignCountTag,5> g_value_asked;
perf::ThreadCounter<DesignCountTag,6> g_value_mismatches;
perf::ThreadCounter<DesignCountTag,7> g_value_cycles;
perf::ThreadCounter<DesignCountTag,8> g_once_kept;
perf::ThreadCounter<DesignCountTag,9> g_once_computed;
perf::ThreadCounter<DesignCountTag,10> g_once_mismatches;

bool OwnThread() {
    const DWORD tid = GetCurrentThreadId();
    DWORD owner = g_thread.load(std::memory_order_relaxed);
    if (owner == 0 && g_thread.compare_exchange_strong(owner, tid)) owner = tid;
    return owner == tid;
}

// ---- design_upkeep_once: a category's multipliers once per evaluation ----------------------------------------------

constexpr int kOnceSlots = 8;  // the categories of one design's tables: the hull's, the components', a starbase's parts
struct Once {
    bool active = false;  // the thread is inside a design's upkeep evaluation without a tooltip
    bool verify = false;
    bool skip = false;   // this table's per-resource call was answered together with the global one
    bool check = false;  // verify: the engine is computing a known category again
    int count = 0;
    const void* pending = nullptr;  // the category whose multipliers the engine is computing
    int64_t base = 0;               // the sum before its global call
    int64_t expected = 0;           // verify: the sum the kept multipliers lead to
    uint32_t kept = 0, computed = 0, mismatches = 0;
    struct Item {
        const void* category;
        int64_t sum;  // what the two calls added
    } items[kOnceSlots];
};
thread_local Once t_once;

uint64_t GlobalDetour(void* unit, const void* category, const void* scope, const void* modifier, int64_t* sum, void* tooltip) {
    Once& o = t_once;
    if (!o.active || tooltip || (uintptr_t)_ReturnAddress() != g_global_return) {
        return g_orig_global(unit, category, scope, modifier, sum, tooltip);
    }
    o.skip = o.check = false;
    o.pending = nullptr;
    for (int i = 0; i < o.count; ++i) {
        if (o.items[i].category != category) continue;
        if (!o.verify) {
            *sum += o.items[i].sum;
            o.skip = true;
            ++o.kept;
            return 0;
        }
        o.expected = *sum + o.items[i].sum;
        o.check = true;
        return g_orig_global(unit, category, scope, modifier, sum, tooltip);
    }
    o.pending = category;
    o.base = *sum;
    return g_orig_global(unit, category, scope, modifier, sum, tooltip);
}

uint64_t ResourceDetour(void* unit, const void* category, const void* scope, const void* resource, const void* modifier, int64_t* sum,
                        void* tooltip) {
    Once& o = t_once;
    if (!o.active || tooltip || (uintptr_t)_ReturnAddress() != g_resource_return) {
        return g_orig_resource(unit, category, scope, resource, modifier, sum, tooltip);
    }
    if (o.skip) {
        o.skip = false;
        return 0;
    }
    const uint64_t result = g_orig_resource(unit, category, scope, resource, modifier, sum, tooltip);
    if (o.check) {
        o.check = false;
        if (*sum == o.expected) {
            ++o.kept;
        } else {
            ++o.mismatches;
            if (g_once_mismatches.load(std::memory_order_relaxed) < 12) {
                Log("design_upkeep_once verify: a category's multipliers add up to %lld, the first table's gave %lld", (long long)*sum,
                    (long long)o.expected);
            }
        }
    } else if (o.pending == category) {
        if (o.count < kOnceSlots) o.items[o.count++] = { category, *sum - o.base };
        ++o.computed;
    }
    o.pending = nullptr;
    return result;
}

// One evaluation by the engine, with the thread's table of category multipliers open for its duration. An evaluation
// started inside another one on the same thread (never observed) gets its own table; the outer one's comes back after it.
struct OnceScope {
    Once& o;
    const bool nested;
    Once outer;
    explicit OnceScope(int mode) : o(t_once), nested(t_once.active) {
        if (nested) outer = o;
        o.active = mode != 0;
        o.verify = mode == 2;
        o.skip = o.check = false;
        o.count = 0;
        o.pending = nullptr;
        o.kept = o.computed = o.mismatches = 0;
    }
    ~OnceScope() {
        if (o.kept) g_once_kept.fetch_add(o.kept, std::memory_order_relaxed);
        if (o.computed) g_once_computed.fetch_add(o.computed, std::memory_order_relaxed);
        if (o.mismatches) g_once_mismatches.fetch_add(o.mismatches, std::memory_order_relaxed);
        if (nested) {
            o = outer;
        } else {
            o.active = false;
        }
    }
};

int64_t* Evaluate(const void* unit, int64_t* out, const void* resource, int64_t mult) {
    const OnceScope scope(g_once_hooked ? g_once_mode.load(std::memory_order_relaxed) : 0);
    const uint64_t t0 = __rdtsc();
    int64_t* const result = g_orig_upkeep(unit, out, resource, mult, nullptr);
    g_value_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    g_value_asked.fetch_add(1, std::memory_order_relaxed);
    return result;
}

// ---- latest_design_cache: what the per-frame GUI asks again ----------------------------------------------------------

// An answer is good on the game day it was computed on, for a second, and as long as no key or button changed since:
// a change ends it once its effect can have reached the game state. Until then the answers from before stay (what
// the GUI showed a moment ago), so a click costs one recomputation and not one per frame of those 100 ms.
bool Fresh(uint64_t entry_generation, uint64_t built, uint64_t generation, uint64_t now, const input::Actions& actions) {
    if (built == 0 || entry_generation != generation || now - built >= kAgeMs) return false;
    const uint64_t settled = actions.changed_ms ? actions.changed_ms + kSettleMs : 0;
    return now < settled || built >= settled;
}

struct ValueEntry {
    const void* stage;
    const void* modifier;
    const void* resource;
    int64_t mult;
    int32_t country;
    uint64_t generation;
    uint64_t built;  // 0 = empty
    int64_t value;
};
constexpr size_t kValueSlots = 2048;  // a country's designs
ValueEntry g_values[kValueSlots];

struct LatestEntry {
    const void* country;
    const void* size;
    const void* name;
    int32_t owner;
    uint32_t flags;
    uint64_t generation;
    uint64_t built;  // 0 = empty
    uint64_t result;
};
constexpr size_t kLatestSlots = 1024;  // (ship size, the ship's design) pairs on screen
LatestEntry g_latest[kLatestSlots];

// A question's entry is one of the kWays slots from its hash on: the one that holds it, else (*spare) an empty one or
// the one built longest ago.
constexpr size_t kWays = 4;
template <typename Entry, size_t N, typename Same>
Entry* Find(Entry (&table)[N], uint64_t hash, const Same& same, Entry** spare) {
    Entry* oldest = nullptr;
    for (size_t k = 0; k < kWays; ++k) {
        Entry& e = table[((hash >> 32) + k) % N];
        if (e.built && same(e)) return &e;
        if (!oldest || e.built < oldest->built) oldest = &e;
    }
    *spare = oldest;
    return nullptr;
}

uint64_t Mix(uint64_t hash, uint64_t part) { return (hash ^ part) * 0x9E3779B97F4A7C15ull; }

template <typename T>
T Field(const void* object, ptrdiff_t offset) {
    T value;
    memcpy(&value, (const char*)object + offset, sizeof value);
    return value;
}

// The real time and the calling thread's key and button changes (perf_input.hpp).
void Sample(uint64_t* now, input::Actions* actions) {
    if (g_clock) {
        g_clock(now, actions);
        return;
    }
    *now = GetTickCount64();
    *actions = input::Sample(*now);
}

int64_t* UpkeepDetour(const void* unit, int64_t* out, const void* resource, int64_t mult, void* tooltip) {
    const int cache = g_cache_mode.load(std::memory_order_relaxed);
    if (tooltip || (cache == 0 && g_once_mode.load(std::memory_order_relaxed) == 0)) return g_orig_upkeep(unit, out, resource, mult, tooltip);
    if (cache == 0 || phase::GuiDepth() <= 0 || !OwnThread()) return Evaluate(unit, out, resource, mult);
    const int32_t country = Field<int32_t>(unit, sdk::rt::CShipGrowthStageEconomicUnit_country);
    const void* const stage = Field<const void*>(unit, sdk::rt::CShipGrowthStageEconomicUnit_stage);
    const void* const modifier = Field<const void*>(unit, sdk::rt::CShipGrowthStageEconomicUnit_modifier);
    uint64_t now;
    input::Actions actions;
    Sample(&now, &actions);
    const uint64_t generation = Generation();
    const uint64_t hash = Mix(Mix(Mix(Mix((uintptr_t)stage >> 3, (uint32_t)country), (uintptr_t)modifier >> 3), (uintptr_t)resource >> 3),
                              (uint64_t)mult);
    ValueEntry* spare = nullptr;
    ValueEntry* e = Find(g_values, hash, [&](const ValueEntry& x) {
        return x.stage == stage && x.modifier == modifier && x.resource == resource && x.mult == mult && x.country == country;
    }, &spare);
    if (e && Fresh(e->generation, e->built, generation, now, actions)) {
        if (cache != 2) {
            *out = e->value;
            g_value_kept.fetch_add(1, std::memory_order_relaxed);
            return out;
        }
        int64_t* const result = Evaluate(unit, out, resource, mult);
        if (*out == e->value) {
            g_value_kept.fetch_add(1, std::memory_order_relaxed);
        } else {
            if (g_value_mismatches.fetch_add(1, std::memory_order_relaxed) < 12) {
                Log("latest_design_cache verify: a design's kept upkeep value %lld (%llu ms old) is not the engine's %lld", (long long)e->value,
                    (unsigned long long)(now - e->built), (long long)*out);
            }
            e->value = *out;
            e->built = now ? now : 1;
        }
        return result;
    }
    int64_t* const result = Evaluate(unit, out, resource, mult);
    if (!e) e = spare;
    e->stage = stage;
    e->modifier = modifier;
    e->resource = resource;
    e->mult = mult;
    e->country = country;
    e->generation = generation;
    e->built = now ? now : 1;
    e->value = *out;
    return result;
}

void* LatestTimed(const void* country, uint64_t* out, const void* size, int32_t owner, const void* name, bool auto_only, bool buildable_only,
                  const void* table, bool flag) {
    const uint64_t t0 = __rdtsc();
    void* const result = g_orig_latest(country, out, size, owner, name, auto_only, buildable_only, table, flag);
    g_latest_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    g_latest_asked.fetch_add(1, std::memory_order_relaxed);
    return result;
}

void* LatestDetour(const void* country, uint64_t* out, const void* size, int32_t owner, const void* name, bool auto_only, bool buildable_only,
                   const void* table, bool flag) {
    const int mode = g_cache_mode.load(std::memory_order_relaxed);
    if (mode == 0 || phase::GuiDepth() <= 0 || !OwnThread()) {
        return g_orig_latest(country, out, size, owner, name, auto_only, buildable_only, table, flag);
    }
    uint64_t now;
    input::Actions actions;
    Sample(&now, &actions);
    const uint64_t generation = Generation();
    const uint32_t flags = (auto_only ? 1u : 0u) | (buildable_only ? 2u : 0u) | (flag ? 4u : 0u);
    const uint64_t hash = Mix(Mix(Mix(Mix((uintptr_t)size >> 3, (uintptr_t)name >> 3), (uintptr_t)country >> 3), (uint32_t)owner), flags);
    LatestEntry* spare = nullptr;
    LatestEntry* e = Find(g_latest, hash, [&](const LatestEntry& x) {
        return x.country == country && x.size == size && x.name == name && x.owner == owner && x.flags == flags;
    }, &spare);
    if (e && Fresh(e->generation, e->built, generation, now, actions)) {
        if (mode != 2) {
            *out = e->result;
            g_latest_kept.fetch_add(1, std::memory_order_relaxed);
            return out;
        }
        void* const result = LatestTimed(country, out, size, owner, name, auto_only, buildable_only, table, flag);
        if (*out == e->result) {
            g_latest_kept.fetch_add(1, std::memory_order_relaxed);
        } else {
            if (g_latest_mismatches.fetch_add(1, std::memory_order_relaxed) < 12) {
                Log("latest_design_cache verify: the kept answer (design %u, stage %d, %llu ms old) is not the engine's (design %u, stage %d)",
                    (unsigned)e->result, (int)(e->result >> 32), (unsigned long long)(now - e->built), (unsigned)*out, (int)(*out >> 32));
            }
            e->result = *out;
            e->built = now ? now : 1;
        }
        return result;
    }
    void* const result = LatestTimed(country, out, size, owner, name, auto_only, buildable_only, table, flag);
    if (!e) e = spare;
    e->country = country;
    e->size = size;
    e->name = name;
    e->owner = owner;
    e->flags = flags;
    e->generation = generation;
    e->built = now ? now : 1;
    e->result = *out;
    return result;
}

bool Hook(uintptr_t rva, void* detour, void** original, const char* name) {
    void* target = (void*)(g_base + rva);
    if (MH_CreateHook(target, detour, original) != MH_OK || perf::EnableHook(target) != MH_OK) {
        Log("design: could not hook %s at RVA 0x%llX", name, (unsigned long long)rva);
        *original = nullptr;
        return false;
    }
    Log("design: hooked %s at RVA 0x%llX", name, (unsigned long long)rva);
    return true;
}

}  // namespace

namespace detail {

bool InstallAt(void* upkeep, void* latest, void* global, void* resource, uintptr_t global_return, uintptr_t resource_return) {
    auto hook = [](void* target, void* detour, void** original) {
        if (MH_CreateHook(target, detour, original) == MH_OK && perf::EnableHook(target) == MH_OK) return true;
        *original = nullptr;
        return false;
    };
    g_global_return = global_return;
    g_resource_return = resource_return;
    const bool u = hook(upkeep, (void*)&UpkeepDetour, (void**)&g_orig_upkeep);
    const bool l = hook(latest, (void*)&LatestDetour, (void**)&g_orig_latest);
    const bool g = hook(global, (void*)&GlobalDetour, (void**)&g_orig_global);
    const bool r = hook(resource, (void*)&ResourceDetour, (void**)&g_orig_resource);
    g_cache_hooked = u && l;
    g_once_hooked = u && g && r;
    return g_cache_hooked && g_once_hooked;
}

void SetClock(Clock clock) { g_clock = clock; }

void Forget() {
    memset(g_values, 0, sizeof g_values);
    memset(g_latest, 0, sizeof g_latest);
    g_thread.store(0);
}

}  // namespace detail

bool Install(uintptr_t base) {
    g_base = base;
    g_global_return = base + kGlobalReturn;
    g_resource_return = base + kResourceReturn;
    const bool u = Hook(sdk::fn::CShipGrowthStageEconomicUnit_CalcUpkeepResource, (void*)&UpkeepDetour, (void**)&g_orig_upkeep,
                        "a ship design's CalcResource<upkeep>");
    const bool l = Hook(sdk::fn::CCountry_GetLatestShipDesign, (void*)&LatestDetour, (void**)&g_orig_latest, "CCountry::GetLatestShipDesign");
    const bool g = u && Hook(sdk::fn::CEconomicUnitBase_ApplyGlobalMultModifiers_Upkeep, (void*)&GlobalDetour, (void**)&g_orig_global,
                             "ApplyEconomicGlobalMultModifiers<upkeep>");
    const bool r = g && Hook(sdk::fn::CEconomicUnitBase_ApplyPerResourceMultModifiers_Upkeep, (void*)&ResourceDetour, (void**)&g_orig_resource,
                             "ApplyEconomicPerResourceMultModifiers<upkeep>");
    g_cache_hooked = u && l;
    g_once_hooked = u && g && r;
    return g_cache_hooked && g_once_hooked;
}

// The GUI's answers must never reach a command: they are kept only while commands run outside the GUI context.
void SetCacheMode(int mode) { g_cache_mode.store(g_cache_hooked && phase::CommandsOutsideGui() && mode >= 0 && mode <= 2 ? mode : 0); }
void SetOnceMode(int mode) { g_once_mode.store(g_once_hooked && mode >= 0 && mode <= 2 ? mode : 0); }
bool CacheInstalled() { return g_cache_hooked && phase::CommandsOutsideGui(); }
bool OnceInstalled() { return g_once_hooked; }

Counters Read() {
    return { g_latest_kept.load(), g_latest_asked.load(), g_latest_mismatches.load(), g_latest_cycles.load(),
             g_value_kept.load(),  g_value_asked.load(),  g_value_mismatches.load(),  g_value_cycles.load(),
             g_once_kept.load(),   g_once_computed.load(), g_once_mismatches.load() };
}

std::string Stats(double ms_per_cycle) {
    const Counters c = Read();
    char buf[512];
    int n = 0;
    if (!CacheInstalled()) {
        n += snprintf(buf + n, sizeof buf - n, "latest_design_cache=unavailable");
    } else {
        const int mode = g_cache_mode.load();
        n += snprintf(buf + n, sizeof buf - n, "latest_design_cache=%d kept=%llu asked=%llu", mode, (unsigned long long)c.latest_kept,
                      (unsigned long long)c.latest_asked);
        if (c.latest_asked && ms_per_cycle > 0) {
            n += snprintf(buf + n, sizeof buf - n, " (%.3f ms each)", (double)c.latest_cycles * ms_per_cycle / (double)c.latest_asked);
        }
        n += snprintf(buf + n, sizeof buf - n, " values kept=%llu", (unsigned long long)c.value_kept);
        if (mode == 2 || c.latest_mismatches || c.value_mismatches) {
            n += snprintf(buf + n, sizeof buf - n, " mismatches=%llu+%llu", (unsigned long long)c.latest_mismatches,
                          (unsigned long long)c.value_mismatches);
        }
    }
    if (!g_once_hooked) {
        n += snprintf(buf + n, sizeof buf - n, " | design_upkeep_once=unavailable");
    } else {
        const int mode = g_once_mode.load();
        n += snprintf(buf + n, sizeof buf - n, " | design_upkeep_once=%d kept=%llu computed=%llu", mode, (unsigned long long)c.once_kept,
                      (unsigned long long)c.once_computed);
        if (mode == 2 || c.once_mismatches) n += snprintf(buf + n, sizeof buf - n, " mismatches=%llu", (unsigned long long)c.once_mismatches);
    }
    if (c.value_asked && ms_per_cycle > 0) {
        snprintf(buf + n, sizeof buf - n, " | design evaluations=%llu (%.4f ms each)", (unsigned long long)c.value_asked,
                 (double)c.value_cycles * ms_per_cycle / (double)c.value_asked);
    }
    return std::string(buf);
}

}  // namespace perf::design
