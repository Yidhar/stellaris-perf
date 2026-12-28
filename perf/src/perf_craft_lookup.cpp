#include "perf_state.hpp"
#include "perf_craft_lookup.hpp"
#include "perf_craft_table.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include "MinHook.h"

#include <intrin.h>
#include <windows.h>

#include <atomic>
#include <cstdio>

namespace perf::crafts {
namespace {

using Address = uintptr_t;
uintptr_t g_base = 0;
template <typename T>
T& At(Address p, ptrdiff_t offset = 0) { return *(T*)(p + offset); }

struct Total {
    std::atomic<uint64_t> calls{0}, answered{0}, absent{0}, builds{0}, built_entries{0}, build_cycles{0}, cycles{0}, native{0}, busy{0}, stale{0};
    std::atomic<uint64_t> added{0}, returned{0}, checked{0}, native_cycles{0}, mismatches{0};
};
Total g_total;
void Add(std::atomic<uint64_t>& to, uint64_t n) { to.fetch_add(n, std::memory_order_relaxed); }

std::atomic<int> g_mode{0};
bool g_ready = false;
CraftTable g_table;
std::atomic<bool> g_busy{false};
std::atomic<bool> g_reset{true};   // the table missed something: nothing in it counts

// The engine calls all of this from one thread. Should that ever change, nobody waits: who finds the table taken does
// without it, and a change that cannot be noted throws the table away.
struct Hold {
    const bool mine = !g_busy.exchange(true, std::memory_order_acquire);
    Hold() { if (mine && g_reset.exchange(false)) g_table.Invalidate(); }
    ~Hold() { if (mine) g_busy.store(false, std::memory_order_release); }
};

struct List {
    Address manager;
    int size() const { return At<int>(manager, sdk::rt::ViewCrafts_count); }
    Address at(int i) const { return At<Address*>(manager, sdk::rt::ViewCrafts_list)[i]; }
    uint32_t id(int i) const { return At<uint32_t>(at(i), sdk::rt::ViewCraft_id); }
    void ahead(int i) const { if (i < size()) _mm_prefetch((const char*)(at(i) + sdk::rt::ViewCraft_id), _MM_HINT_T0); }
};

// The engine compares objects: the entry whose id leads the database to this craft. That is the entry with the craft's
// own id, provided that this id leads to the craft. Where it does not (or for the database's stand-in object, which
// every dead id leads to), the engine is asked.
bool OwnId(Address craft, uint32_t id) {
    const Address db = At<Address>(g_base + sdk::db::CStrikeCraft);
    const uint32_t slot = id & 0xffffff;
    if (!db || craft == At<Address>(g_base + sdk::glob::View_CraftNull) || slot >= At<uint32_t>(db, sdk::rt::ViewRefDatabase_count)) return false;
    return At<Address>(At<Address>(db, sdk::rt::ViewRefDatabase_entries), slot * sdk::rt::ViewRefDatabase_entrySize + sdk::rt::ViewRefDatabase_object) == craft;
}

Address (*g_find)(Address, Address);
Address Answer(Address manager, Address craft) {
    if (!((char (*)(Address))At<Address>(At<Address>(craft), sizeof(void*)))(craft)) return 0;   // as the engine asks first
    const List list{manager};
    const int n = list.size();
    if (n <= 0) return 0;
    const uint32_t id = At<uint32_t>(craft, sdk::rt::CStrikeCraft_id);
    const Hold hold;
    if (!hold.mine) { Add(g_total.busy, 1); return g_find(manager, craft); }
    if (!OwnId(craft, id)) { Add(g_total.native, 1); return g_find(manager, craft); }
    if (!g_table.Fits(manager, n)) {
        const uint64_t start = __rdtsc();
        g_table.Build(manager, list);
        Add(g_total.builds, 1), Add(g_total.built_entries, n), Add(g_total.build_cycles, __rdtsc() - start);
    }
    const int place = g_table.Find(id);
    if (place < 0) { Add(g_total.absent, 1); return 0; }
    if (list.id(place) != id) {   // cannot be
        Add(g_total.stale, 1);
        g_table.Invalidate();
        return g_find(manager, craft);
    }
    Add(g_total.answered, 1);
    return list.at(place);
}
#ifdef PERF_TRAIL_FAULTS   // a test build only: who asks, and from which threads
std::atomic<uint64_t> g_from[8], g_from_calls[8], g_thread{0}, g_other_threads{0};
void Census(uint64_t from) {
    uint64_t none = 0;
    const uint64_t me = GetCurrentThreadId();
    if (!g_thread.compare_exchange_strong(none, me) && none != me) Add(g_other_threads, 1);
    for (int i = 0; i < 8; ++i) {
        none = 0;
        if (g_from[i].compare_exchange_strong(none, from) || none == from) return Add(g_from_calls[i], 1);
    }
}
std::string CensusLine() {
    std::string s = " census(thread=" + std::to_string(g_thread.load()) + " others=" + std::to_string(g_other_threads.load());
    char buf[64];
    for (int i = 0; i < 8 && g_from[i]; ++i) snprintf(buf, sizeof buf, " %llx=%llu", g_from[i].load(), g_from_calls[i].load()), s += buf;
    return s + ")";
}
#endif

Address FindDetour(Address manager, Address craft) {
#ifdef PERF_TRAIL_FAULTS
    Census((Address)_ReturnAddress() - g_base);
#endif
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (!mode) return g_find(manager, craft);
    const uint64_t start = __rdtsc();
    const Address mine = Answer(manager, craft);
    Add(g_total.calls, 1), Add(g_total.cycles, __rdtsc() - start);
    if (mode != 2) return mine;
    const uint64_t again = __rdtsc();
    const Address theirs = g_find(manager, craft);
    Add(g_total.checked, 1), Add(g_total.native_cycles, __rdtsc() - again);
    if (mine != theirs) {
        if (g_total.mismatches.fetch_add(1) < 5)
            Log("craft_lookup: %p instead of %p for craft %08x, %d on screen", (void*)mine, (void*)theirs,
                At<uint32_t>(craft, sdk::rt::CStrikeCraft_id), List{manager}.size());
    }
    return theirs;
}

void (*g_add)(Address, const uint32_t*, bool);
void AddDetour(Address manager, const uint32_t* id, bool fresh) {
    if (!g_mode.load(std::memory_order_relaxed)) { g_reset.store(true); return g_add(manager, id, fresh); }
    const List list{manager};
    const int before = list.size();
    g_add(manager, id, fresh);
    const Hold hold;
    if (!hold.mine) return g_reset.store(true);
    g_table.Added(manager, before, list);
    Add(g_total.added, 1);
}
void (*g_return)(Address, Address);
void ReturnDetour(Address manager, Address craft) {
    if (!g_mode.load(std::memory_order_relaxed)) { g_reset.store(true); return g_return(manager, craft); }
    const List list{manager};
    const int before = list.size();
    const uint32_t id = At<uint32_t>(craft, sdk::rt::CStrikeCraft_id);
    g_return(manager, craft);
    const Hold hold;
    if (!hold.mine) return g_reset.store(true);
    g_table.Returned(manager, before, id, list);
    Add(g_total.returned, 1);
}

struct Hook { Address rva; void* detour; void** original; };
const Hook kHooks[] = {{sdk::fn::View_CraftAdd, (void*)&AddDetour, (void**)&g_add},
                       {sdk::fn::View_CraftReturned, (void*)&ReturnDetour, (void**)&g_return},
                       {sdk::fn::View_CraftFind, (void*)&FindDetour, (void**)&g_find}};

// What is hooked, and who else changes the list.
const struct { const char* name; Address rva; ptrdiff_t bytes; int64_t fingerprint; } kCode[] = {
    {"CraftFind", sdk::fn::View_CraftFind, sdk::rt::View_CraftFind_bytes, sdk::rt::View_CraftFind_fingerprint},
    {"CraftAdd", sdk::fn::View_CraftAdd, sdk::rt::View_CraftAdd_bytes, sdk::rt::View_CraftAdd_fingerprint},
    {"CraftReturned", sdk::fn::View_CraftReturned, sdk::rt::View_CraftReturned_bytes, sdk::rt::View_CraftReturned_fingerprint},
    {"CraftUpdate", sdk::fn::View_CraftUpdate, sdk::rt::View_CraftUpdate_bytes, sdk::rt::View_CraftUpdate_fingerprint},
    {"CraftCtor", sdk::fn::View_CraftCtor, sdk::rt::View_CraftCtor_bytes, sdk::rt::View_CraftCtor_fingerprint},
    {"MapTeardown", sdk::fn::View_MapTeardown, sdk::rt::View_MapTeardown_bytes, sdk::rt::View_MapTeardown_fingerprint},
};
bool Same() {
    bool same = true;
    for (const auto& c : kCode) {
        uint32_t h = 2166136261u;
        const auto* p = (const uint8_t*)(g_base + c.rva);
        for (ptrdiff_t i = 0; i < c.bytes; ++i) h = (h ^ p[i]) * 16777619u;
        if (h == (uint32_t)c.fingerprint) continue;
        Log("craft lookup: %s differs", c.name);
        same = false;
    }
    return same;
}

}  // namespace

void Install(uintptr_t base) {
    g_base = base;
    g_ready = Same();
    for (const Hook& h : kHooks) g_ready = g_ready && MH_CreateHook((void*)(base + h.rva), h.detour, h.original) == MH_OK;
    state::Check(state::Id::Craft, g_ready);
    Log("craft_lookup: %s", g_ready ? "engine code verified" : "unavailable (engine code differs or a hook failed)");
}

void Apply(int mode) {
    if (mode < 0 || mode > 2 || !g_ready) mode = 0;
    if (mode == g_mode.load()) return;
    if (!mode || !g_mode.load()) {
        g_mode.store(0), g_reset.store(true);
        bool ok = true;
        for (const Hook& h : kHooks) ok = (mode ? MH_QueueEnableHook((void*)(g_base + h.rva)) : MH_QueueDisableHook((void*)(g_base + h.rva))) == MH_OK && ok;
        ok = MH_ApplyQueued() == MH_OK && ok;
        g_reset.store(true);   // the list was not watched until now
        if (!ok) { ::perf::state::Note(::perf::state::Id::Craft, ::perf::state::Level::Locked, "hook_switch"); Log("craft_lookup: a hook could not be switched, left off"); return; }
    }
    state::Clear(state::Id::Craft);
    g_mode.store(mode);
}

std::string Stats(double ms_per_cycle) {
    const Total& t = g_total;
    char buf[480];
    snprintf(buf, sizeof buf,
             "craft_lookup=%d(calls=%llu answered=%llu absent=%llu native=%llu busy=%llu stale=%llu ms=%.1f builds=%llu entries=%llu build_ms=%.1f"
             " added=%llu returned=%llu checked=%llu native_ms=%.1f mismatches=%llu)",
             g_ready ? g_mode.load() : -1, t.calls.load(), t.answered.load(), t.absent.load(), t.native.load(), t.busy.load(), t.stale.load(),
             t.cycles.load() * ms_per_cycle, t.builds.load(), t.built_entries.load(), t.build_cycles.load() * ms_per_cycle, t.added.load(), t.returned.load(),
             t.checked.load(), t.native_cycles.load() * ms_per_cycle, t.mismatches.load());
#ifdef PERF_TRAIL_FAULTS
    return buf + CensusLine();
#else
    return buf;
#endif
}

}  // namespace perf::crafts
