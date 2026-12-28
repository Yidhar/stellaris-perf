// Within one fit, reuse just the static rejection step of the utility slot
// pass. The original per-candidate eligibility, weight and order are retained.
#include "perf_state.hpp"
#include "perf_tweaks.hpp"
#include "perf_hooks.hpp"
#include "perf_autodesign.hpp"
#include "perf_ai.hpp"
#include "stellaris_sdk.hpp"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cstddef>

namespace perf::utility_slot_prefix {
extern "C" {
void UtilityPrefixHead(), UtilityPrefixKeep();
void *UtilityPrefixHeadNative{}, *UtilityPrefixKeepNative{};
}
namespace {
using P=uintptr_t;
using U=uint64_t;
using B=uint8_t;
using Pick=P(*)(P,P,P,P,P,uint32_t,P,P);
using A=std::atomic<U>;
constexpr int limit=8192, minimum=2048;
constexpr auto relaxed=std::memory_order_relaxed;
static P image;
static Pick pick;
static std::atomic<bool> ready{};
static std::atomic<int> mode{0};
static std::atomic<bool> blocked{false};
static A eligible{},repeat{},checked{},records{},actual{},mismatch{},rngDiff{},hits{},built{},unfit{},changed{};
struct List { P header; int n; };
static_assert(offsetof(List,n)==8);
struct Cache {
    alignas(16) B view[sdk::rt::SlotAux_count+sizeof(int)];
    P kept[limit];
    int origin[limit];
    List list;
    P db,data;
    U gen;
    int count,scan;
    B size;
    bool valid;
};
static_assert(sdk::rt::SlotAux_rows+sizeof(P)<=sdk::rt::SlotAux_count);
struct Visit {
    Cache* cache;
    U gen;
    P empty;
    int mode,observed,scan,kept;
    bool active;
};
static thread_local Visit* current;
static thread_local Cache* cache;
static thread_local bool nested;
template<class T> T load(P at,ptrdiff_t off) {
    T v; memcpy(&v,reinterpret_cast<const void*>(at+off),sizeof v);return v;
}
static void fail() { ++mismatch;blocked.store(true,relaxed); ::perf::state::Note(::perf::state::Id::Utility, ::perf::state::Level::Locked, "verification"); }
static bool accept(P t,B s) {
    P type=load<P>(t,sdk::rt::SlotAux_family);
    if(load<B>(type,sdk::rt::SlotAux_kind)!=0)return false;
    return s==sdk::rt::SlotAux_any||s==load<B>(t,sdk::rt::SlotAux_size);
}
static __declspec(noinline) P enter(P db,P country,P scope,P stage,P power,uint32_t owner,P slot,P role) {
    int m=mode.load(relaxed);
    auto native=[&]{return pick(db,country,scope,stage,power,owner,slot,role);};
    if(!m||blocked.load(relaxed)||P(_ReturnAddress())!=image+sdk::site::SlotAux_Call+5||
       !OnTickThread()||ai::InCountryUpdate()||!db||!country||!stage||!slot||!scope||
       load<B>(image,sdk::glob::AutoWeight_profiler))return native();
    if(current) { nested=true; return native(); }
    U gen=autodesign::FitGeneration();
    if(!gen)return native();
    Visit v{};v.gen=gen;v.mode=m;nested=false;current=&v;
    const auto result=native();
    if(m==2&&v.active) {
        if(v.observed!=v.kept)fail();
        // A non-sentinel returned template must have passed the observed gate.
        if(result!=v.empty) {
            int i=0;while(i<v.kept&&v.cache->kept[i]!=result)++i;
            if(i==v.kept)fail();
        }
        ++checked;
    }
    if(nested||gen!=autodesign::FitGeneration()) {
        if(cache)cache->valid=false;
    }
    current=nullptr;return result;
}
static bool body(P addr,size_t n,uint32_t expected) {
    uint32_t h=2166136261u;
    for(size_t i=0;i<n;++i)h=(h^load<B>(addr,i))*16777619u;
    return h==expected;
}
} // namespace
// No callbacks here. The pointer passed to the selector is its own stack;
// the slot record remains in the caller and never receives a write.
extern "C" const List* UtilityPrefixPlan(P frame,B size,B dynamic,P db) {
    Visit* v=current;
    if(!v||dynamic||nested||v->active||!db||v->gen!=autodesign::FitGeneration())return nullptr;
    __try {
        if(load<P>(frame,sdk::rt::SlotAux_db_home)!=db)return nullptr;
        int n=load<int>(db,sdk::rt::SlotAux_count);
        P data=load<P>(db,sdk::rt::SlotAux_rows);
        if(!data||n<minimum||n>limit){++unfit;return nullptr;}
        if(!cache) {
            cache=static_cast<Cache*>(RegisterTable(sizeof(Cache)));
            if(!cache)return nullptr;
            memset(cache,0,sizeof(Cache));
            cache->list.header=P(cache->view);
            P base=P(cache->kept);memcpy(cache->view+sdk::rt::SlotAux_rows,&base,sizeof base);
        }
        Cache& c=*cache;
        if(c.gen!=v->gen||c.size!=size||c.db!=db||c.data!=data||c.count!=n) {
            c.valid=false;c.gen=v->gen;c.size=size;c.db=db;c.data=data;c.count=n;c.scan=0;
        }
        ++eligible;
        v->cache=&c;v->scan=++c.scan;
        const bool verify=v->mode==2;
        if(verify)v->empty=load<P>(frame,sdk::rt::SlotAux_initial);
        if(c.scan>1)++repeat;
        // No altered execution on a first visit. A lone scan pays no list build.
        const bool use=v->mode==1&&c.scan>1;
        v->active=true;
        if(!verify&&!use)return nullptr;
        const auto* rng=reinterpret_cast<volatile uint32_t*>(image+sdk::glob::CRandom_counter);
        auto before=verify?*rng:0;
        if(!c.valid) {
            int count=0;
            for(int i=0;i<n;++i) {
                P t=load<P>(data,i*sizeof(P));
                if(!accept(t,size))continue;
                c.kept[count]=t;c.origin[count]=i;++count;
            }
            c.list.n=count;
            memcpy(c.view+sdk::rt::SlotAux_count,&count,sizeof count);
            c.valid=true;++built;
        }
        v->kept=c.list.n;
        if(verify) {
            if(before!=*rng) { ++rngDiff;blocked.store(true,relaxed); ::perf::state::Note(::perf::state::Id::Utility, ::perf::state::Level::Locked, "rng"); }
            records+=n;return nullptr; // real descriptor, normal dispatch
        }
        // Only writes the home of RCX in this activation: the two DB fetches
        // still load the same member, now on a private view, not a live DB.
        memcpy(reinterpret_cast<void*>(frame+sdk::rt::SlotAux_db_home),&c.list.header,sizeof(P));
        ++hits;changed+=n-c.list.n;
        return &c.list;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if(cache)cache->valid=false;
        v->active=false;blocked.store(true,relaxed); ::perf::state::Note(::perf::state::Id::Utility, ::perf::state::Level::Locked, "descriptor_fault");return nullptr;
    }
}
extern "C" void UtilityPrefixObserved(P t,int i) {
    Visit* v=current;
    if(!v||!v->active||nested||v->mode!=2)return;
    int k=v->observed++;++actual;
    if(k>=v->kept||v->cache->kept[k]!=t||v->cache->origin[k]!=i)fail();
}
void Install(uintptr_t base) {
    image=base;
    P pc=base+sdk::site::SlotAux_Call;
    if(!body(base+sdk::fn::SlotAux_Pick,sdk::rt::SlotAux_bytes,sdk::rt::SlotAux_fingerprint)||
       !body(base+sdk::fn::Auto_AltSlots,sdk::rt::Auto_AltSlots_bytes,sdk::rt::Auto_AltSlots_fingerprint)||
       load<B>(pc,0)!=0xe8||pc+5+load<int>(pc,1)!=base+sdk::fn::SlotAux_Pick) {
        ::perf::state::Note(::perf::state::Id::Utility, ::perf::state::Level::Locked, "signature");
        Log("utility_slot_prefix: selector or caller fingerprint mismatch; off");return;
    }
    if(MH_CreateHook((void*)(base+sdk::fn::SlotAux_Pick),(void*)enter,(void**)&pick)!=MH_OK||
       MH_CreateHook((void*)(base+sdk::site::SlotAux_Head),(void*)UtilityPrefixHead,&UtilityPrefixHeadNative)!=MH_OK||
       MH_CreateHook((void*)(base+sdk::site::SlotAux_Keep),(void*)UtilityPrefixKeep,&UtilityPrefixKeepNative)!=MH_OK) {
        ::perf::state::Note(::perf::state::Id::Utility, ::perf::state::Level::Locked, "hook");
        Log("utility_slot_prefix: hook setup failed; off");return;
    }
    ready=true;
}
void Apply(int m) {
    const int old=mode.load(relaxed);
    if(!ready)return;
    if(m<0||m>2)m=0;
    if(blocked.load(relaxed))m=0;
    if(old==m)return;
    mode.store(0);
    bool ok=true;
    auto set=[&](P pos,bool on){
        void* f=(void*)(image+pos);
        if((on?MH_QueueEnableHook(f):MH_QueueDisableHook(f))!=MH_OK)ok=false;
    };
    if(bool(m)!=bool(old)) {set(sdk::fn::SlotAux_Pick,m!=0);set(sdk::site::SlotAux_Head,m!=0);}
    if((old==2)!=(m==2))set(sdk::site::SlotAux_Keep,m==2);
    if(!ok||MH_ApplyQueued()!=MH_OK) {
        blocked.store(true);::perf::state::Note(::perf::state::Id::Utility, ::perf::state::Level::Locked, "transition"); Log("utility_slot_prefix: hook transition failed; off");return;
    }
    mode.store(m);
}
std::string Stats(double) {
    char buf[512];
    snprintf(buf,sizeof buf,"utility_slot_prefix=%d(ready=%d disabled=%d scans=%llu repeat=%llu checked=%llu rows=%llu accepted=%llu mismatch=%llu rng_diff=%llu hits=%llu builds=%llu skipped=%llu outside=%llu)",
        mode.load(),int(ready.load()),int(blocked.load()),eligible.load(),repeat.load(),checked.load(),records.load(),actual.load(),mismatch.load(),rngDiff.load(),hits.load(),built.load(),changed.load(),unfit.load());
    return buf;
}
void Shutdown(){mode.store(0);}
} // namespace perf::utility_slot_prefix
