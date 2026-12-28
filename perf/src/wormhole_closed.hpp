// In pure, after WormTree. No virtual calls and no second evaluation.
inline bool ValidateClosed(P ip){
    return
        body(ip+sdk::fn::WormClosed_MayClose,sdk::rt::WormClosed_MayClose_bytes,sdk::rt::WormClosed_MayClose_fingerprint) &&
        body(ip+sdk::fn::WormClosed_HasBorders,sdk::rt::WormClosed_HasBorders_bytes,sdk::rt::WormClosed_HasBorders_fingerprint) &&
        body(ip+sdk::fn::WormClosed_Pact,sdk::rt::WormClosed_Pact_bytes,sdk::rt::WormClosed_Pact_fingerprint) &&
        body(ip+sdk::fn::WormClosed_Federation,sdk::rt::WormClosed_Federation_bytes,sdk::rt::WormClosed_Federation_fingerprint) &&
        body(ip+sdk::fn::WormClosed_Nomad,sdk::rt::WormClosed_Nomad_bytes,sdk::rt::WormClosed_Nomad_fingerprint) &&
        body(ip+sdk::fn::CGameRules_Lookup,sdk::rt::WormClosed_Lookup_bytes,sdk::rt::WormClosed_Lookup_fingerprint) &&
        body(ip+sdk::fn::CScriptedRule_Evaluate,sdk::rt::WormClosed_Rule_bytes,sdk::rt::WormClosed_Rule_fingerprint);
}

// The effective HasBorders rule must be a single Boolean wrapper around
// is_nomadic = no. Check the resolved script, including an active override.
inline bool bordersRule(P ip,P script){
    if(!script || readAt<K>(script,sdk::rt::CScriptedRule_index)!=sdk::rt::WormClosed_index)return false;
    const WormTree tree{ip};
    const P test=tree.single(script+sdk::rt::CScriptedRule_tree,sdk::rt::CAndTrigger_vtable);
    if(!tree.node(test,sdk::rt::Market_CScriptedTrigger_vtable,sdk::fn::CScriptedTrigger_ActualEvaluate,
                  sdk::fn::Market_ZeroMask,sdk::rt::BypassOnce_standardEnabled) ||
       readAt<Byte>(test,sdk::rt::CScriptedTrigger_mode)!=sdk::rt::Market_script_direct ||
       readAt<Byte>(test,sdk::rt::CScriptedTrigger_expected)!=1)return false;
    const P leaf=tree.single(readAt<P>(test,sdk::rt::CScriptedTrigger_inner),sdk::rt::WormTree_InnerVT);
    return tree.node(leaf,sdk::rt::WormClosed_NomadVT,sdk::fn::WormClosed_Nomad,sdk::rt::BypassOnce_countryMask) &&
           readAt<Byte>(leaf,sdk::rt::WormClosed_expected)==0;
}

// Both agreement queries and federation membership use the immediate
// overlord. Check even the dummy object's validity slot; reject stale refs.
inline bool factionRefs(P ip,P country){
    const K boss=readAt<K>(country,sdk::ent::CCountry::overlord);
    if(boss!=~K(0)){
        country=resolve(readAt<P>(ip,sdk::db::CCountry),boss,sdk::rt::CCountry_id);
        if(!worm_lock::Validity(ip,country,true))return false;
    }else if(!worm_lock::Validity(ip,readAt<P>(ip,sdk::rt::FleetSource_dummyCountry),false))return false;
    const K ref=readAt<K>(country,sdk::ent::CCountry::federation);
    const P fed=ref==~K(0)?readAt<P>(ip,sdk::glob::TPdxNullObject_CFederation_pInstance):
                           resolve(readAt<P>(ip,sdk::db::CFederation),ref,sdk::rt::CFederation_id);
    const P vt=fed?readAt<P>(fed):0;
    return vt && readAt<P>(vt,sdk::rt::WormLock_validSlot)==
                 ip+(ref==~K(0)?sdk::rt::BypassOnce_no:sdk::rt::BypassOnce_standardEnabled);
}

// Caller has validated both live countries and their directional relation.
// CanControlAccessFor sees a null reason. No localized messages are built.
inline bool closedPure(P ip,P owner,P traveler){
    if(!owner||!traveler||readAt<Byte>(ip,sdk::glob::g_ScriptProfiler))return false;
    // This native early return precedes both the rule and the agreement reads.
    if(readAt<K>(owner,sdk::rt::WormClosed_ownerFlags)&sdk::rt::WormClosed_noBordersBit)return true;
    if(!factionRefs(ip,owner)||!factionRefs(ip,traveler))return false;
    const P db=readAt<P>(ip,sdk::glob::CGameRules_Instance);
    if(!db)return false;
    // Same read-only selector as sensor_storm. Directly reading the slot by
    // index could miss an override in the rule table's second (hash) store.
    using SelectRule=P(*)(P,int);
    const auto selectRule=reinterpret_cast<SelectRule>(ip+sdk::fn::CGameRules_Lookup);
    return bordersRule(ip,selectRule(db+sdk::rt::CGameRules_rule_table,int(sdk::rt::WormClosed_index)));
}
