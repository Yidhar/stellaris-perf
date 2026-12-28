#include "perf_state.hpp"
#include "perf_view.hpp"
#include "perf_render.hpp"
#include "perf_scene.hpp"
#include "perf_bulk.hpp"
#include "perf_exhaust.hpp"
#include "perf_flock.hpp"
#include "perf_trails.hpp"
#include "perf_turrets.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include "MinHook.h"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdio>
#include <memory>
#include <unordered_map>

namespace perf::view {
namespace {

using Address = uintptr_t;
uintptr_t g_base = 0;

template <typename T>
T& At(Address p, ptrdiff_t offset = 0) { return *(T*)(p + offset); }

struct Hook {
    Address rva;
    void* detour;
    void** original;
    bool on = false;
};

// ---- the arrays

// The callbacks a mesh asset runs when its file is reloaded: { object, std::function }.
struct Callback {
    static constexpr int kStride = sdk::rt::ViewCallback_size, kDirect = 32;
    static void Clear(Address e) {
        const Address f = At<Address>(e, sdk::rt::ViewCallback_pointer);
        if (f) ((void (*)(Address, bool))At<Address>(At<Address>(f), sdk::rt::ViewCallback_destroy))(f, f != e + sdk::rt::ViewCallback_function);
        At<Address>(e, sdk::rt::ViewCallback_pointer) = 0;
        At<Address>(e) = 0;
    }
    static void Move(Address to, Address from) {
        At<Address>(to) = At<Address>(from);
        ((Address (*)(Address, Address))(g_base + sdk::glob::View_CallbackMove))(to + sdk::rt::ViewCallback_function,
                                                                                from + sdk::rt::ViewCallback_function);
    }
};

struct Total {
    std::atomic<uint64_t> regions{0}, batched{0}, direct{0}, fallbacks{0}, checked{0}, mismatches{0}, cycles{0}, longest{0};
};
Total g_total;
void Add(std::atomic<uint64_t>& to, uint64_t n) { to.store(to.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }  // one writer

std::atomic<int> g_mode{0};
std::atomic<bool> g_active{false};   // a region is open
std::atomic<DWORD> g_thread{0};      // the thread that opened it: the game's main thread
int g_depth = 0;
bool g_check = false;
uint64_t g_started = 0;
BulkArray g_instances, g_registry;
std::unordered_map<Address, std::unique_ptr<Bulk<Callback>>> g_lists;
Bulk<Callback>* g_last = nullptr;
Address g_last_at = 0;

bool Mine() { return g_active.load(std::memory_order_relaxed) && g_thread.load(std::memory_order_relaxed) == GetCurrentThreadId(); }
Address Instances() { return At<Address>(g_base + sdk::glob::View_Instances); }
Address Registry() {
    Address r = At<Address>(g_base + sdk::glob::View_DeviceRegistryRoot);
    if (r) r = At<Address>(r, sdk::rt::ViewRegistry_owner);
    return r ? r + sdk::rt::ViewRegistry_array : 0;
}

template <typename B>
void Collect(B& b) {
    Add(g_total.batched, b.batched), Add(g_total.direct, b.direct), Add(g_total.fallbacks, b.fallbacks);
    Add(g_total.checked, b.checked), Add(g_total.mismatches, b.mismatches);
}

// The functions that drop graphics. Everything removed while one runs is gathered; creations in between are the
// engine's own appends, so the function need not be a pure removal.
struct Region {
    bool on = false;
    Region() {
        if (g_depth) {
            on = Mine();
            if (on) ++g_depth;
            return;
        }
        if (!g_mode.load(std::memory_order_relaxed)) return;
        g_active.store(true);
        const int mode = g_mode.load();   // Apply(0) either sees the open region or is seen here
        const Address i = Instances(), r = Registry();
        if (!mode || !i || !r) { g_active.store(false); return; }
        g_thread.store(GetCurrentThreadId(), std::memory_order_relaxed);
        g_check = mode == 2;
        g_started = __rdtsc();
        g_instances.Begin(&At<Address>(i, sdk::rt::ViewInstances_data), &At<int>(i, sdk::rt::ViewInstances_count), g_check);
        g_registry.Begin(&At<Address>(r, sdk::rt::CPdxArray_data), &At<int>(r, sdk::rt::CPdxArray_count), g_check);
        g_depth = 1;
        on = true;
    }
    ~Region() {
        if (!on || --g_depth) return;
        g_instances.End(), g_registry.End();
        Collect(g_instances), Collect(g_registry);
        for (auto& [at, list] : g_lists) list->End(), Collect(*list);
        g_lists.clear();
        g_last = nullptr, g_last_at = 0;
        const uint64_t t = __rdtsc() - g_started;
        Add(g_total.regions, 1), Add(g_total.cycles, t);
        if (t > g_total.longest.load(std::memory_order_relaxed)) g_total.longest.store(t, std::memory_order_relaxed);
        g_active.store(false);
    }
};

// ---- the removals

void (*g_kill)(Address);
void KillDetour(Address p) {
    if (!p || !Mine()) return g_kill(p);
    // Only a particle's destructor removes in passing. The renderer's shutdown empties the array through this function
    // until its count is zero, which a cleared slot would not change.
    if ((Address)_ReturnAddress() != g_base + sdk::site::View_ParticleDtor_Kill + 5) g_instances.Fail();
    if (!g_instances.Remove(p)) {
        g_kill(p);
        g_instances.AfterDirect();
        return;
    }
    int* n = &At<int>(Instances(), sdk::rt::ViewInstances_count);
    const int keep = *n;
    *n = 0;   // the engine's own destruction, with nothing to search
    g_kill(p);
    *n = keep;
}

// both return how many elements went
int (*g_remove)(Address, Address*);
int RemoveDetour(Address array, Address* value) {
    if (!Mine() || array != Registry()) return g_remove(array, value);
    if (g_registry.Remove(*value)) return g_registry.found;
    const int r = g_remove(array, value);
    g_registry.AfterDirect();
    return r;
}

int (*g_drop)(Address, Address**);
int DropDetour(Address list, Address** key) {
    if (!Mine()) return g_drop(list, key);
    if (list != g_last_at) {
        auto& b = g_lists[list];
        if (!b) {
            b = std::make_unique<Bulk<Callback>>();
            b->Begin(&At<Address>(list, sdk::rt::CPdxArray_data), &At<int>(list, sdk::rt::CPdxArray_count), g_check);
        }
        g_last = b.get(), g_last_at = list;
    }
    if (g_last->Remove(**key)) return g_last->found;
    const int r = g_drop(list, key);
    g_last->AfterDirect();
    return r;
}

// A mesh asset that goes while its list is open: the list is closed first, in the engine's order.
Address (*g_asset)(Address, unsigned);
Address AssetDetour(Address self, unsigned flags) {
    if (Mine()) {
        const auto it = g_lists.find(self + sdk::rt::ViewMeshAsset_callbacks);
        if (it != g_lists.end()) {
            it->second->End();
            Collect(*it->second);
            g_lists.erase(it);
            g_last = nullptr, g_last_at = 0;
        }
    }
    return g_asset(self, flags);
}

// ---- the regions

void (*g_crafts)(Address, float);
void CraftsDetour(Address self, float dt) {
    if (scene::Recording()) {   // a pass that will hand over no picture leaves it to the next (perf_render.hpp)
        static float held = 0;
        static Address whose = 0;
        if (self != whose) whose = self, held = 0;
        if (held + dt <= render::kLongestStep && render::Spare()) { held += dt; return; }
        dt = render::Together(dt, held);
        render::ShipsMoved();
    }
    Region r;
    if (!flock::Update(self, dt, g_crafts)) g_crafts(self, dt);
}
void (*g_clear)(Address);
void ClearDetour(Address self) {
    Region r;
    g_clear(self);
    exhaust::Clear();
}
ShipsFn g_sync = nullptr, g_ships_wrapper = nullptr;
std::atomic<bool> g_ships_timed{false};
void Sync(void* self, float a, float b, const void* system) {
    if (scene::Recording()) {
        static float held_a = 0, held_b = 0;
        static void* whose = nullptr;
        if (self != whose) whose = self, held_a = held_b = 0;
        if (held_a + a <= render::kLongestStep && render::Spare()) { held_a += a, held_b += b; return; }
        a = render::Together(a, held_a), b = render::Together(b, held_b);
        render::ShipsMoved();
    }
    Region r;
    g_sync(self, a, b, system);
}
void SyncDetour(void* self, float a, float b, const void* system) {
    (g_ships_timed.load(std::memory_order_relaxed) ? g_ships_wrapper : &Sync)(self, a, b, system);
}
void (*g_teardown)(Address);
void TeardownDetour(Address self) {   // to the main menu, or another save
    {
        Region r;
        g_teardown(self);
    }
    flock::Forget();
    exhaust::Release();
    trails::Release();
    turrets::Forget();
    render::Forget();
}

Hook g_exit_hooks[] = {
    {sdk::fn::View_InstanceKill, (void*)&KillDetour, (void**)&g_kill},   {sdk::fn::View_ArrayRemove, (void*)&RemoveDetour, (void**)&g_remove},
    {sdk::fn::View_MeshDrop, (void*)&DropDetour, (void**)&g_drop},       {sdk::fn::View_ShipsClear, (void*)&ClearDetour, (void**)&g_clear},
    {sdk::fn::View_MeshAssetDtor, (void*)&AssetDetour, (void**)&g_asset}};
Hook g_sync_hook[] = {{sdk::fn::CShipGraphicsManager_Update, (void*)&SyncDetour, (void**)&g_sync}};
Hook g_shared_hooks[] = {{sdk::fn::View_CraftUpdate, (void*)&CraftsDetour, (void**)&g_crafts},
                         {sdk::fn::View_MapTeardown, (void*)&TeardownDetour, (void**)&g_teardown}};
bool g_exit_ready = false, g_shared_ready = false;
bool g_crafts_shared = false;   // the strike crafts' display (perf_flock) uses the shared hooks as well

// The engine code the items rely on, byte for byte: what is hooked, and what they take for granted without hooking it.
struct Code {
    const char* name;
    Address rva;
    ptrdiff_t bytes;
    int64_t fingerprint;
};
const Code kSharedCode[] = {
    {"CraftUpdate", sdk::fn::View_CraftUpdate, sdk::rt::View_CraftUpdate_bytes, sdk::rt::View_CraftUpdate_fingerprint},
    {"MapTeardown", sdk::fn::View_MapTeardown, sdk::rt::View_MapTeardown_bytes, sdk::rt::View_MapTeardown_fingerprint},
    {"CraftDtor", sdk::fn::View_CraftDtor, sdk::rt::View_CraftDtor_bytes, sdk::rt::View_CraftDtor_fingerprint},
};
const Code kExitCode[] = {
    {"InstanceKill", sdk::fn::View_InstanceKill, sdk::rt::View_InstanceKill_bytes, sdk::rt::View_InstanceKill_fingerprint},
    {"ArrayRemove", sdk::fn::View_ArrayRemove, sdk::rt::View_ArrayRemove_bytes, sdk::rt::View_ArrayRemove_fingerprint},
    {"MeshDrop", sdk::fn::View_MeshDrop, sdk::rt::View_MeshDrop_bytes, sdk::rt::View_MeshDrop_fingerprint},
    {"MeshAssetDtor", sdk::fn::View_MeshAssetDtor, sdk::rt::View_MeshAssetDtor_bytes, sdk::rt::View_MeshAssetDtor_fingerprint},
    {"ShipsClear", sdk::fn::View_ShipsClear, sdk::rt::View_ShipsClear_bytes, sdk::rt::View_ShipsClear_fingerprint},
    {"ShipsSync", sdk::fn::CShipGraphicsManager_Update, sdk::rt::View_ShipsSync_bytes, sdk::rt::View_ShipsSync_fingerprint},
    {"ParticleDtor", sdk::fn::View_ParticleDtor, sdk::rt::View_ParticleDtor_bytes, sdk::rt::View_ParticleDtor_fingerprint},
    {"CallbackMove", sdk::glob::View_CallbackMove, sdk::rt::View_CallbackMove_bytes, sdk::rt::View_CallbackMove_fingerprint},
};
template <size_t N>
bool Same(const Code (&code)[N]) {
    bool same = true;
    for (const Code& c : code) {
        uint32_t h = 2166136261u;
        const auto* p = (const uint8_t*)(g_base + c.rva);
        for (ptrdiff_t i = 0; i < c.bytes; ++i) h = (h ^ p[i]) * 16777619u;
        if (h == (uint32_t)c.fingerprint) continue;
        Log("system view: %s differs", c.name);
        same = false;
    }
    return same;
}
template <size_t N>
bool Prepare(Hook (&hooks)[N]) {
    for (Hook& h : hooks)
        if (MH_CreateHook((void*)(g_base + h.rva), h.detour, h.original) != MH_OK) return false;
    return true;
}
template <size_t N>
bool Queue(Hook (&hooks)[N], bool on) {
    bool ok = true;
    for (Hook& h : hooks) {
        if (h.on == on) continue;
        void* at = (void*)(g_base + h.rva);
        if ((on ? MH_QueueEnableHook(at) : MH_QueueDisableHook(at)) == MH_OK) h.on = on;
        else ok = false;
    }
    return ok;
}

}  // namespace

void Install(uintptr_t base) {
    g_base = base;
    g_shared_ready = Same(kSharedCode) && Prepare(g_shared_hooks);
    g_exit_ready = g_shared_ready && Same(kExitCode) && Prepare(g_exit_hooks) && Prepare(g_sync_hook);
    state::Check(state::Id::Exit, g_exit_ready);
    Log("system_exit_batch: %s", g_exit_ready ? "engine code verified" : "unavailable (engine code differs or a hook failed)");
}

void Drain() {
    g_mode.store(0);
    for (int i = 0; i < 6000 && g_active.load(); ++i) Sleep(5);
}

void Apply(int exit_batch) {
    if (exit_batch < 0 || exit_batch > 2 || !g_exit_ready) exit_batch = 0;
    static int applied = 0;
    if (exit_batch == applied) return;
    Drain();   // a region keeps the mode it began with
    bool ok = Queue(g_exit_hooks, exit_batch != 0);
    ok = Queue(g_sync_hook, exit_batch || g_ships_timed.load()) && ok;
    ok = Queue(g_shared_hooks, exit_batch || g_crafts_shared) && ok;
    const MH_STATUS s = MH_ApplyQueued();
    if (!ok || s != MH_OK) ::perf::state::Note(::perf::state::Id::Exit, ::perf::state::Level::Locked, "hook_switch");
    else state::Clear(state::Id::Exit);
    if (!ok || s != MH_OK) Log("system view options: a hook could not be switched (%d)", (int)s);
    g_mode.store(ok && s == MH_OK ? exit_batch : 0);
    applied = exit_batch;
}

// They stay on from then on: what the module took over is given back inside the update.
bool ShareCrafts() {
    if (!g_shared_ready) return false;
    if (g_crafts_shared) return true;
    g_crafts_shared = Queue(g_shared_hooks, true) && MH_ApplyQueued() == MH_OK;
    return g_crafts_shared;
}

bool Waits() { return g_sync_hook[0].on && g_shared_hooks[0].on; }
bool ExitBatchOn() { return g_mode.load(std::memory_order_relaxed) != 0; }

void StopCrafts() {
    if (!g_crafts_shared) return;
    if (Queue(g_shared_hooks, false) && MH_ApplyQueued() == MH_OK) g_crafts_shared = false;
    else Log("system view: strike-craft shared hooks could not be disabled");
}

bool ShareShips(ShipsFn wrapper, ShipsFn* inner) {
    if (!g_sync) return false;
    g_ships_wrapper = wrapper;
    *inner = &Sync;
    return true;
}

void ShipsTimer(bool on) {
    g_ships_timed.store(on);
    if (!Queue(g_sync_hook, on || g_mode.load()) || MH_ApplyQueued() != MH_OK) Log("system view: the ship timer could not be switched");
}

std::string Stats(double ms_per_cycle) {
    const Total& t = g_total;
    char buf[320];
    snprintf(buf, sizeof buf,
             "system_exit_batch=%d(regions=%llu ms=%.1f longest=%.1f batched=%llu direct=%llu fallbacks=%llu checked=%llu mismatches=%llu)",
             g_exit_ready ? g_mode.load() : -1, t.regions.load(), t.cycles.load() * ms_per_cycle, t.longest.load() * ms_per_cycle, t.batched.load(),
             t.direct.load(), t.fallbacks.load(), t.checked.load(), t.mismatches.load());
    return buf;
}

}  // namespace perf::view
