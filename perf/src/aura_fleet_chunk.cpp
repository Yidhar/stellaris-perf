#include "perf_state.hpp"
#include "perf_tweaks.hpp"
#include "perf_hooks.hpp"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

#include <algorithm>
#include <mutex>
#include <vector>

// Only SFleetAuraUpdater, never the subsequent per-ship job.
// The game owns every task and both array families, and joins before return.
namespace perf::aura_fleet_chunk {
namespace {
using P = uintptr_t;
using U = uint32_t;
using N = uint64_t;
constexpr int kLimit = 32;
struct Descriptor {
    P scheduler;
    int pool, first, last, tasks, chunk, job;
};
static_assert(sizeof(Descriptor) == sdk::rt::AuraFleet_descBytes &&
    offsetof(Descriptor, pool) == sdk::rt::AuraFleet_pool &&
    offsetof(Descriptor, first) == sdk::rt::AuraFleet_start &&
    offsetof(Descriptor, last) == sdk::rt::AuraFleet_stop &&
    offsetof(Descriptor, tasks) == sdk::rt::CPdxParallelForDescriptor_tasks &&
    offsetof(Descriptor, chunk) == sdk::rt::CPdxParallelForDescriptor_chunk &&
    offsetof(Descriptor, job) == sdk::rt::AuraFleet_job);
using Runner = void (*)(const void*, P, P, P);
Runner original;
P image;
std::atomic<bool> ready{};
bool dispatchMade, auditMade;
std::atomic<int> mode{}, cap{};
std::atomic<bool> disabled{};
std::atomic<N> calls{}, bypass{}, fast{};

template<class T> T get(P p, size_t off = 0) {
    T v;
    std::memcpy(&v, reinterpret_cast<const void*>(p + off), sizeof(v));
    return v;
}
bool same(P rva, size_t size, U expected) {
    U h = 2166136261u;
    for (size_t i = 0; i < size; ++i) h = (h ^ get<uint8_t>(image + rva, i)) * 16777619u;
    return h == expected;
}
bool direct(P site, P dst) {
    return get<uint8_t>(image + site) == 0xe8 &&
           site + sdk::rt::AuraFleet_callSize + get<int32_t>(image + site, 1) == dst;
}
template<class F> bool create(P rva, F detour, F& orig) {
    return MH_CreateHook(reinterpret_cast<void*>(image + rva),
                         reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&orig)) == MH_OK;
}
bool eligible(const Descriptor& d, P sched) {
    // Native CalcNumTasks must already use the full task count. These bounds
    // also leave room for every outstanding atomic claim without overflow.
    return sched && sched == d.scheduler && d.first == 0 && d.pool == sdk::rt::AuraFleet_priority &&
           d.job == 0 && d.tasks >= 2 && d.tasks <= 256 && d.last > 0 && d.last < (1 << 22) &&
           d.chunk > kLimit && d.chunk == d.last / d.tasks &&
           get<int>(sched, sdk::rt::AuraFleet_workers) == d.tasks - 1 &&
           get<uint8_t>(image, sdk::glob::CRandom_Forbidden) != 0 &&
           !get<uint8_t>(image, sdk::glob::AuraFleet_HostilityOverride);
}

// An observed branch is an input to the shadow, NOT a second engine call.
// In particular we never run validity tests, diplomacy, allocation, or
// UpdateFleetAura twice. The game always owns the one real output.
struct Rng {
    U seed, count, system;
    bool operator==(const Rng&) const = default;
};
Rng readRng() {
    return {get<U>(image, sdk::glob::CRandom_seed), get<U>(image, sdk::glob::CRandom_counter),
            get<U>(image, sdk::glob::CSystem_RandomCount)};
}
struct Verification {
    N checked{}, refs{}, nonempty{}, external{}, rng{}, mismatch{};
};
std::atomic<N> native{}, checked{}, refs{}, nonempty{}, external{}, rng{}, mismatch{};
std::mutex switching;
void publish(const Verification& r) {
    checked += r.checked;
    refs += r.refs;
    nonempty += r.nonempty;
    external += r.external;
    mismatch += r.mismatch;
    rng += r.rng;
    if (r.mismatch || r.rng) {
        disabled = true;
        ::perf::state::Note(::perf::state::Id::Aura, ::perf::state::Level::Locked, "verify_or_snapshot");
        Log("aura_fleet_chunk: disabling after checked=%llu mismatch=%llu rng=%llu",
            r.checked, r.mismatch, r.rng);
    }
}

P shipFor(U id) {
    P db = get<P>(image, sdk::glob::TPdxRef_CShip_pDatabase);
    const U index = id & sdk::rt::TPdxRef_index_mask;
    if (!db || index >= get<U>(db, sdk::rt::TPdxRefDatabase_capacity)) return 0;
    P slots = get<P>(db, sdk::rt::TPdxRefDatabase_slots);
    if (!slots) return 0;
    P ship = get<P>(slots, index * sdk::rt::TPdxRefDatabase_slot_size + sdk::rt::TPdxRefDatabase_slot_object);
    return ship && get<U>(ship,sdk::rt::CShip_id) == id ? ship : 0;
}
enum Relation { NeedHostile, NeedAllied, Neutral, Friendly, Enemy };
struct Encounter {
    P ship, controller, other;
    Relation relation;
};
struct Fleet {
    P ptr{}, out{};
    U id{}, total{};
    std::vector<U> lists[3];
    std::vector<Encounter> encounters;
    bool failed{};
    void append(int lane, U ship, U weight) {
        lists[lane].push_back(ship);
        total += weight; // the game's wrapping 32-bit add
    }
    bool snapshot() {
        // The updater starts with fresh lists. Never infer membership from output.
        for (int j=0; j<3; ++j)
            if (get<U>(out + j*sdk::rt::AuraFleet_listBytes, sdk::rt::CPdxArray_count) != 0) return false;
        U size = get<U>(ptr, sdk::rt::AuraFleet_shipCount);
        P ids = get<P>(ptr, sdk::rt::AuraFleet_ships);
        if (size > (1u << 20) || (size && !ids)) return false;
        for (U j=0; j<size; ++j) {
            U ref = get<U>(ids,j*sizeof(U));
            P s = shipFor(ref);
            if (!s) return false; // no assumption about the null object
            U own = get<U>(s, sdk::rt::AuraFleet_auraOwn);
            U allied = get<U>(s, sdk::rt::AuraFleet_auraAllied);
            if (own) append(0,ref,own);
            if (allied) append(1,ref,allied);
        }
        return true;
    }
    bool compare(Verification& row) {
        if (failed || get<U>(ptr,sdk::rt::CFleet_id) != id) return false;
        // Replay each controller lookup and the original hostility/alliance
        // decisions in source order. A hostile or allied system ship is
        // appended even with zero auras of that type.
        for (const auto& e : encounters) {
            U ref = get<U>(e.ship, sdk::rt::CShip_id);
            if (shipFor(ref) != e.ship ||
                std::find(lists[1].begin(),lists[1].end(),ref) != lists[1].end()) return false;
            ++row.external;
            switch (e.relation) {
                case Enemy: append(2,ref,get<U>(e.ship,sdk::rt::AuraFleet_auraHostile)); break;
                case Friendly: append(1,ref,get<U>(e.ship,sdk::rt::AuraFleet_auraAllied)); break;
                case Neutral: break;
                default: return false;
            }
        }
        bool populated = false;
        for (int j=0; j<3; ++j) {
            const auto& want = lists[j];
            P list = out + j*sdk::rt::AuraFleet_listBytes;
            if (get<U>(list,sdk::rt::CPdxArray_count) != want.size()) return false;
            if (!want.empty()) {
                P p = get<P>(list,sdk::rt::CPdxArray_data);
                if (!p || std::memcmp(reinterpret_cast<const void*>(p),want.data(),want.size()*sizeof(U))) return false;
                row.refs += want.size();
                populated = true;
            }
        }
        if (get<U>(out,sdk::rt::AuraFleet_total) != total) return false;
        row.nonempty += populated;
        ++row.checked;
        return true;
    }
};

struct Audit {
    std::vector<Fleet> fleets;
    std::vector<int> byId;
    std::vector<LONG> seen;
    std::atomic<bool> failed{};
    bool prepare(P fun, int n) {
        P source = get<P>(fun);
        P dest = get<P>(fun,sdk::rt::AuraFleet_closureOutput);
        if (!source || !dest || get<int>(source,sdk::rt::CPdxArray_count) != n) return false;
        P items = get<P>(source,sdk::rt::CPdxArray_data), out = get<P>(dest,sdk::rt::CPdxArray_data);
        U size = get<U>(dest,sdk::rt::CPdxArray_count);
        if (!items || !out || size < U(n) || size > (1u<<22)) return false;
        fleets.resize(n);
        seen.resize(n);
        byId.assign(size,-1);
        for (int i=0; i<n; ++i) {
            Fleet& f = fleets[i];
            f.ptr = get<P>(items,i*sizeof(P));
            if (!f.ptr) return false;
            f.id = get<U>(f.ptr,sdk::rt::CFleet_id);
            U key = f.id & sdk::rt::TPdxRef_index_mask;
            if (key >= size || byId[key] != -1) return false;
            byId[key] = i;
            f.out = out + key*sdk::rt::AuraFleet_stride;
            if (!f.snapshot()) return false;
        }
        return true;
    }
    Fleet* claim(P fleet, P out) {
        U key = get<U>(fleet,sdk::rt::CFleet_id) & sdk::rt::TPdxRef_index_mask;
        int i = key < byId.size() ? byId[key] : -1;
        if (i<0 || fleets[i].ptr != fleet || fleets[i].out != out ||
            InterlockedCompareExchange(&seen[i],1,0) != 0) {
            failed = true;
            return nullptr;
        }
        return &fleets[i];
    }
    void compare(Verification& row) {
        constexpr int step = kLimit;
        const int n = static_cast<int>(fleets.size());
        row.mismatch += failed.load();
        // Alternate half-open partition, reverse block order. All writes
        // in this traversal are to the private model, after the real join.
        for (int begin = ((n-1)/step)*step; begin>=0; begin-=step) {
            int end = (std::min)(begin+step,n);
            for (int i=begin; i<end; ++i)
                if (!seen[i] || !fleets[i].compare(row)) ++row.mismatch;
        }
    }
};
std::atomic<Audit*> active{};
thread_local Fleet* current{};
using One = void (*)(P,P);
using Controller = P (*)(P);
using Hostile = bool (*)(P,P);
using Allied = bool (*)(P,P,bool);
One one;
Controller controller;
Hostile hostile;
Allied allied;

void body(P fleet, P out) {
    Audit* a = active.load(std::memory_order_acquire);
    if (!a) return one(fleet,out);
    struct Restore {
        Fleet* last;
        ~Restore() { current = last; }
    } restore{current};
    current = a->claim(fleet,out);
    one(fleet,out);
}
P observeController(P ship) {
    P result = controller(ship);
    if (current && P(_ReturnAddress()) == image + sdk::site::AuraFleet_ControllerCall + sdk::rt::AuraFleet_callSize) {
        try { current->encounters.push_back({ship,result,0,NeedHostile}); }
        catch (...) { current->failed = true; }
    }
    return result;
}
bool observeHostile(P left, P right) {
    bool result = hostile(left,right);
    if (current && P(_ReturnAddress()) == image + sdk::site::AuraFleet_HostileCall + sdk::rt::AuraFleet_callSize) {
        auto& v = current->encounters;
        if (v.empty() || v.back().relation != NeedHostile || v.back().controller != left)
            current->failed = true;
        else {
            v.back().other = right;
            v.back().relation = result ? Enemy : left == right ? Friendly : NeedAllied;
        }
    }
    return result;
}
bool observeAllied(P left, P right, bool include) {
    bool result = allied(left,right,include);
    if (current && P(_ReturnAddress()) == image + sdk::site::AuraFleet_AlliedCall + sdk::rt::AuraFleet_callSize) {
        auto& v = current->encounters;
        if (v.empty() || !include || v.back().relation != NeedAllied ||
            v.back().controller != left || v.back().other != right) current->failed = true;
        else v.back().relation = result ? Friendly : Neutral;
    }
    return result;
}

void verify(const void* raw, int n, P fun, P scheduler, P extra) {
    std::unique_lock<std::mutex> lock(switching,std::try_to_lock);
    if (!lock || mode != 2 || disabled) return original(raw,fun,scheduler,extra);
    Verification row;
    Audit audit;
    bool prepared = false;
    try { prepared = audit.prepare(fun,n); } catch (...) {}
    if (!prepared) {
        ++row.mismatch;
        publish(row);
        return original(raw,fun,scheduler,extra);
    }
    ++native;
    {
        struct Unpublish {
            ~Unpublish() { active.store(nullptr,std::memory_order_release); }
        } unpublish;
        active.store(&audit,std::memory_order_release);
        Rng before = readRng();
        original(raw,fun,scheduler,extra);
        row.rng = !(before == readRng());
    }
    try { audit.compare(row); }
    catch (...) { ++row.mismatch; }
    if (row.checked != U(n) && !row.mismatch) ++row.mismatch;
    publish(row);
}

void dispatch(const void* raw, P fun, P scheduler, P extra) {
    const int m = mode.load(std::memory_order_acquire);
    if (!m || disabled || P(_ReturnAddress()) != image + sdk::site::AuraFleet_RunCall + sdk::rt::AuraFleet_callSize ||
        !OnTickThread() || !raw || !fun)
        return original(raw,fun,scheduler,extra);
    ++calls;
    alignas(16) Descriptor d;
    std::memcpy(&d,raw,sizeof d);
    cap = d.tasks;
    if (!eligible(d,scheduler)) {
        ++bypass;
        return original(raw,fun,scheduler,extra);
    }
    if (m == 2) return verify(raw,d.last,fun,scheduler,extra);
    ++fast;
    d.chunk = kLimit;
    original(&d,fun,scheduler,extra);
}
} // namespace

void Install(P base) {
    image = base;
    ready = same(sdk::fn::AuraFleet_Update,sdk::rt::AuraFleet_Update_bytes,sdk::rt::AuraFleet_Update_fingerprint) &&
            same(sdk::fn::AuraFleet_Run,sdk::rt::AuraFleet_Run_bytes,sdk::rt::AuraFleet_Run_fingerprint) &&
            same(sdk::fn::AuraFleet_Worker,sdk::rt::AuraFleet_Worker_bytes,sdk::rt::AuraFleet_Worker_fingerprint) &&
            same(sdk::fn::AuraFleet_Body,sdk::rt::AuraFleet_Body_bytes,sdk::rt::AuraFleet_Body_fingerprint) &&
            same(sdk::fn::AuraFleet_Hostile,sdk::rt::AuraFleet_Hostile_bytes,sdk::rt::AuraFleet_Hostile_fingerprint) &&
            same(sdk::fn::AuraFleet_Allied,sdk::rt::AuraFleet_Allied_bytes,sdk::rt::AuraFleet_Allied_fingerprint) &&
            same(sdk::fn::AuraFleet_Controller,sdk::rt::AuraFleet_Controller_bytes,sdk::rt::AuraFleet_Controller_fingerprint) &&
            direct(sdk::site::AuraFleet_RunCall,sdk::fn::AuraFleet_Run) &&
            direct(sdk::site::AuraFleet_HostileCall,sdk::fn::AuraFleet_Hostile) &&
            direct(sdk::site::AuraFleet_AlliedCall,sdk::fn::AuraFleet_Allied) &&
            direct(sdk::site::AuraFleet_ControllerCall,sdk::fn::AuraFleet_Controller);
    state::Check(state::Id::Aura, ready.load(), "signature");
    Log("aura_fleet_chunk: fingerprints ready=%d",int(ready.load()));
}

void Apply(int m) {
    constexpr int maxMode = 2;
    // Called only at a quiescent tick boundary. Never wait on a live audit.
    std::unique_lock<std::mutex> lock(switching,std::try_to_lock);
    if (!lock || !ready) return;
    if (m < 0 || m > maxMode || disabled) m = 0;
    int old = mode.load();
    if (m == old) return;
    mode.store(0);
    // Mode 0 never creates a hook. Reserve the four observation
    // trampolines only for verification, never for normal gameplay.
    if (m && !dispatchMade)
        dispatchMade = create(sdk::fn::AuraFleet_Run,dispatch,original);
    if (m == 2 && dispatchMade && !auditMade)
        auditMade = create(sdk::fn::AuraFleet_Body,body,one) &&
                    create(sdk::fn::AuraFleet_Controller,observeController,controller) &&
                    create(sdk::fn::AuraFleet_Hostile,observeHostile,hostile) &&
                    create(sdk::fn::AuraFleet_Allied,observeAllied,allied);
    if ((m && !dispatchMade) || (m == 2 && !auditMade)) {
        disabled = true;
        m = 0;
        ::perf::state::Note(::perf::state::Id::Aura, ::perf::state::Level::Locked, "hook");
        Log("aura_fleet_chunk: hook creation failed, original only");
    }
    bool ok = true;
    auto set = [&](P rva, bool on) {
        auto p = reinterpret_cast<void*>(image + rva);
        ok &= (on ? MH_QueueEnableHook(p) : MH_QueueDisableHook(p)) == MH_OK;
    };
    if (bool(old) != bool(m)) set(sdk::fn::AuraFleet_Run,m != 0);
    if ((old == 2) != (m == 2)) {
        for (auto rva : {sdk::fn::AuraFleet_Body,sdk::fn::AuraFleet_Controller,sdk::fn::AuraFleet_Hostile,sdk::fn::AuraFleet_Allied})
            set(rva,m == 2);
    }
    if (!ok || MH_ApplyQueued() != MH_OK) {
        disabled = true;
        ::perf::state::Note(::perf::state::Id::Aura, ::perf::state::Level::Locked, "transition");
        Log("aura_fleet_chunk: hook transition failed, original only");
        return;
    }
    mode.store(m,std::memory_order_release);
}

std::string Stats(double) {
    std::string out = "aura_fleet_chunk=" + std::to_string(mode.load()) + "(ready=" + std::to_string(ready.load());
    auto add = [&](const char* key, N value) {
        out += " "; out += key; out += "="; out += std::to_string(value);
    };
    add("disabled",disabled);
    add("calls",calls);
    add("bypass",bypass);
    add("native",native);
    add("checked",checked);
    add("refs",refs);
    add("nonempty",nonempty);
    add("external",external);
    add("rng",rng);
    add("mismatch",mismatch);
    add("fast",fast);
    add("cap",cap);
    return out + ")";
}

void Shutdown() { mode.store(0); }
} // namespace perf::aura_fleet_chunk
