#include "perf_state.hpp"
#include "path_proof.hpp"
#include "proof_edges.hpp"
#include <exception>
#include "perf_ai.hpp"
#include "perf_autodesign.hpp"
#include "fleet_prefix.hpp"
#include "perf_gateway.hpp"
#include "gateway_index.hpp"
#include "border_prefix.hpp"
#include "gateway_rows.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <share.h>

namespace perf::gateway {
namespace {
using u = uint64_t;
using Id = uint32_t;
using Counter = std::atomic<u>;
using Ptr = void*;
using Contains = bool (*)(const void*, const Id*);
using CountrySearch = Ptr (*)(Ptr, Ptr, Ptr, Ptr, Ptr*, Ptr, Ptr);
using FleetSearch = Ptr (*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr*);
using CountryFinish = Ptr (*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr);
using CacheEmplace = Ptr (*)(Ptr, Ptr, Id, const u*, Ptr);
using FleetFinish = const void* (*)(Ptr, Ptr, Ptr);
using Query = Ptr (*)(Ptr, Ptr, Ptr, Ptr);
using Pair = void (*)(Ptr, Ptr, Ptr, Ptr);
using Recalc = void (*)(Ptr);
// The Windows callers may leave the last (unused) byte uninitialized.
// Forward the raw register byte, never interpret it as a C++ bool.
using CalcBorders = void (*)(Ptr, bool, bool, uint8_t);
using Between = int (*)(Ptr, Ptr);
CountrySearch country_search;
FleetSearch fleet_search;
CountryFinish country_finish;
CacheEmplace cache_emplace;
FleetFinish fleet_finish;
Contains contains;
Query query;
Pair pair_fn;
Recalc recalc;
CalcBorders borders;
Between between;
uintptr_t image;
bool installed;
bool sources_installed;
std::atomic<int> source_mode{0};
struct SourceStats {
    Counter batches{}, batch_ticks{}, pairs{}, requests{}, ticks{}, hits{}, builds{}, rejected{};
    Counter checked{}, mismatch{}, skipped{}, writes{}, observed{}, bad_writes{}, negative{};
};
SourceStats totals[3];
std::atomic<int> batch_mode{-1};
std::atomic<int> mode{0}, profile{0}, phase{0}, loading{0};
std::atomic<unsigned> running{0};
u frequency;
constexpr int bins = 28;
struct Timings {
    Counter n{}, ticks{}, main{}, main_ticks{}, hit{}, fallback{}, hist[bins]{};
    Counter checked{}, mismatch{}, failed{}, skip{}, max_ticks{};
};
Timings stats[2][3]; // distance / fleet, off / on / verify (first timed path only)
Counter verify_first[2][2]{}, first_ticks[2][2]{};
Counter load_calls{}, load_ticks{}, pair_calls{}, query_calls{}, pair_queries{}, pair_misses{};
std::wstring dir;

template<typename T> __forceinline T read(const void* p, ptrdiff_t off) {
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
    return v;
}
inline u now() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
Id id(Ptr p, ptrdiff_t off) { return p ? read<Id>(p, off) : UINT32_MAX; }

struct Search {
    Ranks links, usable;
    u hit, fallback;
    void start() {
        links.reset();
        usable.reset();
        hit = fallback = 0;
    }
};
thread_local Search scratch{};
thread_local Search* current;
thread_local unsigned depth;
thread_local bool optimized_first;
thread_local border::Prefix prefix{};
thread_local int pair_mode=-1;
struct Ask {
    Ptr owner, source, target;
    bool negative=false, seen=false, bad=false;
    border::Write expected{};
};
thread_local Ask* asking;
struct Reuse {
    int arm;
    Ptr a,b,owner,table,guard;
    bool capture=false, hit=false, built=false, rejected=false;
};
thread_local Reuse* reuse;

// Certificate lifetime: a border pair, or a single standalone country query.
// Dominance lifetime is always one real, non-shadowed search frontier.
using CollectFn=void (*)(Ptr);
using AppendFn=void (*)(Ptr,int,const Id*,int);
CollectFn collect_native;
AppendFn append_native;
std::atomic<int> prune_mode{0};
bool prune_installed;
struct RowStats {
    Counter requests{},ticks{},tested{},kept{},dropped{},ids{},ties{},fail{},verified{},bad{},writes{},observed{},skip{},negative{};
};
RowStats row_stats[3];

struct Certificate {
    rows::Clique clique;
    Ptr type;
    int64_t cost;
    bool attempted, valid;
    void clear() noexcept { attempted=valid=false; }
    static Ptr resolve(Ptr db,Id key) {
        const Id at=key & sdk::rt::TPdxRef_index_mask;
        if (at>=read<Id>(db,sdk::rt::TPdxRefDatabase_capacity)) return nullptr;
        const auto slots=read<Ptr>(db,sdk::rt::TPdxRefDatabase_slots);
        if (!slots) return nullptr;
        auto* p=read<Ptr>(slots,at*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object);
        return p && id(p,sdk::rt::CBypass_id)==key ? p : nullptr;
    }
    static bool ordinary(Ptr k) {
        // Require a small, exact key; no prefix matching or localized strings.
        return k && read<size_t>(k,sdk::rt::GateType_capacity)<sdk::rt::GateType_inline &&
               !memcmp((const uint8_t*)k+sdk::rt::GateType_key,"gateway",sizeof("gateway"));
    }
    bool prove(Ptr k, Id key, const Id* values, unsigned n) {
        attempted=true;
        type=k;
        const auto a=read<int>(k,sdk::rt::GateType_time_a),b=read<int>(k,sdk::rt::GateType_time_b);
        if (a<0 || b<0 || int64_t(a)+b>=INT32_MAX) return false;
        cost=(int64_t(a)+b+1)*sdk::rt::GateType_scale;
        if (!clique.seed(key,values,n)) return false;
        const auto db=read<Ptr>((Ptr)image,sdk::glob::TPdxRef_CBypass_pDatabase);
        if (!db) return false;
        for (unsigned i=0;i<clique.size;++i) {
            auto p=resolve(db,clique.ids[i]);
            if (!p || read<Ptr>(p,sdk::ent::CBypass::type)!=type ||
                read<uint8_t>(p,sdk::ent::CBypass::active)!=1) return false;
            const auto* row=(const uint8_t*)p+sdk::ent::CBypass::active_connections;
            if (!clique.matches(i,read<const Id*>(row,sdk::rt::BypassIds_data),read<Id>(row,sdk::rt::BypassIds_count)))
                return false;
        }
        valid=true;
        return true;
    }
};
thread_local Certificate cert{};
struct Frontier {
    Ptr owner;
    rows::Best best;
    const border::Node* node;
    unsigned hops;
    bool publish;
    u tested,kept,dropped,ids,ties,fail;
    bool skip(Ptr bypass, const Id* values,int n) {
        ++tested;
        if (!owner || !node || n<=0 || !bypass || !values ||
            read<uint8_t>(bypass,sdk::ent::CBypass::active)!=1) return false;
        const auto k=read<Ptr>(bypass,sdk::ent::CBypass::type);
        if (cert.attempted ? k!=cert.type : !Certificate::ordinary(k)) return false;
        const Id key=id(bypass,sdk::rt::CBypass_id);
        const auto* allowed=(const uint8_t*)owner+sdk::ent::CCountry::usable_bypasses;
        if (!contains(allowed,&key)) return false;
        if (!cert.attempted && !cert.prove(k,key,values,unsigned(n))) { ++fail;return false; }
        if (!cert.valid || unsigned(n)!=cert.clique.size-1 || !cert.clique.member(key)) return false;
        const auto g=node->cost;
        if (g<0 || g>INT64_MAX-cert.cost) return false;
        // Hops matter on ties. Don't count them for a strictly worse distance.
        if (best.ready && g>best.distance) { ++dropped; ids+=n; return true; }
        unsigned h=0;
        for (auto* p=node->prev;p;p=p->prev)
            if (++h>border::Prefix::capacity) return false;
        if (best.dominates(g,h)) { ++dropped;ids+=n;return true; }
        if (best.ready && g==best.distance) ++ties;
        ++kept;
        publish=true;
        hops=h;
        return false;
    }
};
thread_local Frontier* frontier;
extern "C" {
    void GatewayCollectSite();
    void GatewayAppendSite();
    void* GatewayCollectNext;
    void* GatewayAppendNext;
    void GatewayCollect(Ptr system,const border::Node* node) {
        auto* f=frontier;
        if (!f || f->node || !node || node->system!=system) {
            frontier=nullptr;
            collect_native(system);
            frontier=f;
            return;
        }
        f->node=node; f->publish=false;
        collect_native(system);
        // No second build occurs until every candidate in this one has been
        // processed. Even co-located ordinary rows keep their original order.
        if (f->publish) f->best={node->cost,f->hops,true};
        f->node=nullptr;
    }
    void GatewayAppend(Ptr array,int idx,const Id* data,int n,Ptr bypass) {
        if (!frontier || !frontier->skip(bypass,data,n)) append_native(array,idx,data,n);
    }
}
inline unsigned slot(Ptr system) {
    return id(system,sdk::rt::CGalacticObject_id) & sdk::rt::AStarSystem_index_mask;
}

struct Step {
    Id system, method;
    int64_t cost;
    bool operator==(const Step&) const = default;
};
struct Solution {
    std::vector<Step> steps;
    bool reached = false, unavailable = false;
    void take(const void* node) noexcept {
        reached = true;
        try {
            for (; node; node = read<Ptr>(node, sdk::rt::AStarNode_prev)) {
                steps.push_back({id(read<Ptr>(node, sdk::rt::AStarNode_system), sdk::rt::CGalacticObject_id),
                                 read<Id>(node, sdk::rt::AStarNode_method), read<int64_t>(node, sdk::rt::AStarNode_cost)});
            }
        } catch (...) {
            unavailable = true;  // never report a partial comparison as a pass
        }
    }
};
struct Verification {
    bool fleet, shadow;
    bool time_first = true;
    u end = 0;
    Solution ref, candidate;
    bool bad_write=false;
    size_t wi=0,wj=0;
    u writes=0;
    border::Write unexpected{};
    Ptr cache=nullptr;
    // Check real native map mutations as an ordered subsequence of the
    // logical writes. A present key is skipped by the engine under its lock.
    void observed(Ptr table, const border::Write& actual) noexcept {
        ++writes;
        while (wi && !bad_write && table==cache) {
            auto value=border::writeOf(ref.steps,wi,wj);
            if (wj) --wj;
            else { --wi; wj=wi?wi-1:0; }
            if (value==actual) return;
        }
        bad_write=true;unexpected=actual;
    }
    Solution& selected() { return shadow ? candidate : ref; }
};
thread_local Verification* verification;
#include "military_border.hpp"
#include "star_sources.hpp"

// Only this finalizer publishes country-cache subpaths. Both passes run the
// actual search. The trial materializes its sequence in private memory instead
// of appending it to the engine's list or modifying the shared distance cache.
extern "C" void GatewayDistanceEntry();
static Ptr shadowDistance(Verification& v,Ptr result,Ptr node) {
    if (v.time_first) v.end=now();
    auto& sol=v.candidate;
    sol.take(node);
    const auto cost=read<int64_t>(node,sdk::rt::AStarNode_cost);
    const auto hops=static_cast<uint16_t>(sol.steps.size()-1);
    memcpy(static_cast<uint8_t*>(result)+sdk::rt::SDistanceJumpInfo_cost,&cost,sizeof cost);
    memcpy(static_cast<uint8_t*>(result)+sdk::rt::SDistanceJumpInfo_jumps,&hops,sizeof hops);
    return result;
}
extern "C" Ptr GatewayFinishDistance(Ptr result, Ptr node, Ptr arg, Ptr path, Ptr unused, Ptr cache, Ptr lock,
                                     Ptr nodes,const uint8_t* flags,unsigned count,uintptr_t ret) {
    if (ret==image+sdk::site::StarRoute_Materialize+sdk::rt::FleetSource_callSize && star::job)
        star::Finish(result,node,path,cache,lock,nodes,flags,count);
    if (ret!=image+sdk::site::CountryBypass_Materialize+5)
        return country_finish(result,node,arg,path,unused,cache,lock);
    auto* v = verification;
    if (military::active && depth==1)
        military::active->finish(path,node,cache,lock,nodes,flags,count);
    if (reuse && reuse->capture && depth==1 && cache==reuse->table && lock==reuse->guard) {
        reuse->built=prefix.take(nodes,flags,count,node,slot(reuse->a),slot(reuse->b),
                                reuse->a,reuse->b,reuse->owner,cache,lock);
        reuse->rejected=!reuse->built;
    }
    if (v && !v->fleet) {
        if (v->shadow) return shadowDistance(*v,result,node);
        if (v->time_first) v->end=now();
        v->ref.take(node);
        if (!v->ref.unavailable && !v->ref.steps.empty()) {
            v->wi=v->ref.steps.size()-1;
            v->wj=v->wi?v->wi-1:0;
            v->cache=cache;
        }
    }
    return country_finish(result, node, arg, path, unused, cache, lock);
}
Ptr ObserveWrite(Ptr table, Ptr result, Id hash, const u* key, Ptr value) {
    const auto site=(uintptr_t)_ReturnAddress()-image;
    if (star::batch && star::batch->arm==2)star::Observe(site,table,key,value);
    if ((verification && !verification->fleet && !verification->shadow &&
         site==sdk::site::BorderBypass_Insert+5) ||
        (asking && asking->negative && site==sdk::site::BorderBypass_NoPath+5)) {
        const border::Write wr{*key,read<u>(value,sdk::rt::SDistanceJumpInfo_cost),
                               read<uint16_t>(value,sdk::rt::SDistanceJumpInfo_jumps)};
        if (site==sdk::site::BorderBypass_Insert+5) verification->observed(table,wr);
        else {
            asking->bad=asking->seen || asking->expected!=wr;
            asking->seen=true;
        }
    }
    return cache_emplace(table,result,hash,key,value);
}
#include "perf_fleet_sources.hpp"
#include "failed_path.hpp"
const void* FinishFleet(Ptr node, Ptr arg, Ptr path) {
    sources::Finish(uintptr_t(node),uintptr_t(path),uintptr_t(_ReturnAddress()));
    auto* v = verification;
    if (v && v->fleet && (uintptr_t)_ReturnAddress() == image + sdk::site::FleetBypass_Materialize + 5) {
        if (v->time_first) v->end=now();
        v->selected().take(node);
        if (v->shadow) return static_cast<uint8_t*>(node) + sdk::rt::AStarNode_cost;
    }
    return fleet_finish(node, arg, path);
}

struct Request {
    Ptr from, to, path, country, data, cache, lock;
    uintptr_t caller;
};
void report(const Request& q, const Verification& v, const void* orig, const void* trial) {
    auto* f = _wfsopen((dir + L"\\gateway_mismatches.txt").c_str(), L"a", _SH_DENYNO);
    if (!f) { Log("gateway verify: mismatch; could not open diagnostic file"); return; }
    fprintf(f, "request kernel=%s tid=%lu generation=%llu caller=%llx from=%u to=%u country=%u "
            "from_ptr=%p to_ptr=%p path=%p owner=%p data=%p cache=%p lock=%p\n",
            v.fleet ? "fleet" : "country", GetCurrentThreadId(), (unsigned long long)Generation(),
            (unsigned long long)q.caller, id(q.from, sdk::rt::CGalacticObject_id), id(q.to, sdk::rt::CGalacticObject_id),
            id(q.country, sdk::rt::CCountry_id), q.from, q.to, q.path, q.country, q.data, q.cache, q.lock);
    if (v.fleet && q.data) {
        fprintf(f, "SFleetPathfindData=");
        for (ptrdiff_t i = 0; i < sdk::rt::SFleetPathfindData_bytes; ++i) fprintf(f,"%02x",read<uint8_t>(q.data,i));
        fputc('\n', f);
    }
    for (int k = 0; k < 2; ++k) {
        const auto& s = k ? v.candidate : v.ref;
        const auto* r = k ? trial : orig;
        fprintf(f, "%s cost=%lld hops=%u reached=%d path(goal to start):", k ? "candidate" : "engine",
                (long long)read<int64_t>(r,sdk::rt::SDistanceJumpInfo_cost),
                v.fleet ? 0u : (unsigned)read<uint16_t>(r,sdk::rt::SDistanceJumpInfo_jumps), (int)s.reached);
        for (auto& step : s.steps) fprintf(f," %u:%u:%lld", step.system,step.method,(long long)step.cost);
        fputc('\n',f);
    }
    if (v.bad_write) fprintf(f,"unexpected cache write: key=%llu cost=%llu hops=%u\n",
                              v.unexpected.key,v.unexpected.cost,(unsigned)v.unexpected.hops);
    fclose(f);
}

void record(Timings& s, u dt) {
    s.n.fetch_add(1,std::memory_order_relaxed);
    s.ticks.fetch_add(dt,std::memory_order_relaxed);
    if (OnTickThread()) {
        s.main.fetch_add(1,std::memory_order_relaxed);
        s.main_ticks.fetch_add(dt,std::memory_order_relaxed);
    }
    auto high = s.max_ticks.load(std::memory_order_relaxed);
    while (dt > high && !s.max_ticks.compare_exchange_weak(high,dt,std::memory_order_relaxed)) {}
    unsigned long bin = 0;
    if (dt) _BitScanReverse64(&bin,dt);
    s.hist[bin >= bins ? bins-1 : bin].fetch_add(1,std::memory_order_relaxed);
}

// Binary records only during an explicitly requested border trace. Never share
// a search answer between threads. Pair numbers serve only to join observations.
struct Row {
    u stamp, pair;
    Id event, date, tid, stage, country, a, b, caller, batch, duration;
};
static_assert(sizeof(Row)==56);
std::atomic<Id> batch{}, sequence{};
thread_local u pair_id;
thread_local bool* cache_miss;
FILE* file;
SRWLOCK trace_lock = SRWLOCK_INIT;
Counter trace_rows{}, lost{};
void emit(Id event, Id owner, Id a, Id b, Id caller, u dt=0) {
    if (trace_rows.load(std::memory_order_relaxed) >= 8000000) { ++lost; return; }
    Ptr state = *reinterpret_cast<Ptr*>(image + sdk::glob::g_CurrentGameState);
    const Id date = state ? read<Id>(state,sdk::rt::CGameState_date_hours) : 0;
    Row r{now(),pair_id,event,date,GetCurrentThreadId(),loading.load() ? 100u : (Id)phase.load(),owner,a,b,caller,
          batch.load(std::memory_order_relaxed),static_cast<Id>(dt>UINT32_MAX ? UINT32_MAX : dt)};
    AcquireSRWLockExclusive(&trace_lock);
    if (file && fwrite(&r,sizeof r,1,file)==1) ++trace_rows;
    else ++lost;
    ReleaseSRWLockExclusive(&trace_lock);
}
void Recalculate(Ptr state) {
    const auto start = now();
    ++loading;
    recalc(state);
    --loading;
    load_ticks.fetch_add(now()-start);
    ++load_calls;
}
void BorderPair(Ptr a, Ptr b, Ptr first, Ptr second) {
    const int level=profile.load(std::memory_order_relaxed);
    const int arm=batch_mode.load(std::memory_order_relaxed);
    if (arm<0 && level!=2) return pair_fn(a,b,first,second);
    const int old=pair_mode;
    pair_mode=old<0?arm:-1;
    prefix.clear();
    cert.clear();
    if (arm>=0 && (level || arm==2)) ++totals[arm].pairs;
    const u prior=pair_id;
    if (level==2) {
        pair_id=++pair_calls;
        emit(1,UINT32_MAX,id(a,sdk::rt::CCountry_id),id(b,sdk::rt::CCountry_id),
             static_cast<Id>((uintptr_t)_ReturnAddress()-image));
    }
    pair_fn(a,b,first,second);
    prefix.clear();
    cert.clear();
    pair_mode=old;
    pair_id=prior;
}
void BorderBatch(Ptr state, bool force, bool initial, uint8_t unused) {
    const int level=profile.load(std::memory_order_relaxed);
    const int arm=source_mode.load();
    if (!level && !arm) return borders(state,force,initial,unused);
    const int old=batch_mode.exchange(arm);
    const Id prior=level==2?batch.exchange(++sequence):0;
    const auto caller=static_cast<Id>((uintptr_t)_ReturnAddress()-image);
    if (level==2) emit(4,force,initial,unused,caller);
    const bool timed=level || arm==2;
    const auto start=timed?now():0;
    borders(state,force,initial,unused);
    const auto dt=timed?now()-start:0;
    batch_mode.store(old);
    if (timed) { ++totals[arm].batches; totals[arm].batch_ticks.fetch_add(dt); }
    if (level==2) {
        emit(5,force,initial,unused,caller,dt);
        batch.store(prior);
    }
}
int DirectPair(Ptr a, Ptr b) {
    if (profile.load(std::memory_order_relaxed)!=2) return between(a,b);
    const u prior=pair_id;
    pair_id=++pair_calls;
    emit(6,UINT32_MAX,id(a,sdk::rt::CCountry_id),id(b,sdk::rt::CCountry_id),
         static_cast<Id>((uintptr_t)_ReturnAddress()-image));
    int r=between(a,b);
    pair_id=prior;
    return r;
}
Ptr Distance(Ptr country, Ptr result, Ptr from, Ptr to) {
    const bool trace=profile.load(std::memory_order_relaxed)==2;
    const auto caller=(uintptr_t)_ReturnAddress()-image;
    const bool eligible=((pair_mode>=0 && caller==sdk::site::BorderBypass_Query+5) ||
                         prune_mode.load(std::memory_order_relaxed)==2) && !asking;
    if (!eligible && !trace && !asking) return query(country,result,from,to);
    Ask a{country,from,to};
    auto* prev=asking;
    asking=eligible?&a:nullptr;
    bool miss=false;
    auto old=cache_miss;
    cache_miss=trace?&miss:nullptr;
    const auto start=trace?now():0;
    Ptr r=query(country,result,from,to);
    const auto duration=trace?now()-start:0;
    cache_miss=old;
    asking=prev;
    if (a.negative) {
        const bool row_check=prune_mode.load()==2;
        if (row_check) ++row_stats[2].negative;
        if (pair_mode==2) ++totals[2].negative;
        if (!a.seen || a.bad) {
            if (row_check) ++row_stats[2].bad;
            if (pair_mode==2) {++totals[2].bad_writes; ++totals[2].mismatch;}
            Log("border_sources negative write mismatch: owner=%u from=%u to=%u seen=%d bad=%d",
                id(country,sdk::rt::CCountry_id),id(from,sdk::rt::CGalacticObject_id),
                id(to,sdk::rt::CGalacticObject_id),int(a.seen),int(a.bad));
        }
    }
    if (!trace) return r;
    ++query_calls;
    if (pair_id) {
        ++pair_queries;
        if (miss) ++pair_misses;
    }
    if (pair_id || miss)
        emit(miss?3:2,id(country,sdk::rt::CCountry_id),id(from,sdk::rt::CGalacticObject_id),
             id(to,sdk::rt::CGalacticObject_id),static_cast<Id>((uintptr_t)_ReturnAddress()-image),duration);
    return r;
}

template<bool Fleet, class Run>
Ptr measure(Ptr result, const Request& q, Run run, Reuse* plan=nullptr) {
    running.fetch_add(1);
    const int prune=Fleet?0:prune_mode.load(std::memory_order_relaxed);
    const int m=(plan && plan->arm==2) || prune==2 ? 2 : mode.load();
    const bool clock=profile.load(std::memory_order_relaxed)!=0 || m==2;
    if (!m && !clock && !depth && !plan && !prune) {
        Ptr ret=run(result);
        --running;
        return ret;
    }
    if (depth) {
        // Re-entry must not inherit the outer verifier or its active row.
        auto* old=current;auto* v=verification;auto* outer=frontier;
        current=nullptr;verification=nullptr;frontier=nullptr;
        Ptr ret=run(result);
        current=old;verification=v;frontier=outer;
        --running;
        return ret;
    }
    ++depth;
    Frontier visit{};
    visit.owner=q.country;
    if (prune && !plan) cert.clear();
    auto indexed=[&](Ptr buffer) {
        if (prune) frontier=&visit;
        Ptr p=run(buffer);
        frontier=nullptr;
        return p;
    };
    auto& s=stats[Fleet][m];
    Ptr ret=nullptr;
    u dt=0;
    if (m!=2) {
        const u start=clock?now():0;
        if (m) { scratch.start();current=&scratch; }
        ret=indexed(result);
        current=nullptr;
        if (clock) dt=now()-start;
    } else {
        Verification v{Fleet,false};
        verification=&v;
        alignas(16) uint8_t trial[16]{};
        const bool first=optimized_first=!optimized_first;
        Ptr test=nullptr;
        for (int k=0;k<2;++k) {
            v.shadow=k==0?first:!first;
            auto start=k==0?now():0;
            if (v.shadow) {
                scratch.start();
                current=&scratch;
                test=indexed(trial);
            } else ret=run(result);
            current=nullptr;
            // Stop the first timer before either writer. The trial must not
            // get a fictitious advantage from not committing cache subpaths.
            if (k==0) {
                dt=(v.end?v.end:now())-start;
                v.time_first=false;
            }
        }
        verification=nullptr;
        ++verify_first[Fleet][first];
        first_ticks[Fleet][first].fetch_add(dt,std::memory_order_relaxed);
        if (v.ref.unavailable||v.candidate.unavailable) {
            ++s.skip;
            if (prune==2) ++row_stats[2].skip;
            if (plan) ++totals[plan->arm].skipped;
        }
        else {
            ++s.checked;
            if (!v.ref.reached) ++s.failed;
            if (prune==2) {
                auto& z=row_stats[2]; ++z.verified;
                const auto n=v.ref.steps.size();
                z.writes.fetch_add(n?n*(n-1)/2:0);
                z.observed.fetch_add(v.writes);
                if (!border::sameWrites(v.ref.steps,v.candidate.steps)) v.bad_write=true;
            }
            if (!v.ref.reached && asking && (prune==2 || (plan && plan->arm==2))) {
                asking->negative=true;
                asking->expected={border::pairKey(id(q.from,sdk::rt::CGalacticObject_id),
                                                   id(q.to,sdk::rt::CGalacticObject_id)),
                    read<u>(trial,sdk::rt::SDistanceJumpInfo_cost),
                    read<uint16_t>(trial,sdk::rt::SDistanceJumpInfo_jumps)};
            }
            if (plan) {
                auto& work=totals[plan->arm];
                ++work.checked;
                const size_t n=v.ref.steps.size();
                work.writes.fetch_add(n?n*(n-1)/2:0);
                work.observed.fetch_add(v.writes);
                if (!border::sameWrites(v.ref.steps,v.candidate.steps)) v.bad_write=true;
                if (v.bad_write) ++work.bad_writes;
            }
            if (ret!=result || test!=trial || v.ref.reached!=v.candidate.reached ||
                read<int64_t>(result,sdk::rt::SDistanceJumpInfo_cost)!=read<int64_t>(trial,sdk::rt::SDistanceJumpInfo_cost) ||
                (!Fleet && read<uint16_t>(result,sdk::rt::SDistanceJumpInfo_jumps)!=read<uint16_t>(trial,sdk::rt::SDistanceJumpInfo_jumps)) ||
                v.bad_write || v.ref.steps!=v.candidate.steps) {
                ++s.mismatch;
                if (prune==2) ++row_stats[2].bad;
                if (plan) ++totals[plan->arm].mismatch;
                report(q,v,result,trial);
            }
        }
    }
    if (clock) {
        record(s,dt);
        if constexpr (!Fleet) {
            auto& z=row_stats[prune];
            ++z.requests;
            z.ticks.fetch_add(dt,std::memory_order_relaxed);
            if (prune) {
                z.tested+=visit.tested;z.kept+=visit.kept;z.dropped+=visit.dropped;
                z.ids+=visit.ids;z.ties+=visit.ties;z.fail+=visit.fail;
            }
        }
        if (plan) {
            auto& work=totals[plan->arm];
            ++work.requests;
            work.ticks.fetch_add(dt,std::memory_order_relaxed);
            if (plan->hit) ++work.hits;
            if (plan->built) ++work.builds;
            if (plan->rejected) ++work.rejected;
        }
        if (m) {
            s.hit.fetch_add(scratch.hit,std::memory_order_relaxed);
            s.fallback.fetch_add(scratch.fallback,std::memory_order_relaxed);
        }
    }
    running.fetch_sub(1,std::memory_order_relaxed);
    --depth;
    return ret;
}
#include "military_run.hpp"
Ptr SearchCountry(Ptr result, Ptr a, Ptr b, Ptr path, Ptr* owner, Ptr cache, Ptr lock) {
    if (cache_miss) *cache_miss=true;
    const Request request{a,b,path,owner?*owner:nullptr,nullptr,cache,lock,(uintptr_t)_ReturnAddress()-image};
    if (sources::week && sources::week->route) {
        return military::run(result,request,owner,[&](){
            return measure<false>(result,request,[&](Ptr r) {return country_search(r,a,b,path,owner,cache,lock);});
        });
    }
    if (!asking || depth || pair_mode<0 || request.caller!=sdk::site::BorderBypass_Miss+5 ||
        asking->owner!=request.country || asking->source!=a || asking->target!=b ||
        !request.country || !a || !b || !cache || !lock || !path || a==b) {
        return measure<false>(result,request,[&](Ptr r) { return country_search(r,a,b,path,owner,cache,lock); });
    }
    Reuse task{pair_mode,a,b,request.country,cache,lock};
    auto* prior=reuse;
    reuse=&task;
    Ptr answer=measure<false>(result,request,[&](Ptr r) {
        if (!task.arm || (verification && !verification->shadow))
            return country_search(r,a,b,path,owner,cache,lock);
        if (!prefix.matches(a,task.owner,cache,lock)) prefix.clear();
        if (auto* node=prefix.lookup(slot(b),b)) {
            task.hit=true;
            if (verification) return shadowDistance(*verification,r,node);
            // Only slots 1,2,4,6,7 are used by the validated country writer.
            // Always let it emit the normal path, lock and cache operations.
            return country_finish(r,node,b,path,task.owner,cache,lock);
        }
        task.capture=true;
        Ptr out=country_search(r,a,b,path,owner,cache,lock);
        task.capture=false;
        return out;
    },&task);
    reuse=prior;
    return answer;
}
Ptr SearchFleet(Ptr result, Ptr a, Ptr b, Ptr path, Ptr data, Ptr* owner) {
    const Request request{a,b,path,owner?*owner:nullptr,data,nullptr,nullptr,(uintptr_t)_ReturnAddress()-image};
    auto run=[&](){return measure<true>(result,request,[&](Ptr r){return fleet_search(r,a,b,path,data,owner);});};
    if (failed_path::can(request.caller)) return failed_path::kernel(result,a,b,path,data,owner,run);
    return sources::RequestPath(request.caller+image,result,a,b,path,data,owner,run);
}

template<bool Use>
__forceinline bool member(const void* set, const Id* key) noexcept {
    auto* active=current;
    if (active) {
        const int ans=(Use?active->usable:active->links).test(
            read<const Id*>(set,sdk::rt::BypassIds_data),read<Id>(set,sdk::rt::BypassIds_count),*key);
        if (ans>=0) { ++active->hit; return ans!=0; }
        ++active->fallback;
    }
    return contains(set,key);
}
} // namespace

extern "C" {
void GatewaySite0();
void GatewaySite3();
void* GatewayContinue0;
void* GatewayContinue2;
void* GatewayContinue3;
bool GatewayLinked(const void* set, const Id* key) noexcept { return member<false>(set,key); }
uint8_t GatewayCountry(const void* set, const Id* target, const void* source, Ptr* owner) noexcept {
    if (!current) return static_cast<uint8_t>(2 + contains(set,target));
    // Only the three pure membership tests are fused. Failure still advances
    // to the next source; success still returns through the engine's branch.
    if (!member<false>(set,target)) return 0;
    const auto* available = static_cast<uint8_t*>(*owner) + sdk::ent::CCountry::usable_bypasses;
    const Id origin = read<Id>(source,sdk::rt::CBypass_id);
    return member<true>(available,&origin) && member<true>(available,target);
}
}

int SetStage(int stage) { return phase.exchange(stage,std::memory_order_relaxed); }

void Install(uintptr_t base) {
    struct Audit {
        ~Audit() {
            state::Check(state::Id::Gateway, installed);
            state::Check(state::Id::FailedPath, installed, "gateway_hook");
            state::Check(state::Id::Border, sources_installed);
            state::Check(state::Id::StarSources, star::ready,
                !star::armed ? "not_prepared" : !installed ? "gateway_hook" :
                !sources_installed ? "border_hooks" : "hook_or_layout");
            // Military has no independent installer: Border and FleetSources
            // cover both hooks, including the shared WeekEntry rejection.
            state::Check(state::Id::Prune, prune_installed);
            // A failed gateway install returns before sources::Install. Both
            // fleet options need its entry points, not the border/prune hooks.
            state::Check(state::Id::FleetSources, sources::ready,
                !sources::armed ? "not_prepared" : !installed ? "gateway_hook" : "hook_or_layout");
            state::Check(state::Id::BypassAccess, sources::accessReady,
                !sources::enableAccess ? "not_prepared" : !installed ? "gateway_hook" :
                !sources::ready ? "fleet_hooks" : "hook_or_layout");
            state::BypassProof(sources::accessReady, sources::pure::pairedReady, sources::pure::closedReady);
        }
    } audit;
    image=base;
    dir=LogDirectory();
    LARGE_INTEGER q{};
    QueryPerformanceFrequency(&q);
    frequency=q.QuadPart;
    contains=reinterpret_cast<Contains>(base+sdk::fn::BypassIds_Contains);
    struct Hook { uintptr_t rva; Ptr detour; Ptr* orig; const char* bytes; size_t n; };
    const Hook hooks[]={
        {sdk::fn::CountryBypass_Search,(Ptr)SearchCountry,(Ptr*)&country_search,"\x4c\x89\x4c\x24\x20\x4c\x89\x44\x24\x18",10},
        {sdk::fn::FleetBypass_Search,(Ptr)SearchFleet,(Ptr*)&fleet_search,"\x4c\x89\x4c\x24\x20\x4c\x89\x44\x24\x18",10},
        {sdk::fn::CountryBypass_Finish,(Ptr)GatewayDistanceEntry,(Ptr*)&country_finish,"\x4c\x89\x44\x24\x18\x48\x89\x54\x24\x10",10},
        {sdk::fn::FleetBypass_Finish,(Ptr)FinishFleet,(Ptr*)&fleet_finish,"\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x18",10},
        {sdk::fn::CCountry_UpdateBorderDistancePair,(Ptr)BorderPair,(Ptr*)&pair_fn,"\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18",10},
        {sdk::fn::CCountry_BypassDistance,(Ptr)Distance,(Ptr*)&query,"\x48\x89\x5c\x24\x10\x48\x89\x74\x24\x18",10},
        {sdk::fn::CGameState_RecalculateCachedData,(Ptr)Recalculate,(Ptr*)&recalc,"\x40\x55\x53\x56\x57\x41\x54\x41",8},
        {sdk::fn::CGameState_CalcBorders,(Ptr)BorderBatch,(Ptr*)&borders,"\x44\x88\x4c\x24\x20\x44\x88\x44\x24\x18",10},
        {sdk::fn::Diplomacy_CalcBorderDistanceBetween,(Ptr)DirectPair,(Ptr*)&between,"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10",10}
    };
    struct Site { uintptr_t rva; Ptr detour; Ptr* next; };
    const Site sites[]={
        {sdk::site::CountryBypass_Connected,(Ptr)GatewaySite0,&GatewayContinue0},
        {sdk::site::CountryBypass_SourceUsable,nullptr,nullptr},
        {sdk::site::CountryBypass_TargetUsable,nullptr,&GatewayContinue2},
        {sdk::site::FleetBypass_Connected,(Ptr)GatewaySite3,&GatewayContinue3}
    };
    for (auto& h:hooks) if (memcmp((Ptr)(base+h.rva),h.bytes,h.n)) {
        Log("gateway_index unavailable: entry bytes differ at RVA %llX",(unsigned long long)h.rva);return;
    }
    const auto calls = [base](uintptr_t site, uintptr_t target) {
        const auto* p = reinterpret_cast<const uint8_t*>(base + site);
        return p[0] == 0xe8 && site + 5 + static_cast<int64_t>(read<int32_t>(p, 1)) == target;
    };
    if (!calls(sdk::site::CountryBypass_Materialize, sdk::fn::CountryBypass_Finish) ||
        !calls(sdk::site::FleetBypass_Materialize, sdk::fn::FleetBypass_Finish)) {
        Log("gateway_index unavailable: solution calls changed");
        return;
    }
    for (auto& h:sites) {
        auto* call=(uint8_t*)(base+h.rva);
        if (call[0]!=0xe8 || call+5+read<int32_t>(call,1)!=(uint8_t*)contains ||
            call[5]!=0x84 || call[6]!=0xc0) {
            Log("gateway_index unavailable: membership call differs at RVA %llX",(unsigned long long)h.rva);return;
        }
        if (h.next) *h.next=call+5;
    }
    // Verify the dataflow, registers and both short-circuit branches of
    // the fused basic block as well as the three call targets above.
    auto* link=(uint8_t*)(base+sdk::site::CountryBypass_Connected);
    const uint8_t* block = link - sdk::rt::BypassPredicate_prefix;
    uint32_t fingerprint = 2166136261u;
    for (ptrdiff_t k = 0; k < sdk::rt::BypassPredicate_size; ++k)
        fingerprint = (fingerprint ^ block[k]) * 16777619u;
    if (fingerprint != sdk::rt::BypassPredicate_checksum) {
        Log("gateway_index unavailable: permission block changed"); return;
    }
    const auto intact=[base](uintptr_t entry,ptrdiff_t length,ptrdiff_t expected) {
        const auto* bytes=reinterpret_cast<const uint8_t*>(base+entry);
        uint32_t value=2166136261u;
        for (ptrdiff_t k=0;k<length;++k) value=(value^bytes[k])*16777619u;
        return value==static_cast<uint32_t>(expected);
    };
    bool source_ok=
        intact(sdk::fn::CountryBypass_Search,sdk::rt::BorderSearch_size,sdk::rt::BorderSearch_checksum) &&
        intact(sdk::fn::CountryBypass_Finish,sdk::rt::BorderFinish_size,sdk::rt::BorderFinish_checksum) &&
        intact(sdk::fn::CountryBypass_ValidateEdge,sdk::rt::BorderValidateEdge_size,sdk::rt::BorderValidateEdge_checksum) &&
        intact(sdk::fn::CountryBypass_Cost,sdk::rt::BorderCost_size,sdk::rt::BorderCost_checksum) &&
        calls(sdk::site::BorderBypass_Query,sdk::fn::CCountry_BypassDistance) &&
        calls(sdk::site::BorderBypass_Miss,sdk::fn::CountryBypass_Search) &&
        calls(sdk::site::BorderBypass_Insert,sdk::fn::CountryBypass_Emplace) &&
        calls(sdk::site::BorderBypass_NoPath,sdk::fn::CountryBypass_Emplace);
    collect_native=(CollectFn)(base+sdk::fn::Gate_Collect);
    append_native=(AppendFn)(base+sdk::fn::Gate_Append);
    auto* gather=(uint8_t*)(base+sdk::site::Gate_CountryRows);
    auto* copy=(uint8_t*)(base+sdk::site::Gate_CopyRow);
    GatewayCollectNext=gather+5;GatewayAppendNext=copy+5;
    bool row_ok=source_ok &&
        intact(sdk::fn::Gate_Collect,sdk::rt::Gate_Collect_bytes,sdk::rt::Gate_Collect_fingerprint) &&
        intact(sdk::fn::Gate_Append,sdk::rt::Gate_Append_bytes,sdk::rt::Gate_Append_fingerprint) &&
        calls(sdk::site::Gate_CountryRows,sdk::fn::Gate_Collect) &&
        calls(sdk::site::Gate_CopyRow,sdk::fn::Gate_Append) &&
        MH_CreateHook(gather,(Ptr)GatewayCollectSite,nullptr)==MH_OK &&
        MH_CreateHook(copy,(Ptr)GatewayAppendSite,nullptr)==MH_OK;
    auto* store=(Ptr)(base+sdk::fn::CountryBypass_Emplace);
    if (source_ok &&
        (memcmp(store,"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10",10) ||
         MH_CreateHook(store,(Ptr)ObserveWrite,(Ptr*)&cache_emplace)!=MH_OK)) source_ok=false;
    for (auto& h:hooks) if (MH_CreateHook((Ptr)(base+h.rva),h.detour,h.orig)!=MH_OK) {
        Log("gateway_index unavailable: create failed for RVA %llX",(unsigned long long)h.rva);return;
    }
    for (auto& h:sites) if (h.detour && MH_CreateHook((Ptr)(base+h.rva),h.detour,nullptr)!=MH_OK) {
        Log("gateway_index unavailable: call hook failed for RVA %llX",(unsigned long long)h.rva);return;
    }
    for (auto& h:hooks) if (EnableHook((Ptr)(base+h.rva))!=MH_OK) { Log("gateway_index unavailable: entry enable failed");return; }
    for (auto& h:sites) if (h.detour && EnableHook((Ptr)(base+h.rva))!=MH_OK) { Log("gateway_index unavailable: site enable failed");return; }
    installed=true;
    sources_installed=source_ok && EnableHook(store)==MH_OK;
    prune_installed=row_ok && sources_installed && EnableHook(copy)==MH_OK && EnableHook(gather)==MH_OK;
    Log(prune_installed ? "gateway_prune: certified country rows installed" :
                          "gateway_prune unavailable: machine code, writer or row hook changed");
    if (!sources_installed) Log("border_sources unavailable: kernel, writer, call or hook validation failed");
    else Log("border_sources: country-only settled prefix, native writer and cache insert verified");
    if (sources::armed) sources::Install();
    if (star::armed) star::Install();
    failed_path::install();
    Log("gateway_index: two search kernels, two solution writers and four membership calls validated");
}

void Apply(int setting, int detail, int sources, int prune) {
    if (!installed) return;
    if (detail==2 && !file) {
        AcquireSRWLockExclusive(&trace_lock);
        file=_wfsopen((dir+L"\\gateway_trace.bin").c_str(),L"wb",_SH_DENYNO);
        if (file) setvbuf(file,nullptr,_IOFBF,1<<20);
        ReleaseSRWLockExclusive(&trace_lock);
        if (!file) {
            state::Note(state::Id::GatewayTrace,state::Level::Partial,"trace_open");
            Log("gateway trace open failed");detail=1;
        }
    }
    profile.store(detail>=0 && detail<=2?detail:0);
    if (file) state::Clear(state::Id::GatewayTrace);
    source_mode.store(sources_installed && sources>=0 && sources<=2?sources:0);
    prune_mode.store(prune_installed && prune>=0 && prune<=2?prune:0);
    mode.store(setting>=0 && setting<=2?setting:0);
    state::RouteModes(mode.load(), prune_mode.load(), profile.load());
    state::Dependency(state::Id::FleetVerify, mode.load()!=2 && prune_mode.load()!=2 && source_mode.load()!=2,
                      "gateway_verify");
}
void Publish() {
    if (!installed || (!profile.load() && mode.load()!=2 && source_mode.load()!=2 && prune_mode.load()!=2 && !file)) return;
    if (file) {
        AcquireSRWLockExclusive(&trace_lock);
        fflush(file);
        ReleaseSRWLockExclusive(&trace_lock);
    }
    auto path=dir+L"\\gateway_stats.json";
    auto tmp=path+L".tmp";
    FILE* f=_wfopen(tmp.c_str(),L"w");
    if (!f) return;
    fprintf(f,"{\"freq\":%llu,\"mode\":%d,\"profile\":%d,\"loads\":%llu,\"load_ticks\":%llu,"
              "\"pairs\":%llu,\"queries\":%llu,\"misses_in_pairs\":%llu,\"pair_queries\":%llu,"
              "\"trace_rows\":%llu,\"lost\":%llu,\"rows\":[",frequency,mode.load(),profile.load(),load_calls.load(),
              load_ticks.load(),pair_calls.load(),query_calls.load(),pair_misses.load(),pair_queries.load(),trace_rows.load(),lost.load());
    for (int k=0;k<2;++k) for (int m=0;m<3;++m) {
        auto& s=stats[k][m];
        fprintf(f,"%s{\"kernel\":%d,\"arm\":%d,\"n\":%llu,\"ticks\":%llu,\"main\":%llu,\"main_ticks\":%llu,"
                  "\"max\":%llu,\"hit\":%llu,\"fallback\":%llu,\"compared\":%llu,\"failed\":%llu,\"mismatch\":%llu,"
                  "\"skip\":%llu,\"first_ref\":%llu,\"first_opt\":%llu,\"ref_ticks\":%llu,\"opt_ticks\":%llu,\"hist\":[",k||m?",":"",k,m,s.n.load(),s.ticks.load(),
                  s.main.load(),s.main_ticks.load(),s.max_ticks.load(),s.hit.load(),s.fallback.load(),s.checked.load(),
                  s.failed.load(),s.mismatch.load(),s.skip.load(),verify_first[k][0].load(),verify_first[k][1].load(),
                  first_ticks[k][0].load(),first_ticks[k][1].load());
        for (int i=0;i<bins;++i) fprintf(f,"%s%llu",i?",":"",s.hist[i].load());
        fputs("]}",f);
    }
    fprintf(f,"],\"border_sources\":%d,\"sources_installed\":%d,\"sources\":[",
            source_mode.load(),int(sources_installed));
    for (int i=0;i<3;++i) {
        auto& z=totals[i];
        fprintf(f,"%s{\"batches\":%llu,\"wall\":%llu,\"pairs\":%llu,\"n\":%llu,\"ticks\":%llu,"
                  "\"hits\":%llu,\"builds\":%llu,\"rejected\":%llu,\"checked\":%llu,\"mismatch\":%llu,"
                  "\"skip\":%llu,\"writes\":%llu,\"observed\":%llu,\"bad_writes\":%llu,\"negative\":%llu}",
                  i?",":"",z.batches.load(),z.batch_ticks.load(),z.pairs.load(),z.requests.load(),z.ticks.load(),
                  z.hits.load(),z.builds.load(),z.rejected.load(),z.checked.load(),z.mismatch.load(),
                  z.skipped.load(),z.writes.load(),z.observed.load(),z.bad_writes.load(),z.negative.load());
    }
    fprintf(f,"],\"gateway_prune\":%d,\"prune_installed\":%d,\"prune\":[",prune_mode.load(),int(prune_installed));
    for (int i=0;i<3;++i) {
        const auto& z=row_stats[i];
        fprintf(f,"%s{\"n\":%llu,\"ticks\":%llu,\"tested\":%llu,\"kept\":%llu,\"dropped\":%llu,"
                  "\"ids\":%llu,\"ties\":%llu,\"fail\":%llu,\"checked\":%llu,\"bad\":%llu,"
                  "\"writes\":%llu,\"observed\":%llu,\"skip\":%llu,\"negative\":%llu}",
                  i?",":"",z.requests.load(),z.ticks.load(),z.tested.load(),z.kept.load(),z.dropped.load(),
                  z.ids.load(),z.ties.load(),z.fail.load(),z.verified.load(),z.bad.load(),
                  z.writes.load(),z.observed.load(),z.skip.load(),z.negative.load());
    }
    fputs("]}\n",f);fclose(f);
    MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING);
}
std::string Stats() {
    if (!installed) return "gateway_index=unavailable";
    char s[256];
    snprintf(s,sizeof s,"gateway_index=%d(trace=%d checked=%llu/%llu mismatches=%llu/%llu fallback=%llu)",
             mode.load(),profile.load(),stats[0][2].checked.load(),stats[1][2].checked.load(),
             stats[0][2].mismatch.load(),stats[1][2].mismatch.load(),stats[0][1].fallback+stats[1][1].fallback);
    char b[240];
    const int arm=source_mode.load();
    const auto& z=totals[arm];
    snprintf(b,sizeof b," border_sources=%d(n=%llu reuse=%llu checked=%llu mismatches=%llu batch_ms=%.2f work_ms=%.2f)",
             arm,z.requests.load(),z.hits.load(),totals[2].checked.load(),totals[2].mismatch.load(),
             z.batch_ticks.load()*1000.0/frequency,z.ticks.load()*1000.0/frequency);
    char p[200];
    const int arm2=prune_mode.load();
    snprintf(p,sizeof p," gateway_prune=%d(kept=%llu dropped=%llu ids=%llu checked=%llu bad=%llu)",
             arm2,row_stats[arm2].kept.load(),row_stats[arm2].dropped.load(),row_stats[arm2].ids.load(),
             row_stats[2].verified.load(),row_stats[2].bad.load());
    return std::string(s)+b+p;
}
void PrepareStar(int level){star::armed=star::validMode(level)!=0;}
void ApplyStar(int level){star::Apply(level);}
std::string StarStats(){return star::Stats();}
void PrepareMilitary(int value){
    if(value==1 || value==2)sources::armed=true;
}
void ApplyMilitary(int value){
    int level=sources_installed && sources::ready && (value==1||value==2)?value:0;
    if(military::requested.exchange(level)!=level)++sources::revision;
}
std::string MilitaryStats(){
    using namespace military;
    return "military_border_sources="+std::to_string(requested.load())+
        "(eligible="+std::to_string(runs.load())+" hits="+std::to_string(matched.load())+" built="+std::to_string(copied.load())+
        " skipped="+std::to_string(falls.load())+" checked="+std::to_string(checked.load())+
        " steps="+std::to_string(nodes.load())+" writes="+std::to_string(writeCount.load())+" mismatch="+std::to_string(bad.load())+
        " disabled="+std::to_string(int(failed.load()||!sources_installed||!sources::ready))+")";
}
void PrepareFleet(int paths,int access) {
    sources::enableAccess=access==1 || access==2;
    sources::armed=paths==1 || paths==2 || sources::enableAccess;
}
void ApplyFleet(int level,int endpoints) {
    if ((level && !sources::ready) || (endpoints && !sources::accessReady))
        Log("fleet search options: enable before launch and check signatures");
    constexpr int maxMode=2;
    const int arm=sources::ready && level>=0 && level<=maxMode ? level:0;
    if(sources::setting.exchange(arm)!=arm)++sources::revision;
    const int use=sources::accessReady && endpoints>=0 && endpoints<=maxMode ? endpoints:0;
    if(sources::accessSetting.exchange(use)!=use)++sources::revision;
    state::Dependency(state::Id::ProofFleetVerify, arm!=2 && use!=2, "fleet_verify");
}
void ApplyProof(int level) {
    failed_path::requested.store(level==1 || level==2 ? level : 0);
}
std::string FleetStats(){return sources::Stats()+failed_path::stats();}
void Drain() {
    military::requested=0;
    star::Drain();
    sources::setting=0;
    sources::accessSetting=0;
    while(sources::busy.load()) Sleep(1);
    prune_mode=0;
    source_mode=0;
    mode=0;
    while (running.load()) Sleep(1);
}
void Shutdown() {
    if (!installed) return;
    while (running.load()) Sleep(1);
    Publish();
    AcquireSRWLockExclusive(&trace_lock);
    if (file) fclose(file);
    file=nullptr;
    ReleaseSRWLockExclusive(&trace_lock);
    installed=false;
}
}  // namespace perf::gateway
