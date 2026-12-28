// Included in perf_tweaks.cpp's private namespace. Narrowly target the AI's
// planet pass, never the GUI, scripted predicates or the general rule reader.
namespace decision_prefix {
using P=uintptr_t;
using U=uint32_t;
using N=uint64_t;
using B=uint8_t;
using TargetFn=P(*)(P,N);
using AllowedFn=B(*)(P,P,B,P);
P image;
TargetFn target;
AllowedFn allowed;
bool installed;
std::atomic<int> requested{};
std::atomic<bool> disabled{};
std::atomic<N> total{},eligible{},asked{},hits{},checked{},diff{},randomDiff{},outputDiff{},ownerDiff{};

template<class T> __forceinline T rd(P p,ptrdiff_t at=0) {
    T v; memcpy(&v,reinterpret_cast<const void*>(p+at),sizeof v); return v;
}
bool body(P address,U n,U expected) {
    U h=2166136261u;
    for(U j=0;j<n;++j)h=(h^rd<B>(address,j))*16777619u;
    return h==expected;
}
bool call(P site,P fn) {
    return rd<B>(image+site)==sdk::rt::Decision_call_opcode &&
        site+sdk::rt::Decision_call_size+rd<int32_t>(image+site,sdk::rt::Decision_call_disp)==fn;
}
P slot(P db,U id) {
    if(!db || id==~U(0))return 0;
    const U k=id & sdk::rt::TPdxRef_index_mask;
    if(k>=rd<U>(db,sdk::rt::TPdxRefDatabase_capacity))return 0;
    const P a=rd<P>(db,sdk::rt::TPdxRefDatabase_slots);
    return a?a+k*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object:0;
}
bool leaf(P fn,U want) {
    return fn && (U(rd<uint16_t>(fn))|(U(rd<B>(fn,sizeof(uint16_t)))<<16))==want;
}
P validator(P country) {
    return rd<P>(rd<P>(country,sdk::rt::Decision_country_valid),sdk::rt::Decision_country_slot);
}
struct Scan {
    P closure,ai,planet,system,owner,planetSlot,systemSlot,ownerSlot;
    U id,systemId,ownerId,queries,hit,bad,rng,output,wrongOwner;
    int arm;
    bool ready;
};
thread_local Scan* current;
struct CurrentScan {
    Scan* old;
    explicit CurrentScan(Scan* p):old(current){current=p;}
    ~CurrentScan(){current=old;}
};
// Prevalidate the concrete planet implementation and both possible
// IsValid calls. Resolve only the compulsory getters: no decisions run here.
bool prepare(Scan& s) {
    const P db=rd<P>(image,sdk::rt::Decision_planetdb);
    s.planetSlot=slot(db,s.id);
    if(!s.planetSlot || !(s.planet=rd<P>(s.planetSlot)) ||
       rd<U>(s.planet,sdk::rt::CPlanet_id)!=s.id ||
       rd<P>(s.planet,sdk::rt::Decision_member)!=image+sdk::rt::Decision_vtable ||
       rd<U>(s.planet,sdk::rt::Decision_owner)!=~U(0))return false;
    const P none=rd<P>(image,sdk::rt::Decision_null);
    const P countries=rd<P>(image,sdk::rt::Decision_countrydb);
    if(!none || !countries ||
       rd<U>(countries,sdk::rt::TPdxRefDatabase_capacity)>sdk::rt::TPdxRef_index_mask ||
       !leaf(validator(none),sdk::rt::Decision_false_leaf))return false;
    s.systemId=rd<U>(s.planet,sdk::rt::Decision_system);
    s.systemSlot=slot(rd<P>(image,sdk::rt::Decision_systemdb),s.systemId);
    if(!s.systemSlot || !(s.system=rd<P>(s.systemSlot)) ||
       rd<U>(s.system,sdk::rt::CGalacticObject_id)!=s.systemId)return false;
    s.ownerId=rd<U>(s.system,sdk::rt::Decision_system_owner);
    s.ownerSlot=slot(countries,s.ownerId);
    if(!s.ownerSlot || !(s.owner=rd<P>(s.ownerSlot)) ||
       rd<U>(s.owner,sdk::rt::CCountry_id)!=s.ownerId ||
       !leaf(validator(s.owner),sdk::rt::Decision_true_leaf))return false;
    const P module=rd<P>(s.closure);
    s.ai=module?rd<P>(module,sdk::rt::Decision_ai):0;
    return s.ai && rd<P>(s.closure,sdk::rt::Decision_pick) &&
        rd<P>(s.closure,sdk::rt::Decision_score) && rd<P>(s.closure,sdk::rt::Decision_targetRef);
}
// The databases and code are immutable during the parallel country pass.
// Even so recheck the full references, not just slot numbers, and fail
// closed for the rest of the scan if a carrier or its authority changes.
bool unchanged(const Scan& s,P scope) {
    return rd<N>(scope,sdk::rt::CEventScope_type)==sdk::rt::Decision_type &&
        rd<U>(scope,sdk::rt::CEventScope_id)==s.id &&
        rd<P>(s.planetSlot)==s.planet && rd<U>(s.planet,sdk::rt::CPlanet_id)==s.id &&
        rd<U>(s.planet,sdk::rt::Decision_owner)==~U(0) &&
        rd<U>(s.planet,sdk::rt::Decision_system)==s.systemId &&
        rd<P>(s.systemSlot)==s.system && rd<U>(s.system,sdk::rt::CGalacticObject_id)==s.systemId &&
        rd<U>(s.system,sdk::rt::Decision_system_owner)==s.ownerId &&
        rd<P>(s.ownerSlot)==s.owner && rd<U>(s.owner,sdk::rt::CCountry_id)==s.ownerId;
}
struct Witness {
    N score,pick,ref,scopeRng,aiRng;
    U queue;
};
Witness witness(const Scan& s,P scope) {
    const P ref=rd<P>(s.closure,sdk::rt::Decision_targetRef);
    return {rd<N>(rd<P>(s.closure,sdk::rt::Decision_score)),
            rd<P>(rd<P>(s.closure,sdk::rt::Decision_pick)),
            N(rd<U>(ref)) | N(rd<B>(ref,sizeof(U)))<<32,
            rd<N>(scope,sdk::rt::Decision_scope_rng),rd<N>(s.ai,sdk::rt::Decision_cursor),
            rd<U>(s.ai,sdk::rt::FleetSource_aiQueue)};
}
__declspec(noinline) B verify(Scan& s,P def,P scope,B flag,P reason) {
    const auto a=witness(s,scope);
    const B v=allowed(def,scope,flag,reason); // exactly once, no shadow effects
    const auto b=witness(s,scope);
    bool randChange=a.scopeRng!=b.scopeRng || a.aiRng!=b.aiRng;
    bool outChange=a.pick!=b.pick || a.score!=b.score || a.ref!=b.ref || a.queue!=b.queue;
    bool ownerChange=!unchanged(s,scope);
    s.rng+=randChange;s.output+=outChange;s.wrongOwner+=ownerChange;
    if(v || randChange || outChange || ownerChange) {
        ++s.bad;s.ready=false;
        if(!disabled.exchange(true)) {
            state::Note(state::Id::DecisionPrefix,state::Level::Locked,
                randChange ? "rng_mismatch" : outChange ? "output_mismatch" :
                ownerChange ? "owner_mismatch" : "answer_mismatch");
            Log("decision_prefix mismatch: day=%u planet=%u answer=%u rng=%d output=%d owner=%d",
                ReadGameDay(),s.id,U(v),int(randChange),int(outChange),int(ownerChange));
        }
    }
    return v;
}
B Allowed(P def,P scope,B flag,P reason) {
    Scan* s=current;
    if(!s || reason || !scope || !def ||
       P(_ReturnAddress())!=image+sdk::site::Decision_Ask+sdk::rt::Decision_call_size)
        return allowed(def,scope,flag,reason);
    ++s->queries;
    if(!s->ready || !rd<B>(def,sdk::rt::Decision_require) || rd<B>(def,sdk::rt::Decision_disabled))
        return allowed(def,scope,flag,reason);
    if(!unchanged(*s,scope)) {
        s->ready=false;
        return allowed(def,scope,flag,reason);
    }
    // A system owner may pass the first check, but the second one needs
    // the planet's own owner. Its invalid reference forces false before
    // colonization, tech, scripted potential or the allowed block.
    ++s->hit;
    if(s->arm==2)return verify(*s,def,scope,flag,reason);
    return 0;
}

P Target(P scan,N pair) {
    int mode=requested.load(std::memory_order_relaxed);
    if(!mode || current || !scan || disabled.load(std::memory_order_relaxed) ||
       P(_ReturnAddress())!=image+sdk::site::Decision_Planet+sdk::rt::Decision_call_size ||
       B(pair>>32)!=0 || !ai::InCountryUpdate() || !ai::PhaseGeneration()) {
        CurrentScan suspended(nullptr);
        return target(scan,pair);
    }
    Scan s{};s.closure=scan;s.id=U(pair);
    s.arm=mode;
    s.ready=mode!=0 && prepare(s);
    P v;
    {CurrentScan here(&s);v=target(scan,pair);}
    ++total;
    asked.fetch_add(s.queries,std::memory_order_relaxed);
    if(s.hit) {
        ++eligible;hits+=s.hit;
        if(mode==2)checked+=s.hit;
    }
    if(s.bad){diff+=s.bad;randomDiff+=s.rng;ownerDiff+=s.wrongOwner;outputDiff+=s.output;}
    return v;
}
bool validCode() {
    const P vt=image+sdk::rt::Decision_vtable;
    const P valid=rd<P>(vt,sdk::rt::Decision_valid_slot);
    // The checked receiver-adjusting thunk ends in a relative jump.
    // Its own hash does not cover a replacement at the destination.
    if(!valid || !body(valid,sdk::rt::Decision_PlanetValid_bytes,sdk::rt::Decision_PlanetValid_fnv))
        return false;
    const P next=valid+sdk::rt::Decision_PlanetValid_bytes;
    if(!leaf(next+rd<int32_t>(next-sizeof(int32_t)),sdk::rt::Decision_true_leaf))return false;
    return body(image+sdk::fn::Decision_Outer,sdk::rt::Decision_Outer_bytes,sdk::rt::Decision_Outer_fnv) &&
        body(image+sdk::fn::Decision_Target,sdk::rt::Decision_Target_bytes,sdk::rt::Decision_Target_fnv) &&
        body(image+sdk::fn::Decision_Allowed,sdk::rt::Decision_Allowed_bytes,sdk::rt::Decision_Allowed_fnv) &&
        body(image+sdk::fn::Decision_Potential,sdk::rt::Decision_Potential_bytes,sdk::rt::Decision_Potential_fnv) &&
        body(image+sdk::fn::Decision_Effective,sdk::rt::Decision_Effective_bytes,sdk::rt::Decision_Effective_fnv) &&
        body(image+sdk::fn::Decision_Carrier,sdk::rt::Decision_Carrier_bytes,sdk::rt::Decision_Carrier_fnv) &&
        body(rd<P>(vt,sdk::rt::Decision_owner_slot),sdk::rt::Decision_OwnerGetter_bytes,sdk::rt::Decision_OwnerGetter_fnv) &&
        body(rd<P>(vt,sdk::rt::Decision_system_slot),sdk::rt::Decision_SystemGetter_bytes,sdk::rt::Decision_SystemGetter_fnv) &&
        call(sdk::site::Decision_Planet,sdk::fn::Decision_Target) &&
        call(sdk::site::Decision_Ask,sdk::fn::Decision_Allowed) &&
        call(sdk::site::Decision_Check,sdk::fn::Decision_Potential) &&
        call(sdk::site::Decision_Resolve,sdk::fn::Decision_Effective) &&
        call(sdk::site::Decision_Get,sdk::fn::Decision_Carrier);
}
template<class T> bool bind(P pc,T intercept,T& original) {
    return MH_CreateHook((void*)(image+pc),(void*)intercept,(void**)&original)==MH_OK;
}
bool Install(P baseAddress) {
    image=baseAddress;
    installed=validCode() && bind(sdk::fn::Decision_Target,Target,target) &&
        bind(sdk::fn::Decision_Allowed,Allowed,allowed) &&
        perf::EnableHook((void*)(image+sdk::fn::Decision_Allowed))==MH_OK &&
        perf::EnableHook((void*)(image+sdk::fn::Decision_Target))==MH_OK;
    Log("decision_prefix validated=%d",int(installed));
    return installed;
}
void Apply(int arm) {
    bool accept=arm==1||arm==2;
    requested.store(installed&&accept?arm:0,std::memory_order_release);
}
std::string Stats() {
    char buf[320];
    snprintf(buf,sizeof(buf),"decision_prefix=%d(targets=%llu eligible=%llu calls=%llu hits=%llu checked=%llu mismatch=%llu rng=%llu output=%llu owner=%llu disabled=%d)",
        requested.load(),total.load(),eligible.load(),asked.load(),hits.load(),checked.load(),diff.load(),
        randomDiff.load(),outputDiff.load(),ownerDiff.load(),int(disabled.load()||!installed));
    return buf;
}
} // namespace decision_prefix
