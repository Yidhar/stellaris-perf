// Included in sources::pure. Fingerprints run before queued detours are enabled.
inline bool ValidateTrees(P ip) {
    return
        body(ip+sdk::fn::WormTree_Exists,sdk::rt::WormTree_Exists_bytes,sdk::rt::WormTree_Exists_fingerprint) &&
        body(ip+sdk::fn::WormTree_Validate,sdk::rt::WormTree_Validate_bytes,sdk::rt::WormTree_Validate_fingerprint) &&
        body(ip+sdk::fn::WormTree_Mask,sdk::rt::WormTree_Mask_bytes,sdk::rt::WormTree_Mask_fingerprint) &&
        body(ip+sdk::fn::WormTree_Closed,sdk::rt::WormTree_Closed_bytes,sdk::rt::WormTree_Closed_fingerprint) &&
        body(ip+sdk::fn::WormTree_War,sdk::rt::WormTree_War_bytes,sdk::rt::WormTree_War_fingerprint) &&
        body(ip+sdk::fn::WormTree_Country,sdk::rt::WormTree_Country_bytes,sdk::rt::WormTree_Country_fingerprint) &&
        body(ip+sdk::rt::WormTree_Always,sdk::rt::WormTree_Always_bytes,sdk::rt::WormTree_Always_fingerprint) &&
        body(ip+sdk::rt::WormTree_ContextMask,sdk::rt::WormTree_ContextMask_bytes,sdk::rt::WormTree_ContextMask_fingerprint) &&
        body(ip+sdk::fn::CTrigger_Evaluate,sdk::rt::WormTree_Eval_bytes,sdk::rt::WormTree_Eval_fingerprint) &&
        body(ip+sdk::fn::CTrigger_IsScopeOk,sdk::rt::WormTree_Scope_bytes,sdk::rt::WormTree_Scope_fingerprint) &&
        body(ip+sdk::fn::CAndTrigger_ActualEvaluate,sdk::rt::WormTree_And_bytes,sdk::rt::WormTree_And_fingerprint) &&
        body(ip+sdk::fn::COrTrigger_ActualEvaluate,sdk::rt::WormTree_Or_bytes,sdk::rt::WormTree_Or_fingerprint) &&
        body(ip+sdk::fn::CNorTrigger_ActualEvaluate,sdk::rt::WormTree_Not_bytes,sdk::rt::WormTree_Not_fingerprint) &&
        body(ip+sdk::fn::CScriptedTrigger_ActualEvaluate,sdk::rt::WormTree_Scripted_bytes,sdk::rt::WormTree_Scripted_fingerprint) &&
        body(ip+sdk::fn::CIsCountryTypeTrigger_ActualEvaluate,sdk::rt::WormTree_Type_bytes,sdk::rt::WormTree_Type_fingerprint) &&
        body(ip+sdk::fn::CContextTrigger_Evaluate,sdk::rt::WormTree_Context_bytes,sdk::rt::WormTree_Context_fingerprint) &&
        body(ip+sdk::fn::CEventTarget_GetScope,sdk::rt::WormTree_Target_bytes,sdk::rt::WormTree_Target_fingerprint);
}

// Match the complete effective tree, including short-circuited children. A
// matched vptr is not enough: check all dispatch slots and reject every map.
// Only direct FROM / ROOT, never a saved target, a suffix or a fallback.
struct WormTree {
    P ip;
    bool node(P p,P vt,P actual,P mask=sdk::fn::Market_ZeroMask,
              P any=sdk::rt::BypassOnce_no,P eval=sdk::fn::CTrigger_Evaluate) const {
        if(!p || readAt<P>(p)!=ip+vt || readAt<Byte>(p,sdk::rt::CTrigger_owns_map) ||
           readAt<P>(p,sdk::rt::CTrigger_map))return false;
        auto slot=[&](int n){return readAt<P>(ip+vt,n*sizeof(P))-ip;};
        return slot(sdk::vt::CTrigger_Evaluate)==eval &&
               slot(sdk::vt::CTrigger_ActualEvaluate)==actual &&
               slot(sdk::vt::CTrigger_IsScopeOk)==sdk::fn::CTrigger_IsScopeOk &&
               slot(sdk::vt::CTrigger_GetSupportedScopes)==mask &&
               slot(sdk::vt::CTrigger_AnyScope)==any;
    }
    static bool target(P p,K tag){
        return p && readAt<K>(p,sdk::rt::WormTree_tag)==tag &&
               !readAt<P>(p,sdk::rt::WormTree_next) &&
               !readAt<Byte>(p,sdk::rt::CEventTarget_is_event_target);
    }
    static K count(P p){return readAt<K>(p,sdk::rt::CTrigger_children+sdk::rt::CPdxArray_count);}
    static P list(P p,K n){
        return count(p)==n?readAt<P>(p,sdk::rt::CTrigger_children+sdk::rt::CPdxArray_data):0;
    }
    static P child(P a,K i=0){return a?readAt<P>(a,i*sizeof(P)):0;}
    P single(P p,P vt,P bodyRva=sdk::fn::CAndTrigger_ActualEvaluate)const{
        return node(p,vt,bodyRva)?child(list(p,1)):0;
    }
    P negated(P p)const{return single(p,sdk::rt::BypassOnce_CNorTrigger0,sdk::fn::CNorTrigger_ActualEvaluate);}
    P from(P p)const{
        if(!node(p,sdk::rt::WormTree_ContextVT,sdk::fn::CAndTrigger_ActualEvaluate,
                 sdk::rt::WormTree_ContextMask,sdk::rt::BypassOnce_standardEnabled,sdk::fn::CContextTrigger_Evaluate) ||
           !target(readAt<P>(p,sdk::rt::WormTree_context),sdk::rt::WormTree_From))return 0;
        return child(list(p,1));
    }
    bool countryType(P p)const{
        return node(p,sdk::rt::Market_CIsCountryTypeTrigger_vtable,sdk::fn::CIsCountryTypeTrigger_ActualEvaluate,
                    sdk::rt::BypassOnce_countryMask) && readAt<P>(p,sdk::rt::Market_predicate_definition);
    }
    // Only the two observed levels of Boolean scripted country-type tests.
    bool types(P p,bool outer)const{
        if(!node(p,sdk::rt::Market_CScriptedTrigger_vtable,sdk::fn::CScriptedTrigger_ActualEvaluate,
                 sdk::fn::Market_ZeroMask,sdk::rt::BypassOnce_standardEnabled) ||
           readAt<Byte>(p,sdk::rt::CScriptedTrigger_mode)!=sdk::rt::Market_script_direct)return false;
        const P choice=single(readAt<P>(p,sdk::rt::CScriptedTrigger_inner),sdk::rt::WormTree_InnerVT);
        if(!node(choice,sdk::rt::BypassOnce_COrTrigger0,sdk::fn::COrTrigger_ActualEvaluate))return false;
        const P args=list(choice,outer?4:2);
        return countryType(child(args)) && countryType(child(args,1)) &&
               (!outer || (countryType(child(args,2)) && types(child(args,3),false)));
    }
    bool gate(P type)const{
        const P lit=single(type+sdk::rt::BypassOnce_Potential_root,sdk::rt::CAndTrigger_vtable);
        if(!node(lit,sdk::rt::WormTree_AlwaysVT,sdk::rt::WormTree_Always) ||
           readAt<Byte>(lit,sdk::rt::WormTree_truth)!=1)return false;
        const P use=type+sdk::rt::BypassOnce_Country_root;
        if(!node(use,sdk::rt::CAndTrigger_vtable,sdk::fn::CAndTrigger_ActualEvaluate))return false;
        if(!count(use))return true;  // Vanilla.
        const P args=list(use,2);
        const P choice=single(child(args),sdk::rt::WormTree_CustomVT);
        if(!node(choice,sdk::rt::BypassOnce_COrTrigger0,sdk::fn::COrTrigger_ActualEvaluate) ||
           !countryType(negated(single(child(args,1),sdk::rt::WormTree_HiddenVT))))return false;
        const P cases=list(choice,4);
        const P exists=negated(child(cases)),closed=negated(from(child(cases,1))),war=from(child(cases,2));
        return node(exists,sdk::rt::WormTree_ExistsVT,sdk::fn::WormTree_Exists) &&
               target(exists+sdk::rt::WormTree_exists,sdk::rt::WormTree_From) &&
               node(closed,sdk::rt::WormTree_ClosedVT,sdk::fn::WormTree_Closed,sdk::rt::BypassOnce_countryMask) &&
               target(closed+sdk::rt::WormTree_ClosedArg,sdk::rt::WormTree_Root) &&
               node(war,sdk::rt::WormTree_WarVT,sdk::fn::WormTree_War,sdk::rt::BypassOnce_countryMask) &&
               target(war+sdk::rt::WormTree_WarArg,sdk::rt::WormTree_Root) &&
               types(from(child(cases,3)),true);
    }
};

bool closedReady=false;
#include "wormhole_closed.hpp"

inline bool pairedTrees(P ip,P type,P traveler,P owner){
    if(!type || !traveler || owner==~P(0) || readAt<Byte>(ip,sdk::glob::g_ScriptProfiler) ||
       !WormTree{ip}.gate(type))return false;
    // Vanilla has no country test. No owner means no FROM: NOT exists
    // succeeds; the OR never attempts an invalid context switch.
    if(!owner || !WormTree::count(type+sdk::rt::BypassOnce_Country_root))return true;
    // Closed borders can reach HasBorders. Only accept a verified
    // rule and a read-only relationship path; never guess its result.
    const P rel=worm_lock::Relation(ip,owner,traveler);
    return rel && (!(readAt<K>(rel,sdk::rt::WormTree_flags)&sdk::rt::WormTree_closedBit) ||
                   (closedReady && autodesign::MarketAllowed() && closedPure(ip,owner,traveler)));
}
