// Included beside bypass_pure.hpp. Check only the native side of paired
// natural wormholes. The caller must ALSO validate both script trees.
namespace worm_lock {
using pure::P; using pure::K; using pure::Byte;
using pure::readAt; using pure::resolve;
inline bool Validate(P ip){
    return pure::body(ip+sdk::fn::WormLock_Discovered,sdk::rt::WormLock_Discovered_bytes,sdk::rt::WormLock_Discovered_fingerprint) &&
        pure::body(ip+sdk::fn::WormLock_Explored,sdk::rt::WormLock_Explored_bytes,sdk::rt::WormLock_Explored_fingerprint) &&
        pure::body(ip+sdk::fn::WormLock_Controller,sdk::rt::WormLock_Controller_bytes,sdk::rt::WormLock_Controller_fingerprint) &&
        pure::body(ip+sdk::fn::WormLock_Source,sdk::rt::WormLock_Source_bytes,sdk::rt::WormLock_Source_fingerprint) &&
        pure::body(ip+sdk::fn::WormLock_Diplomacy,sdk::rt::WormLock_Diplomacy_bytes,sdk::rt::WormLock_Diplomacy_fingerprint) &&
        pure::body(ip+sdk::fn::WormLock_Find,sdk::rt::WormLock_Find_bytes,sdk::rt::WormLock_Find_fingerprint) &&
        pure::body(ip+sdk::rt::WormLock_kindReader,sdk::rt::WormLock_kindReader_bytes,sdk::rt::WormLock_kindReader_fingerprint) &&
        pure::body(ip+sdk::rt::BypassOnce_no,sdk::rt::WormLock_no_bytes,sdk::rt::WormLock_no_fingerprint);
}
inline bool Validity(P ip,P c,bool expected){
    if(!c)return false;
    const P vt=readAt<P>(c,sdk::rt::WormLock_validView);
    return vt && readAt<P>(vt,sdk::rt::WormLock_validSlot)==
        ip+(expected?sdk::rt::BypassOnce_standardEnabled:sdk::rt::BypassOnce_no);
}
inline bool Country(P ip,P c){
    return Validity(ip,c,true) && resolve(readAt<P>(ip,sdk::db::CCountry),
        readAt<K>(c,sdk::rt::CCountry_id),sdk::rt::CCountry_id)==c;
}
// Zero means unowned. A stale ID and an unexpected validity slot are not
// equivalent to an unowned system, even if the game would use its sentinel.
inline P Controller(P ip,P bp){
    const P sys=resolve(readAt<P>(ip,sdk::db::CGalacticObject),readAt<K>(bp,sdk::rt::BypassOnce_system),
                        sdk::rt::CGalacticObject_id);
    if(!sys)return ~P(0);
    const K id=readAt<K>(sys,sdk::rt::WormLock_systemOwner);
    if(id==~K(0))return Validity(ip,readAt<P>(ip,sdk::rt::FleetSource_dummyCountry),false)?0:~P(0);
    const P c=resolve(readAt<P>(ip,sdk::db::CCountry),id,sdk::rt::CCountry_id);
    return Validity(ip,c,true)?c:~P(0);
}
inline P Manager(P ip,P c){
    if(!Country(ip,c))return 0;
    P m=readAt<P>(c,sdk::rt::WormLock_module);
    const P vt=m?readAt<P>(m):0;
    if(!vt)return 0;
    const P enabled=readAt<P>(vt,sdk::rt::WormLock_enabled);
    if(enabled==ip+sdk::rt::BypassOnce_no){
        m=readAt<P>(ip,sdk::rt::WormLock_dummyModule);
        c=readAt<P>(ip,sdk::rt::FleetSource_dummyCountry);
        if(!m||!Validity(ip,c,false))return 0;
    }else if(enabled!=ip+sdk::rt::BypassOnce_standardEnabled)return 0;
    if(readAt<P>(m,sdk::rt::WormLock_owner)!=c)return 0;
    return c+sdk::rt::WormLock_manager;
}
inline bool HasDiplomacy(P ip,P c){return Manager(ip,c)!=0;}
// Read the same relation that the script would see, including the engine's
// null relation on a miss. Zero is reserved for unproven paths. Never call
// into the game to find, create, or refresh a relation.
inline P Relation(P ip,P owner,P other){
    const P m=Manager(ip,owner);
    if(!m||!Country(ip,other))return 0;
    const P none=readAt<P>(ip,sdk::rt::WormLock_dummyRelation);
    if(readAt<P>(m,sdk::rt::WormLock_self)==other)return none;
    const int count=readAt<int>(m,sdk::rt::WormLock_count);
    if(count<0)return 0;
    if(!count)return none;
    const P ids=readAt<P>(m,sdk::rt::WormLock_ids);
    if(!ids)return 0;
    const K id=readAt<K>(other,sdk::rt::CCountry_id);
    size_t first=0,n=size_t(count);
    while(n){
        const size_t half=n/2;
        if(readAt<K>(ids,(first+half)*sizeof(K))<id)first+=n-half;
        n=half;
    }
    if(first==size_t(count))return none;
    const auto key=readAt<K>(ids,first*sizeof(K));
    if(id<key)return none;
    const P rows=readAt<P>(m,sdk::rt::WormLock_relations);
    return id==key&&rows?readAt<P>(rows,first*sizeof(P)):0;
}
inline bool Natural(P ip,P bp,K id){
    const auto vt=readAt<P>(bp);
    if(!vt || readAt<P>(vt,sdk::rt::WormLock_validSlot)!=ip+sdk::rt::BypassOnce_standardEnabled ||
       !readAt<Byte>(bp,sdk::ent::CBypass::active) ||
       readAt<K>(bp,sdk::rt::BypassOnce_sourceKind)!=sdk::rt::WormLock_kind)return false;
    const auto src=resolve(readAt<P>(ip,sdk::db::CNaturalWormhole),readAt<K>(bp,sdk::rt::BypassOnce_sourceID),
                           sdk::rt::CNaturalWormhole_id);
    if(!src || readAt<K>(src,sdk::ent::CNaturalWormhole::bypass)!=id ||
       readAt<Byte>(src,sdk::ent::CNaturalWormhole::killed))return false;
    const auto view=src+sdk::rt::WormLock_view,v=readAt<P>(view);
    return v && readAt<P>(v,sdk::rt::WormLock_kindSlot)==ip+sdk::rt::WormLock_kindReader &&
           readAt<K>(view,sdk::rt::WormLock_kindOffset)==sdk::rt::WormLock_kind;
}
enum Reason {Ok, Debug, Identity, Pair, Source, Policy, Tech, System, LockId, DoubleLock, Diplomacy, Hostility, Fault};
inline Reason Inspect(P ip,P bp,P c){
    if(!bp||!c||readAt<Byte>(ip,sdk::glob::g_ScriptProfiler)||readAt<Byte>(ip,sdk::glob::AuraFleet_HostilityOverride))return Debug;
    const P db=readAt<P>(ip,sdk::glob::TPdxRef_CBypass_pDatabase),type=readAt<P>(bp,sdk::ent::CBypass::type);
    const K id=readAt<K>(bp,sdk::rt::CBypass_id),link=readAt<K>(bp,sdk::ent::CBypass::linked_to);
    if(!type||!Country(ip,c)||resolve(db,id,sdk::rt::CBypass_id)!=bp||
       !Validity(ip,readAt<P>(ip,sdk::rt::FleetSource_dummyCountry),false))return Identity;
    const P other=resolve(db,link,sdk::rt::CBypass_id);
    if(!other||bp==other||readAt<P>(other,sdk::ent::CBypass::type)!=type||
       readAt<K>(other,sdk::ent::CBypass::linked_to)!=id)return Pair;
    if(!Natural(ip,bp,id)||!Natural(ip,other,link))return Source;
    // These two flags would reach a distinct border check or a reverse
    // hostility query. Their absence is part of the approved wormhole shape.
    if(readAt<Byte>(type,sdk::rt::WormLock_borders)||readAt<Byte>(type,sdk::rt::WormLock_hostile)||
       !readAt<Byte>(type,sdk::rt::BypassOnce_requireExplore))return Policy;
    if(!pure::hasPlainPrereqs(ip,c,type))return Tech;
    if(Controller(ip,bp)==~P(0))return System;
    const K here=readAt<K>(bp,sdk::ent::CBypass::lock_country),there=readAt<K>(other,sdk::ent::CBypass::lock_country);
    if(here!=~K(0)&&there!=~K(0))return DoubleLock;
    const K lock=here==~K(0)?there:here;
    if(lock==~K(0))return Ok;
    const P locker=resolve(readAt<P>(ip,sdk::db::CCountry),lock,sdk::rt::CCountry_id);
    if(!Validity(ip,locker,true))return LockId;
    if(locker==c)return Ok;
    // The direct relationship points from the locker to the traveler.
    // The cached hostility lookup has the opposite direction. Insist that
    // the latter is a bounded read even when the former short-circuits.
    if(!Relation(ip,locker,c))return Diplomacy;
    if((lock&sdk::rt::TPdxRef_index_mask)>=readAt<K>(c,sdk::rt::FleetSource_relationCount)||
       !readAt<P>(c,sdk::rt::FleetSource_relationData))return Hostility;
    return Ok;
}
inline Reason Classify(P ip,P bp,P c){
    __try{return Inspect(ip,bp,c);}
    __except(EXCEPTION_EXECUTE_HANDLER){return Fault;}
}
inline bool Eligible(P ip,P bp,P c){return Classify(ip,bp,c)==Ok;}
} // namespace worm_lock
