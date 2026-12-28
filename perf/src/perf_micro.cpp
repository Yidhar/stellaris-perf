#include "perf_state.hpp"
#include "perf_combat.hpp"
#include "perf_micro.hpp"
#include "perf_tweaks.hpp"
#include "perf_hooks.hpp"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace perf::micro {
namespace {
using P = uintptr_t;
using U = uint32_t;
using B = uint8_t;
using I = int64_t;
using N = uint64_t;
P base;
using CraftFn = void (*)(P, P);
using InsertFn = P (*)(P, P, U, P, P);
using FindFn = P (*)(P, P, P);
using DestroyFn = void (*)(P);
CraftFn originalCraft;
InsertFn originalInsert;
FindFn originalFind;
DestroyFn originalDestroy;
std::atomic<int> craftMode{}, tableMode{};
std::atomic<bool> badCraft{}, badTable{};
bool craftReady, tableReady, checksReady;

template<class T> __forceinline T load(P p, size_t at=0) {
    T v; memcpy(&v, reinterpret_cast<const void*>(p+at), sizeof(v)); return v;
}
template<class T> __forceinline void put(P p, size_t at, T v) {
    memcpy(reinterpret_cast<void*>(p+at), &v, sizeof(v));
}
bool fingerprint(P rva, size_t bytes, U expected) {
    U h=2166136261u;
    for (size_t j=0;j<bytes;++j) h=(h^load<B>(base+rva,j))*16777619u;
    if (h!=expected) Log("micro: unexpected function bytes at +%llX", static_cast<N>(rva));
    return h==expected;
}
bool call(P site,P fn) {
    const P ip=base+site;
    return load<B>(ip)==0xe8 && site+sdk::rt::Micro_callLength+load<int32_t>(ip,1)==fn;
}

// Only the game's main thread writes the working counters; publish deltas
// once per micro tick. The worker read checks below use separate atomics.
enum Count {
    Calls,Hit,Test,Diff,Sample,Cycles,Invalid,Combat,Timer,Negative,Overflow,Cap,
    Damage,Enter,Exit,Refit,Flying,ListCheck,ModCheck,RngCheck,
    Nonempty,Collision,Resize,Slots,Found,Destroyed,Sealed,CountEnd
};
const char* const names[]={"calls","hit","checked","mismatch","samples","cycles","invalid","combat","timer","negative","overflow","cap",
    "hp_down","enter","exit","design_change","active","lists","mod","rng","nonempty","collision","resize","slots","find","destroy","sealed"};
static_assert(sizeof(names)/sizeof(*names)==CountEnd);
using Total = std::atomic<N>[CountEnd];
Total craftTotal{}, tableTotal{};
std::atomic<N> shipReads{}, shipBad{}, shipMiss{};
struct Counts {
    N n[CountEnd]{};
    void publish(Total& dst) {
        for(int i=0;i<CountEnd;++i) if(n[i]) { dst[i].fetch_add(n[i],std::memory_order_relaxed); n[i]=0; }
    }
};
struct Context {int c=0,p=0; bool entered=false; Counts craft,table;};
thread_local Context ctx;
P ref(P db,U id,size_t off) {
    const U k=id & sdk::rt::TPdxRef_index_mask;
    if(!db || k>=load<U>(db,sdk::rt::TPdxRefDatabase_capacity))return 0;
    P a=load<P>(db,sdk::rt::TPdxRefDatabase_slots);
    if(!a)return 0;
    P obj=load<P>(a,k*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object);
    return obj && load<U>(obj,off)==id ? obj:0;
}

struct Carrier {
    P ship=0,mod=0,manager=0,keys=0,values=0;
    U id=0,n=0;
    I amount=0,timer=0;
    bool combat=false;
};
constexpr I unit=sdk::rt::Craft_unit, step=sdk::rt::Craft_step, bound=sdk::rt::Craft_mulBound;
// Only accept the engine's small-multiply range. The two modifier clamp
// modes agree throughout [0,1]. A negative or larger modifier goes back.
Count carrierGuard(P component,P data,Carrier& s) {
    if(!component || !data)return Invalid;
    s.ship=load<P>(data);
    P fleet=load<P>(data,sdk::rt::Craft_fleet);
    if(!s.ship || !fleet)return Invalid;
    s.manager=fleet+sdk::rt::Craft_manager;
    s.combat=load<B>(data,sdk::rt::Craft_combat)!=0;
    if(s.combat)return Combat; // includes every possible AddCraft
    P tmpl=load<P>(component,sdk::rt::Craft_component);
    if(!tmpl)return Invalid;
    s.timer=load<I>(component,sdk::rt::Craft_timer);
    if(s.timer<0 || s.timer!=load<I>(tmpl,sdk::rt::Craft_cooldown))return Timer;
    if(s.timer>INT64_MAX-step)return Overflow;
    I regen=load<I>(tmpl,sdk::rt::Craft_regen);
    if(regen<0)return Negative;
    if(regen>bound)return Overflow;
    P section=load<P>(component,sdk::rt::Craft_section);
    if(!section)return Invalid;
    s.id=load<U>(section,sdk::rt::Craft_shipID);
    if(ref(load<P>(base,sdk::glob::TPdxRef_CShip_pDatabase),s.id,sdk::rt::CShip_id)!=s.ship)return Invalid;
    P unitObject=s.ship+sdk::rt::Craft_shipUnit;
    P vt=load<P>(unitObject);
    if(!vt || load<P>(vt,sdk::vt::Craft_getModifier*sizeof(P))!=base+sdk::fn::Micro_GetModifier)return Invalid;
    // This virtual on this build is precisely lea rax,[rcx+disp]; ret.
    // Never call a possibly impure getter twice on a fallback.
    s.mod=unitObject+sdk::rt::Craft_modifier;
    s.n=load<U>(s.mod,sdk::rt::Craft_keyCount);
    if(s.n>4096 || s.n!=load<U>(s.mod,sdk::rt::CModifier_entry_count))return Invalid;
    s.keys=load<P>(s.mod,sdk::rt::Craft_keys);
    s.values=load<P>(s.mod,sdk::rt::CModifier_entries);
    if(s.n && (!s.keys || !s.values))return Invalid;
    // One scan for all three keys instead of three independent linear walks.
    I factor=unit,flat=0; U seen=0;
    const auto low=_mm_set1_epi32(sdk::rt::Craft_regenKey-1);
    const auto high=_mm_set1_epi32(sdk::rt::Craft_mulKey+1);
    for(U j=0;j<s.n;) {
        if(j+4<=s.n) {
            const auto k=_mm_loadu_si128(reinterpret_cast<const __m128i*>(s.keys+j*sizeof(U)));
            if(!_mm_movemask_epi8(_mm_and_si128(_mm_cmpgt_epi32(k,low),_mm_cmpgt_epi32(high,k)))) {
                j+=4;
                continue;
            }
        }
        U id=load<U>(s.keys,j*sizeof(U));
        U current=j++;
        if(id<sdk::rt::Craft_regenKey || id>sdk::rt::Craft_mulKey)continue;
        const U bit=1u<<(id-sdk::rt::Craft_regenKey);
        if(seen&bit)return Invalid;
        seen|=bit;
        I v=load<I>(s.values,current*sdk::rt::CModifier_entry_size);
        if(v<0)return Negative;
        if(v>unit)return Overflow;
        if(id==sdk::rt::Craft_mulKey)factor+=v;
        if(id==sdk::rt::Craft_addKey)flat=v;
        // regenKey affects magnitude only. All accepted regen products
        // are nonnegative, <= 2*bound before division by ten.
    }
    P defs=load<P>(base,sdk::glob::Craft_defs);
    if(!defs)return Invalid;
    I minimum=load<I>(defs,sdk::rt::Craft_minimum);
    if(minimum>factor)factor=minimum;
    I slots=load<int32_t>(tmpl,sdk::rt::Craft_base);
    if(slots<0 || slots>bound/unit || factor>bound)return Overflow;
    // Exact integer floor for nonnegative inputs. Both multiplications
    // fit the engine's direct signed fixed-point path.
    const I limit=(slots*factor+flat)/unit;
    if(limit>INT32_MAX)return Overflow;
    s.amount=load<I>(component,sdk::rt::Craft_amount);
    if(s.amount!=limit*unit)return Cap;
    if(s.amount>INT64_MAX-2*bound)return Overflow;
    return Hit;
}

struct Seen {U id=UINT32_MAX,design=0; I hp=0; bool fight=false; N tick=0;};
std::vector<Seen> seen;
N tick;
void observe(const Carrier& s) {
    if(!s.ship || !s.manager)return;
    U id=load<U>(s.ship,sdk::rt::CShip_id);
    U k=id&sdk::rt::TPdxRef_index_mask;
    if(k>=1000000)return;
    if(k>=seen.size())seen.resize(k+1024);
    Seen& v=seen[k];
    if(v.id==id && v.tick==tick)return;
    const U design=load<U>(s.ship,sdk::ent::CShip::ship_design_implementation+sdk::rt::CShipDesignImplementation_design);
    const I hp=load<I>(s.ship,sdk::ent::CShip::hitpoints);
    if(v.id==id && v.tick+1==tick) {
        auto& n=ctx.craft.n;
        n[Damage]+=hp<v.hp; n[Enter]+=s.combat&&!v.fight; n[Exit]+=!s.combat&&v.fight;
        n[Refit]+=design!=v.design;
    }
    v={id,design,hp,s.combat,tick};
}

// Compare the complete variable-length lists, not just their sizes.
// The free chain uses the first uint32 of a vacant reference slot.
struct Image {
    std::vector<B> b;
    bool ok;
    void append(P p,size_t bytes) {
        if(!bytes)return;
        if(!p || bytes>64*1024*1024){ok=false;return;}
        const size_t pos=b.size(); b.resize(pos+bytes);
        memcpy(b.data()+pos,reinterpret_cast<const void*>(p),bytes);
    }
    template<typename T> void push(T value) {append((P)&value,sizeof(value));}
    void capture(const Carrier& s) {
        b.clear();ok=true;
        append(s.mod,sdk::rt::CModifier_parent_count+sizeof(U));
        append(s.keys,s.n*sizeof(U));append(s.values,s.n*sdk::rt::CModifier_entry_size);
        const U size=load<U>(s.manager,sdk::rt::Craft_listCount);
        const P ids=load<P>(s.manager,sdk::rt::Craft_list);
        const P db=load<P>(base,sdk::glob::TPdxRef_CStrikeCraft_pDatabase);
        push(db); push(ids);push(size);
        if(size>1000000 || (size && (!ids || !db))){ok=false;return;}
        if(!db)return;
        append(ids,size*sizeof(U));
        for(U i=0;i<size;++i){
            const P e=ref(db,load<U>(ids,i*sizeof(U)),sdk::rt::CStrikeCraft_id);
            push(e);
            if(e){push(load<B>(e,sdk::rt::Craft_recycle));push(load<B>(e,sdk::rt::Craft_recall));}
        }
        U head=load<U>(db,sdk::rt::Craft_dbFree), capacity=load<U>(db,sdk::rt::TPdxRefDatabase_capacity);
        P slots=load<P>(db,sdk::rt::TPdxRefDatabase_slots);
        push(load<U>(db,sdk::rt::Craft_dbCount));push(load<U>(db,sdk::rt::Craft_dbHi));
        push(slots);push(capacity);push(head);
        for(U steps=0;head<capacity;++steps){
            if(!slots || steps>=capacity || steps>=1000000){ok=false;return;}
            P entry=slots+head*sdk::rt::TPdxRefDatabase_slot_size;
            if(load<P>(entry,sdk::rt::TPdxRefDatabase_slot_object))break;
            append(entry,sdk::rt::TPdxRefDatabase_slot_size);
            head=load<U>(entry);
        }
    }
};
Image before,after;
struct RandomState {
    U seed,counter,shadow;
    bool operator==(const RandomState&) const=default;
};
RandomState randomState() {
    return {load<U>(base,sdk::glob::CRandom_seed),load<U>(base,sdk::glob::CRandom_counter),load<U>(base,sdk::glob::CSystem_RandomCount)};
}
void fail(bool craft,const char* part,U key) {
    auto& flag=craft?badCraft:badTable;
    state::Note(craft ? state::Id::MicroCarrier : state::Id::MicroParticipant, state::Level::Locked, "verification");
    if(!flag.exchange(true)) Log("micro: MISMATCH %s key=%u; bypassing shortcut",part,key);
    (craft?ctx.craft:ctx.table).n[Diff]++;
}
// Catch faults only in speculative reads. Never retry an engine call or a
// partially committed table write.
Count tryCarrier(P component,P data,Carrier& s) {
    __try { return carrierGuard(component,data,s); }
    __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        s.ship=0; return Invalid;
    }
}
void Craft(P component,P data) {
    const auto mode=ctx.c;
    if(!mode || P(_ReturnAddress())!=base+sdk::site::Micro_CraftCall+sdk::rt::Micro_callLength ||
       badCraft.load(std::memory_order_relaxed))return originalCraft(component,data);
    auto& n=ctx.craft.n;
    Carrier s;
    const bool measure=!(++n[Calls]%64);
    N start=measure?__rdtsc():0;
    const Count reason=tryCarrier(component,data,s);
    if(measure){n[Cycles]+=__rdtsc()-start; ++n[Sample];}
    ++n[reason];
    if(mode==2)observe(s);
    if(reason!=Hit)return originalCraft(component,data);
    if(mode==1)return;
    before.capture(s);
    const RandomState rng=randomState();
    originalCraft(component,data);
    const RandomState end=randomState();
    after.capture(s);
    ++n[Test]; ++n[RngCheck]; ++n[ModCheck]; ++n[ListCheck];
    n[Flying]+=load<U>(s.manager,sdk::rt::Craft_listCount)!=0;
    if(s.amount!=load<I>(component,sdk::rt::Craft_amount) || s.timer!=load<I>(component,sdk::rt::Craft_timer))
        fail(true,"craft counters",s.id);
    else if(!(rng==end))fail(true,"RNG",s.id);
    else if(!before.ok || !after.ok || before.b!=after.b)fail(true,"modifier/craft lists",s.id);
}

constexpr size_t stride=sdk::rt::Participant_stride, value=sdk::rt::Participant_value;
constexpr size_t span=sdk::rt::Participant_array, tail=sdk::rt::Participant_tail;
constexpr size_t payload=tail+sizeof(uint16_t);
static_assert(span*7==tail && span==sizeof(P)*3 && value+payload<=stride);
P table() {return base+sdk::glob::CombatParticipantsPerFleet;}
P arrayType(size_t i) {
    return base+(i<5?sdk::glob::Participant_ids:i==5?sdk::glob::Participant_targets:sdk::glob::Participant_others);
}
// Moving the seven arrays swaps each ownership triple with a null triple.
// Length zero with a reserved allocation is explicitly NOT an empty input.
bool empty(P p) {
    if(load<uint16_t>(p,tail))return false;
    for(size_t i=0;i<7;++i) {
        const P a=p+i*span;
        if(load<P>(a)!=arrayType(i) || load<P>(a,sdk::rt::CPdxArray_data) ||
           load<N>(a,sdk::rt::CPdxArray_count-sizeof(U)))return false;
    }
    return true;
}
struct Slot { alignas(16) B bytes[stride]; };
struct Decision {P dst; U count,mask,key;};
Count participantGuard(P out,U hash,P key,P src,Decision& d) {
    if(!out||!key||!src)return Invalid;
    const P map=table(), slots=load<P>(map,sdk::rt::Participant_slots);
    d.mask=load<U>(map,sdk::rt::Participant_mask);
    d.count=load<U>(map,sdk::rt::Participant_count);
    if(!slots || !d.mask || d.mask>=INT32_MAX || d.count>=d.mask ||
       (d.mask&(d.mask+1)) || !load<B>(map,sdk::rt::Participant_maxProbe))return Resize;
    d.dst=slots+(hash&d.mask)*stride;
    if(load<B>(d.dst,sdk::rt::Participant_probe))return Collision;
    // Exactly the engine's single-precision test (mask, not bucket count).
    float limit=load<float>(map,sdk::rt::Participant_limit);
    if(!(float(d.count+1)/float(d.mask)<=limit) || limit>1)return Resize;
    if(!empty(src))return Nonempty;
    d.key=load<U>(key);
    return Hit;
}
Count tryParticipant(P out,U hash,P key,P src,Decision& d){
    __try { return participantGuard(out,hash,key,src,d); }
    __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return Invalid;
    }
}
P construct(P dst, P count, P out, U n,U hash,U key,P src) {
    put(dst,0,hash);
    put<B>(dst,sdk::rt::Participant_probe,1);
    put(dst,sdk::rt::Participant_key,key);
    memcpy(reinterpret_cast<void*>(dst+value),reinterpret_cast<const void*>(src),payload);
    put(count,0,n+1);
    put(out,0,dst);
    put<B>(out,sdk::rt::Participant_result,1);
    return out;
}
bool sameSlot(P p,P other) {
    return load<B>(p,sdk::rt::Participant_probe)==load<B>(other,sdk::rt::Participant_probe) &&
        load<U>(p)==load<U>(other) && load<U>(p,sdk::rt::Participant_key)==load<U>(other,sdk::rt::Participant_key) &&
        !memcmp(reinterpret_cast<const void*>(p+value),reinterpret_cast<const void*>(other+value),payload);
}
U hashOf(U id) {
    U h=sdk::rt::Participant_hashBasis;
    for(unsigned i=0;i<sizeof(id);++i)h=(h^B(id>>(8*i)))*U(sdk::rt::Participant_hashPrime);
    return h;
}
std::vector<U> predicted;
P Insert(P opaque,P out,U hash,P key,P src) {
    const int mode=ctx.p;
    if(!mode || P(_ReturnAddress())!=base+sdk::site::Micro_InsertCall+sdk::rt::Micro_callLength ||
       badTable.load(std::memory_order_relaxed))return originalInsert(opaque,out,hash,key,src);
    auto& n=ctx.table.n;
    Decision d{};
    const bool measure=!(++n[Calls]%64);
    N start=measure?__rdtsc():0;
    Count reason=tryParticipant(out,hash,key,src,d);
    if(measure){n[Cycles]+=__rdtsc()-start; ++n[Sample];}
    ++n[reason];
    if(reason!=Hit)return originalInsert(opaque,out,hash,key,src);
    P count=table()+sdk::rt::Participant_count;
    if(mode==1)return construct(d.dst,count,out,d.count,hash,d.key,src);

    // Predict into detached storage. All other inserts, relocations and
    // allocations are original by construction. Compare at every write
    // boundary, not just after the final rehash.
    Slot shadow{}; P result[2]{}; U size=0;
    construct(P(&shadow),P(&size),P(result),d.count,hash,d.key,src);
    P ret=originalInsert(opaque,out,hash,key,src);
    ++n[Test];
    if(ret!=out || load<P>(ret)!=d.dst || load<B>(ret,sdk::rt::Participant_result)!=load<B>(P(result),sdk::rt::Participant_result) ||
       load<U>(count)!=size || load<U>(table(),sdk::rt::Participant_mask)!=d.mask ||
       load<P>(table(),sdk::rt::Participant_slots)+(hash&d.mask)*stride!=d.dst ||
       !sameSlot(d.dst,P(&shadow)) || !empty(src))fail(false,"home slot",d.key);
    else predicted.push_back(d.key);
    return ret;
}

// A sealed snapshot is published before dispatch; it is read-only until
// the engine has joined every ship job. No worker reads mutable counters.
struct Audit {
    std::vector<Slot> slots;
    P start=0; U mask=0,remaining=0;
    P at(U i)const{return P(&slots[i]);}
    P find(U key)const {
        U pos=hashOf(key)&mask;
        for(U distance=1;pos<slots.size();++distance,++pos){
            P p=at(pos);
            if(load<B>(p,sdk::rt::Participant_probe)<distance)break;
            if(load<U>(p,sdk::rt::Participant_key)==key)return p;
        }
        return 0;
    }
    P actual(P p)const{return start+(p-at(0));}
} audit;
std::atomic<bool> checking{};
void seal() {
    auto& n=ctx.table.n;
    P tab=table();
    audit.start=load<P>(tab,sdk::rt::Participant_slots);
    audit.mask=load<U>(tab,sdk::rt::Participant_mask);
    audit.remaining=load<U>(tab,sdk::rt::Participant_count);
    if(!audit.remaining){audit.start=0;return;}
    U extra=load<B>(tab,sdk::rt::Participant_maxProbe);
    if(!audit.start || audit.mask>=1000000 || !extra) {fail(false,"table header",0);return;}
    // exclude the sentinel (mask+1+extra)
    U len=audit.mask+1+extra;
    audit.slots.resize(len);
    memcpy(audit.slots.data(),reinterpret_cast<const void*>(audit.start),len*stride);
    U occupied=0;
    for(U i=0;i<len;++i){
        P p=audit.at(i);
        U dist=load<B>(p,sdk::rt::Participant_probe);
        if(!dist)continue;
        ++occupied;
        U id=load<U>(p,sdk::rt::Participant_key);
        U hash=hashOf(id);
        if(load<U>(p)!=hash || i+1!=(hash&audit.mask)+dist || audit.find(id)!=p){
            fail(false,"probe/key",id);return;
        }
    }
    // Keys that started in a fast slot can have been moved by a later
    // *engine* insertion. Validate those keys again at their final homes.
    for(U id:predicted){
        const P p=audit.find(id);
        if(!p || !empty(p+value)){fail(false,"moved value",id);return;}
    }
    n[Slots]+=len;
    n[Sealed]+=occupied;
    if(occupied!=audit.remaining){fail(false,"occupied",occupied);return;}
    checking.store(true,std::memory_order_release);
}
P Find(P map,P out,P key) {
    P ret=originalFind(map,out,key);
    if(ctx.p==2 && checking.load(std::memory_order_acquire) && map==table() &&
       P(_ReturnAddress())==base+sdk::site::Micro_FindCall+sdk::rt::Micro_callLength){
        U id=load<U>(key);P p=audit.find(id);
        const P expected=p?audit.actual(p):audit.start+audit.slots.size()*stride;
        ++ctx.table.n[Found];
        if(ret!=out || load<P>(ret)!=expected || (p && !sameSlot(expected,p)))fail(false,"fleet read",id);
    }
    return ret;
}
void Destroy(P val) {
    if(ctx.p!=2 || !audit.start || badTable.load(std::memory_order_relaxed) ||
       P(_ReturnAddress())!=base+sdk::site::Micro_ClearCall+sdk::rt::Micro_callLength)return originalDestroy(val);
    P delta=val-value-audit.start;
    if(delta%stride || delta/stride>=audit.slots.size() || !audit.remaining ||
       !sameSlot(val-value,audit.at(U(delta/stride)))) {
        fail(false,"pre-destruction",0);return originalDestroy(val);
    }
    originalDestroy(val);
    for(size_t j=0;j<7;++j){
        const P a=val+j*span;
        if(load<P>(a,sdk::rt::CPdxArray_data) || load<U>(a,sdk::rt::CPdxArray_count)){
            fail(false,"post-destruction",0);break;
        }
    }
    ++ctx.table.n[Destroyed];--audit.remaining;
}
template<typename F> bool hook(P rva,F detour,F& original){
    return MH_CreateHook(reinterpret_cast<void*>(base+rva),reinterpret_cast<void*>(detour),
                         reinterpret_cast<void**>(&original))==MH_OK;
}
bool set(P rva,bool enable) {
    auto p=reinterpret_cast<void*>(base+rva);
    return (enable?MH_QueueEnableHook(p):MH_QueueDisableHook(p))==MH_OK;
}
#include "perf_target_wake.hpp"
} // namespace

void SetTargetWake(bool enable) { wake::requested.store(enable,std::memory_order_release); }

void Begin() {
    if(!OnTickThread())return;
    ctx.entered=true;
    ctx.c=craftMode.load(std::memory_order_acquire);
    ctx.p=tableMode.load(std::memory_order_acquire);
    ++tick;
    predicted.clear();
    if(ctx.p!=2)audit.start=0;
}
void BeforeShips() {
    if(ctx.p!=2 || badTable.load(std::memory_order_relaxed))return;
    if(audit.start && audit.remaining){fail(false,"previous clear",audit.remaining);return;}
    seal();
}
void ShipRead(const void* ship,const void* participants) {
    if(!checking.load(std::memory_order_acquire))return;
    U id=load<U>(P(ship),sdk::ent::CShip::fleet);
    P p=audit.find(id);
    shipReads.fetch_add(1,std::memory_order_relaxed);
    bool same=false;
    if(!p) {
        // No combat entry for an invalid/filtered fleet: the engine uses
        // a fresh empty stack object even with combat_no_copy enabled.
        shipMiss.fetch_add(1,std::memory_order_relaxed);
        same=participants && (P(participants)<audit.start || P(participants)>=audit.start+audit.slots.size()*stride)
            && empty(P(participants));
    } else if(!participants) same=false;
    else if(combat::Patched())same=sameSlot(audit.actual(p),p) && P(participants)==audit.actual(p)+value;
    else {
        same=sameSlot(audit.actual(p),p);
        // With the original deep copy, allocation identities need not match.
        for(size_t i=0;i<7;++i) {
            size_t offset=i*span+sdk::rt::CPdxArray_count;
            same= same && load<U>(P(participants),offset)==load<U>(p+value,offset);
        }
        same= same && load<uint16_t>(P(participants),tail)==load<uint16_t>(p+value,tail);
    }
    if(!same){
        if(!shipBad.fetch_add(1)) Log("micro: ship read MISMATCH fleet=%u found=%d shared=%d",
                                      id,p!=0,combat::Patched());
        state::Note(state::Id::MicroParticipant, state::Level::Locked, "ship_read");
        badTable.store(true);
    }
}
void End() {
    if(!ctx.entered)return;
    if(ctx.p==2)checking.store(false,std::memory_order_release);
    if(ctx.p)ctx.table.publish(tableTotal);
    if(ctx.c)ctx.craft.publish(craftTotal);
    ctx.c=ctx.p=0;
    ctx.entered=false;
    if(wake::ready)wake::Finish();
}

void Install(P image) {
    base=image;
    const bool parent=fingerprint(sdk::fn::CGameState_MicroUpdate, sdk::rt::CGameState_MicroUpdate_bytes, sdk::rt::CGameState_MicroUpdate_fingerprint);
    wake::Install(parent);
    craftReady=parent &&
        fingerprint(sdk::fn::Micro_Craft, sdk::rt::Micro_Craft_bytes, sdk::rt::Micro_Craft_fingerprint) &&
        fingerprint(sdk::fn::Micro_GetModifier, sdk::rt::Micro_GetModifier_bytes, sdk::rt::Micro_GetModifier_fingerprint) &&
        fingerprint(sdk::fn::Micro_CraftLimit, sdk::rt::Micro_CraftLimit_bytes, sdk::rt::Micro_CraftLimit_fingerprint) &&
        call(sdk::site::Micro_CraftCall,sdk::fn::Micro_Craft) &&
        hook(sdk::fn::Micro_Craft,Craft,originalCraft);
    tableReady=parent &&
        fingerprint(sdk::fn::Micro_Insert, sdk::rt::Micro_Insert_bytes, sdk::rt::Micro_Insert_fingerprint) &&
        fingerprint(sdk::fn::Micro_Move, sdk::rt::Micro_Move_bytes, sdk::rt::Micro_Move_fingerprint) &&
        fingerprint(sdk::fn::Micro_SwapArray, sdk::rt::Micro_SwapArray_bytes, sdk::rt::Micro_SwapArray_fingerprint) &&
        fingerprint(sdk::fn::CShipUpdateParallelFunc_operator, sdk::rt::CShipUpdateParallelFunc_operator_bytes, sdk::rt::CShipUpdateParallelFunc_operator_fingerprint) &&
        call(sdk::site::Micro_InsertCall,sdk::fn::Micro_Insert) &&
        hook(sdk::fn::Micro_Insert,Insert,originalInsert);
    checksReady=tableReady &&
        fingerprint(sdk::fn::Micro_Find, sdk::rt::Micro_Find_bytes, sdk::rt::Micro_Find_fingerprint) &&
        fingerprint(sdk::fn::Micro_Destroy, sdk::rt::Micro_Destroy_bytes, sdk::rt::Micro_Destroy_fingerprint) &&
        call(sdk::site::Micro_FindCall,sdk::fn::Micro_Find) &&
        call(sdk::site::Micro_ClearCall,sdk::fn::Micro_Destroy) &&
        hook(sdk::fn::Micro_Find,Find,originalFind) &&
        hook(sdk::fn::Micro_Destroy,Destroy,originalDestroy);
    state::Check(state::Id::MicroCarrier, craftReady);
    state::Check(state::Id::MicroParticipant, tableReady);
    state::Check(state::Id::CheckParticipant, checksReady, "reader_check");
    Log("micro: validated craft=%d participant=%d readers=%d (failed checks stay off)",craftReady,tableReady,checksReady);
}
void Apply(int c,int p,bool body_enabled) {
    if(!craftReady || c<0 || c>2)c=0;
    if(!tableReady || p<0 || p>2 || (p==2 && !(checksReady&&body_enabled)))p=0;
    int oldC=craftMode.load(),oldP=tableMode.load();
    if(oldC==c && oldP==p)return;
    bool ok=true;
    if(bool(oldC)!=bool(c))ok &= set(sdk::fn::Micro_Craft,c!=0);
    if(bool(oldP)!=bool(p))ok &= set(sdk::fn::Micro_Insert,p!=0);
    if((oldP==2)!=(p==2)) {
        ok &= set(sdk::fn::Micro_Find,p==2);
        ok &= set(sdk::fn::Micro_Destroy,p==2);
    }
    if(!ok || MH_ApplyQueued()!=MH_OK){
        state::Note(state::Id::MicroParticipant, state::Level::Locked, "hook_switch");
        state::Note(state::Id::MicroCarrier, state::Level::Locked, "hook_switch");
        Log("micro: could not switch hooks; both modes bypassed");
        badTable=true;badCraft=true;p=c=0;
    }
    craftMode=c;tableMode=p;
    Log("micro: carrier_full_fastpath=%d participant_empty_build=%d",c,p);
}

std::string Stats(double ms_per_cycle) {
    std::string s;
    auto show=[&](const char* label,int mode,const Total& t,bool participant){
        s+=label;s+="="+std::to_string(mode)+"(";
        for(int i=0;i<CountEnd;++i){
            if(i>=Invalid && (participant!=(i>=Nonempty)) && i!=Invalid)continue;
            if(i)s+=" ";
            const N count=t[i].load(std::memory_order_relaxed);
            s+=names[i];s+="="+std::to_string(count);
        }
        N samples=t[Sample].load();
        s+=" guard_ns="+std::to_string(samples?t[Cycles].load()*ms_per_cycle*1e6/samples:0);
        if(participant)s+=" ship_reads="+std::to_string(shipReads.load())+" missing="+std::to_string(shipMiss.load())+" ship_mismatch="+std::to_string(shipBad.load());
        s+=" disabled="+std::to_string(int(participant?badTable.load():badCraft.load()))+")";
    };
    show("carrier_full_fastpath",craftMode.load(),craftTotal,false);
    s+=" | ";
    show("participant_empty_build",tableMode.load(),tableTotal,true);
    s+=" | "+wake::Status();
    return s;
}
} // namespace perf::micro
