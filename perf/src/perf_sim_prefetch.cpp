// Simulation prefetch. Every instruction window is verified before the initial
// hook batch. Only the game thread switches the hints; never patch a running
// worker and never hold a reference to a game object across calls.
#include "perf_state.hpp"
#include "perf_sim_prefetch.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <intrin.h>
#include <windows.h>
// Assembly operand: sdk::rt::CFleet_id
// Assembly operand: sdk::rt::CFleet_selectable
// Assembly operand: sdk::glob::CGameState_ShipArray
// Assembly operand: sdk::rt::CPdxArray_count
// Assembly operand: sdk::rt::CPdxArray_data
// Assembly operand: sdk::ent::CShip::fleet
// Assembly operand: sdk::rt::CShip_id
// Assembly operand: sdk::glob::CombatParticipantsPerFleet
// Assembly operand: sdk::rt::Participant_array
// Assembly operand: sdk::rt::Participant_hashBasis
// Assembly operand: sdk::rt::Participant_hashPrime
// Assembly operand: sdk::rt::Participant_mask
// Assembly operand: sdk::rt::Participant_probe
// Assembly operand: sdk::rt::Participant_slots
// Assembly operand: sdk::rt::Participant_stride
// Assembly operand: sdk::rt::Participant_value
// Assembly operand: sdk::rt::SimPF_Collect_count
// Assembly operand: sdk::rt::SimPF_Collect_data
// Assembly operand: sdk::rt::SimPF_Fleet_CombatSpan
// Assembly operand: sdk::glob::SimPF_Fleet_Ids
// Assembly operand: sdk::rt::SimPF_Fleet_OrderCount
// Assembly operand: sdk::rt::SimPF_Planet_count
// Assembly operand: sdk::rt::SimPF_Planet_data
// Assembly operand: sdk::rt::SimPF_Planet_firstQueueCount
// Assembly operand: sdk::rt::SimPF_Planet_secondQueueCount
// Assembly operand: sdk::glob::SimPF_Post_FleetRefs
// Assembly operand: sdk::rt::SimPF_Sail_iface
// Assembly operand: sdk::rt::SimPF_Sail_pos
// Assembly operand: sdk::rt::SimPF_Sail_state
// Assembly operand: sdk::rt::SimPF_Sail_timer
// Assembly operand: sdk::rt::SimPF_Ship_craftCount
// Assembly operand: sdk::rt::SimPF_Ship_idCount
// Assembly operand: sdk::rt::SimPF_Ship_ids
// Assembly operand: sdk::rt::SimPF_Ship_sectionCount
// Assembly operand: sdk::rt::SimPF_Ship_sections
// Assembly operand: sdk::rt::TPdxRefDatabase_capacity
// Assembly operand: sdk::rt::TPdxRefDatabase_slot_object
// Assembly operand: sdk::rt::TPdxRefDatabase_slot_size
// Assembly operand: sdk::rt::TPdxRefDatabase_slots
// Assembly operand: sdk::glob::TPdxRef_CFleet_pDatabase
// Assembly operand: sdk::glob::TPdxRef_CShip_pDatabase
// Assembly operand: sdk::rt::TPdxRef_index_mask
namespace perf::sim_prefetch {
extern "C" {
uintptr_t PFGameBase;
void PFShipHint(); void* PFShipOrig; unsigned PFShipK;
unsigned PFShipDeep;
void PFFleetHint(); void* PFFleetOrig; unsigned PFFleetK;
void PFCollectHint(); void* PFCollectOrig; unsigned PFCollectK;
void PFPostHint(); void* PFPostOrig; unsigned PFPostK;
void PFPlanetHint(); void* PFPlanetOrig; unsigned PFPlanetK;
void PFAuraHint(); void* PFAuraOrig; unsigned PFAuraK;
void PFSailHint(); void* PFSailOrig; unsigned PFSailK;
}
namespace {
using U=uint64_t;
using P=uintptr_t;
using Fn=void(*)();
struct Site {
    const char* name;
    P begin, hint, end;
    ptrdiff_t length;
    uint32_t fingerprint;
    Fn entry;
    void** original;
    unsigned* distance;
    unsigned* deep;
    void* address;
    bool enabled;
};
Site rows[] = {
    {"Ship",sdk::glob::SimPF_Ship_Begin,sdk::glob::SimPF_Ship_Hint,sdk::glob::SimPF_Ship_End,
     sdk::rt::SimPF_Ship_bytes,uint32_t(sdk::rt::SimPF_Ship_fingerprint),PFShipHint,&PFShipOrig,&PFShipK,&PFShipDeep,nullptr,false},
    {"Fleet",sdk::glob::SimPF_Fleet_Begin,sdk::glob::SimPF_Fleet_Hint,sdk::glob::SimPF_Fleet_End,
     sdk::rt::SimPF_Fleet_bytes,uint32_t(sdk::rt::SimPF_Fleet_fingerprint),PFFleetHint,&PFFleetOrig,&PFFleetK,nullptr,nullptr,false},
    {"Collect",sdk::glob::SimPF_Collect_Begin,sdk::glob::SimPF_Collect_Hint,sdk::glob::SimPF_Collect_End,
     sdk::rt::SimPF_Collect_bytes,uint32_t(sdk::rt::SimPF_Collect_fingerprint),PFCollectHint,&PFCollectOrig,&PFCollectK,nullptr,nullptr,false},
    {"Post",sdk::glob::SimPF_Post_Begin,sdk::glob::SimPF_Post_Hint,sdk::glob::SimPF_Post_End,
     sdk::rt::SimPF_Post_bytes,uint32_t(sdk::rt::SimPF_Post_fingerprint),PFPostHint,&PFPostOrig,&PFPostK,nullptr,nullptr,false},
    {"Planet",sdk::glob::SimPF_Planet_Begin,sdk::glob::SimPF_Planet_Hint,sdk::glob::SimPF_Planet_End,
     sdk::rt::SimPF_Planet_bytes,uint32_t(sdk::rt::SimPF_Planet_fingerprint),PFPlanetHint,&PFPlanetOrig,&PFPlanetK,nullptr,nullptr,false},
    {"Aura",sdk::glob::SimPF_Aura_Begin,sdk::glob::SimPF_Aura_Hint,sdk::glob::SimPF_Aura_End,
     sdk::rt::SimPF_Aura_bytes,uint32_t(sdk::rt::SimPF_Aura_fingerprint),PFAuraHint,&PFAuraOrig,&PFAuraK,nullptr,nullptr,false},
    {"Sail",sdk::glob::SimPF_Sail_Begin,sdk::glob::SimPF_Sail_Hint,sdk::glob::SimPF_Sail_End,
     sdk::rt::SimPF_Sail_bytes,uint32_t(sdk::rt::SimPF_Sail_fingerprint),PFSailHint,&PFSailOrig,&PFSailK,nullptr,nullptr,false},
};
constexpr int count = int(sizeof(rows)/sizeof(rows[0]));
constexpr unsigned width=6;
constexpr unsigned deepFlag=32;
constexpr unsigned mask=(1u<<width)-1;
static_assert(count*width<56);
std::atomic<U> requested{0}, applied{0};
std::atomic<bool> failed{false};
std::atomic<unsigned> switches{0};
bool ready=false;
// Workers can only reach the ship movement job inside MicroUpdate.
// Its dispatch joins before returning to this thread. An inserted frame
// or a nested tick must not change distances or patch the running loop.
thread_local unsigned tickDepth;
thread_local bool joined;
U config(const Settings& s) {
    if(s.sim_prefetch!=1) return 0;
    U v=0;
    auto put=[&](unsigned n,int k,bool deep=false){
        if(k==4 || k==8 || k==16 || (n==6 && (k==1 || k==2)))
            v |= U(unsigned(k) | (deep ? deepFlag : 0u))<<(n*width);
    };
    put(0,s.sim_prefetch_ship,s.sim_prefetch_ship_deep == 1);
    put(1,s.sim_prefetch_fleet);
    put(2,s.sim_prefetch_collect);
    put(3,s.sim_prefetch_post);
    put(4,s.sim_prefetch_planet);
    put(5,s.sim_prefetch_aura);
    put(6,s.sim_prefetch_sail);
    return v;
}
bool check(Site& r) {
    if(r.begin>=r.hint || r.hint>=r.end || r.length<5 ||
       r.end-r.begin+5>size_t(r.length))return false;
    uint32_t hash=2166136261u;
    auto p=reinterpret_cast<const uint8_t*>(PFGameBase+r.begin);
    for(ptrdiff_t i=0;i<r.length;++i)hash=(hash^p[i])*16777619u;
    r.address=reinterpret_cast<void*>(PFGameBase+r.hint);
    return hash==r.fingerprint;
}
void disable(const char* text,const char* name) {
    state::Note(state::Id::SimPF, state::Level::Locked, text);
    if(!failed.exchange(true)) Log("sim_prefetch disabled: %s, %s",text,name);
}
void sync(U next) {
    if(!ready||failed.load(std::memory_order_relaxed)||applied.load(std::memory_order_relaxed)==next)return;
    bool ok=true,queue=false;
    for(int i=0;i<count;++i) {
        Site& r=rows[i];
        const unsigned k=unsigned(next>>(width*i))&mask;
        const bool want=(k & ~deepFlag)!=0;
        if(r.enabled!=want) {
            ok&=(want?MH_QueueEnableHook(r.address):MH_QueueDisableHook(r.address))==MH_OK;
            queue=true;
        }
    }
    if(!ok || (queue && MH_ApplyQueued()!=MH_OK)) {
        for(auto& r:rows) {
            *r.distance=0;
            MH_QueueDisableHook(r.address);
        }
        MH_ApplyQueued();applied.store(0);
        disable("transition","native fallback");return;
    }
    for(int i=0;i<count;++i) {
        Site& r=rows[i];
        const unsigned k=unsigned(next>>(width*i))&mask;
        if(r.deep)*r.deep=unsigned((k&deepFlag)!=0);
        *r.distance=k&~deepFlag;
        r.enabled=*r.distance!=0;
    }
    ++switches;applied.store(next,std::memory_order_release);
}

} // namespace

void Install(uintptr_t image) {
    PFGameBase=image;
    for(auto& r:rows)if(!check(r)) { disable("fingerprint",r.name);return; }
    for(auto& r:rows)if(MH_CreateHook(r.address,reinterpret_cast<void*>(r.entry),r.original)!=MH_OK) {
        disable("site",r.name);return;
    }

    ready=true;
    Log("sim_prefetch: %d loops validated",count);
}
void Request(const Settings& s) {
    requested.store(config(s),std::memory_order_release);

}
void Idle() {
    // GUI after a complete outer tick is also a joined boundary (pause).
    if (joined && !tickDepth && requested.load(std::memory_order_relaxed) != applied.load(std::memory_order_relaxed) && OnTickThread())
        sync(requested.load(std::memory_order_acquire));
}
void Begin() {
    if (tickDepth++ == 0)
        sync(requested.load(std::memory_order_acquire));
}
void End() {
    if (--tickDepth == 0) joined=true;
}
std::string Stats() {

    U v=applied.load(std::memory_order_acquire);
    std::string s="sim_prefetch="+std::to_string(v!=0)+"(ready="+std::to_string(ready)+
        " failed="+std::to_string(failed.load())+" switches="+std::to_string(switches.load());
    for(int i=0;i<count;++i) {
        unsigned k=unsigned(v>>(i*width))&mask;
        s+=" "+std::string(rows[i].name)+"="+std::to_string(k & ~deepFlag);
        if(rows[i].deep)s+=" deep="+std::to_string((k & deepFlag)!=0);
    }

    return s+")";
}

} // namespace perf::sim_prefetch
