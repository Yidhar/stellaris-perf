// Included from perf_fleet_sources.hpp. Eligibility only: never evaluate a
// trigger twice and never substitute the answer to a different endpoint.
namespace pure {
using P=uintptr_t; using K=uint32_t; using Byte=uint8_t;
template<class T> inline T readAt(P obj,ptrdiff_t at=0){
    T v;memcpy(&v,reinterpret_cast<const void*>(obj+at),sizeof v);return v;
}
inline bool body(P start,size_t n,K expected){
    K h=2166136261u;
    for(size_t j=0;j<n;++j)h=(h^readAt<Byte>(start,j))*16777619u;
    return h==expected;
}
// Once on installation, before any of the game's queued hooks are enabled.
inline bool Validate(P baseIP) {
    return body(baseIP+sdk::fn::BypassOnce_Tech,sdk::rt::BypassOnce_Tech_bytes,sdk::rt::BypassOnce_Tech_fingerprint) &&
        body(baseIP+sdk::fn::BypassOnce_Explore,sdk::rt::BypassOnce_Explore_bytes,sdk::rt::BypassOnce_Explore_fingerprint) &&
        body(baseIP+sdk::fn::BypassOnce_Potential,sdk::rt::BypassOnce_Potential_bytes,sdk::rt::BypassOnce_Potential_fingerprint) &&
        body(baseIP+sdk::fn::BypassOnce_Country,sdk::rt::BypassOnce_Country_bytes,sdk::rt::BypassOnce_Country_fingerprint) &&
        body(baseIP+sdk::fn::BypassOnce_Lock,sdk::rt::BypassOnce_Lock_bytes,sdk::rt::BypassOnce_Lock_fingerprint) &&
        body(baseIP+sdk::fn::BypassOnce_Locked,sdk::rt::BypassOnce_Locked_bytes,sdk::rt::BypassOnce_Locked_fingerprint) &&
        body(baseIP+sdk::rt::BypassOnce_techDispatch,sdk::rt::BypassOnce_techDispatch_bytes,sdk::rt::BypassOnce_techDispatch_fingerprint) &&
        body(baseIP+sdk::rt::BypassOnce_standardEnabled,sdk::rt::BypassOnce_standardEnabled_bytes,sdk::rt::BypassOnce_standardEnabled_fingerprint) &&
        body(baseIP+sdk::fn::Auto_And,sdk::rt::Auto_And_bytes,sdk::rt::Auto_And_fingerprint) &&
        body(baseIP+sdk::fn::Auto_Tech,sdk::rt::Auto_Tech_bytes,sdk::rt::Auto_Tech_fingerprint);
}
inline P resolve(P database,K key,ptrdiff_t idOffset){
    const K idx=key&sdk::rt::TPdxRef_index_mask;
    if(!database||key==~K(0)||idx>=readAt<K>(database,sdk::rt::TPdxRefDatabase_capacity))return 0;
    const P slots=readAt<P>(database,sdk::rt::TPdxRefDatabase_slots);
    if(!slots)return 0;
    const P p=readAt<P>(slots,idx*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object);
    return p&&readAt<K>(p,idOffset)==key?p:0;
}
inline bool hasPlainPrereqs(P ip,P country,P type){
    const auto m=readAt<P>(country,sdk::rt::BypassOnce_technology);
    if(!m)return false;
    const P vt=readAt<P>(m);
    if(!vt || readAt<P>(vt,sdk::rt::BypassOnce_active)!=ip+sdk::rt::BypassOnce_standardEnabled)return false;
    // Some countries use the no-restriction module. Both virtual calls are
    // exactly the same fingerprinted constant-true leaf, not just equal answers.
    const P how=readAt<P>(vt,sdk::rt::BypassOnce_test);
    if(how==ip+sdk::rt::BypassOnce_standardEnabled)return true;
    if(vt!=ip+sdk::rt::BypassOnce_techTable || how!=ip+sdk::rt::BypassOnce_techDispatch ||
       readAt<P>(m,sdk::rt::BypassOnce_techOwner)!=country)return false;
    const P root=type+sdk::rt::BypassOnce_prereqs;
    constexpr ptrdiff_t check=sdk::vt::AutoPrereq_check*sizeof(P);
    if(readAt<P>(readAt<P>(root),check)!=ip+sdk::fn::Auto_And)return false;
    const K n=readAt<K>(root,sdk::rt::AutoAnd_n);
    if(!n)return true;
    const P a=readAt<P>(root,sdk::rt::AutoAnd_data);
    if(!a || n>8)return false;
    for(K j=0;j<n;++j){
        const P node=readAt<P>(a,j*sizeof(P));
        if(!node || readAt<P>(readAt<P>(node),check)!=ip+sdk::fn::Auto_Tech ||
           !readAt<P>(node,sdk::rt::AutoTech_tech))return false;
    }
    return true;
}
// Inspect both trees structurally, including branches short-circuited by the
// current answer. Scope is always the country. Do not follow scripted/context
// changes, tooltip wrappers, parameter maps or unrecognised leaves.
inline bool readonlyTree(P ip,P p,unsigned depth,unsigned& budget){
    if(!p || depth>8 || !budget)return false;
    --budget;
    const auto v=readAt<P>(p),k=v-ip;
    if(!v || readAt<Byte>(p,sdk::rt::CTrigger_owns_map) || readAt<P>(p,sdk::rt::CTrigger_map))return false;
    const auto slot=[&](int i){return readAt<P>(v,sizeof(P)*i)-ip;};
    if(slot(sdk::vt::CTrigger_Evaluate)!=sdk::fn::CTrigger_Evaluate ||
       slot(sdk::vt::CTrigger_IsScopeOk)!=sdk::fn::CTrigger_IsScopeOk ||
       slot(sdk::vt::CTrigger_AnyScope)!=sdk::rt::BypassOnce_no)return false;
    const auto actual=slot(sdk::vt::CTrigger_ActualEvaluate);
    const auto mask=slot(sdk::vt::CTrigger_GetSupportedScopes);
    const bool andRoot=k==sdk::rt::CAndTrigger_vtable && actual==sdk::fn::CAndTrigger_ActualEvaluate;
    if(!depth && !andRoot)return false;
    if(!andRoot &&
       !(k==sdk::rt::BypassOnce_COrTrigger0 && actual==sdk::fn::COrTrigger_ActualEvaluate) &&
       !((k==sdk::rt::BypassOnce_CNorTrigger0||k==sdk::rt::BypassOnce_CNorTrigger1) && actual==sdk::fn::CNorTrigger_ActualEvaluate) &&
       !(k==sdk::rt::BypassOnce_CNandTrigger0 && actual==sdk::fn::CNandTrigger_ActualEvaluate))
        return k==sdk::rt::Market_CIsCountryTypeTrigger_vtable && actual==sdk::fn::CIsCountryTypeTrigger_ActualEvaluate &&
               mask==sdk::rt::BypassOnce_countryMask && readAt<P>(p,sdk::rt::Market_predicate_definition)!=0;
    if(mask!=sdk::fn::Market_ZeroMask)return false;
    const auto n=readAt<K>(p,sdk::rt::CTrigger_children+sdk::rt::CPdxArray_count);
    if(!n)return true;
    const auto a=readAt<P>(p,sdk::rt::CTrigger_children+sdk::rt::CPdxArray_data);
    if(!a || n>budget)return false;
    for(K i=0;i<n;++i)if(!readonlyTree(ip,readAt<P>(a,i*sizeof(P)),depth+1,budget))return false;
    return true;
}
enum Reason {Ok, Debug, Identity, Lock, Exploration, Tech, Potential, Country, Owner, System, Relation, Fault};
inline Reason Inspect(P ip,P bp,P c){
    if(!bp||!c||readAt<Byte>(ip,sdk::glob::g_ScriptProfiler)||readAt<Byte>(ip,sdk::glob::AuraFleet_HostilityOverride))return Debug;
    const K id=readAt<K>(bp,sdk::rt::CBypass_id),self=readAt<K>(c,sdk::rt::CCountry_id);
    const P type=readAt<P>(bp,sdk::ent::CBypass::type),countries=readAt<P>(ip,sdk::db::CCountry);
    if(!type||resolve(readAt<P>(ip,sdk::glob::TPdxRef_CBypass_pDatabase),id,sdk::rt::CBypass_id)!=bp ||
       resolve(countries,self,sdk::rt::CCountry_id)!=c)return Identity;
    // Both direct and linked locks can enter diplomacy. Never cache those.
    if(readAt<K>(bp,sdk::ent::CBypass::lock_country)!=~K(0) ||
       readAt<K>(bp,sdk::ent::CBypass::linked_to)!=~K(0))return Lock;
    if(readAt<Byte>(type,sdk::rt::BypassOnce_requireExplore))return Exploration;
    if(!hasPlainPrereqs(ip,c,type))return Tech;
    unsigned budget=48;
    if(!readonlyTree(ip,type+sdk::rt::BypassOnce_Potential_root,0,budget))return Potential;
    if(!readonlyTree(ip,type+sdk::rt::BypassOnce_Country_root,0,budget))return Country;
    if(readAt<K>(bp,sdk::rt::BypassOnce_sourceKind)!=sdk::rt::BypassOnce_mega)return Owner;
    const P mega=resolve(readAt<P>(ip,sdk::db::CMegaStructure),readAt<K>(bp,sdk::rt::BypassOnce_sourceID),sdk::rt::CMegaStructure_id);
    if(!mega)return Owner;
    const auto sys=readAt<K>(bp,sdk::rt::BypassOnce_system);
    if(!resolve(readAt<P>(ip,sdk::db::CGalacticObject),sys,sdk::rt::CGalacticObject_id) ||
       (sys&sdk::rt::TPdxRef_index_mask)>=readAt<K>(c,sdk::rt::FleetSource_systemCount))return System;
    // Bound both possible table lookups before accepting this entry. The
    // hostilities lookup uses the *owner's* row and the traveler's index.
    const K owner=readAt<K>(mega,sdk::ent::CMegaStructure::owner);
    if(owner==~K(0) || owner==self)return Ok;
    const P controller=resolve(countries,owner,sdk::rt::CCountry_id);
    if(!controller || (self&sdk::rt::TPdxRef_index_mask)>=readAt<K>(controller,sdk::rt::FleetSource_relationCount))return Relation;
    return Ok;
}
inline Reason Classify(P ip,P bp,P country){
    __try{return Inspect(ip,bp,country);}
    __except(EXCEPTION_EXECUTE_HANDLER){return Fault;}
}
inline bool IsPure(P ip,P bp,P country){return Classify(ip,bp,country)==Ok;}
} // namespace pure
