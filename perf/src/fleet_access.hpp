// Only called from the lookup fallback, not from UpdateBypassAccess.
// All other callers and the game's own table remain untouched.
template<class Raw>
inline bool AccessCore(U bp,U country,U caller,Raw raw) {
    auto* scope=step;
    if(!scope || !search || !ask || !week || !week->s.accessArm || scope->declined)
        return raw();
    auto& s=week->s;
    auto& r=*ask;
    auto native=[&](){
        // An unproved script might invalidate every answer, not just
        // this endpoint. Do not repeatedly recertify a rejected scan.
        r.unsafe=true;
        scope->declined=true;
        scope->renew();
        count(AccessInvalidate);
        return raw();
    };
    count(AccessCalls);
    if((caller!=sdk::rt::BypassOnce_sourceReturn && caller!=sdk::rt::BypassOnce_targetReturn) ||
       !bp || !country || scope->invalid || week->abort || country!=scope->owner ||
       week->rev!=revision.load(std::memory_order_acquire) ||
       rd<B>(image,sdk::glob::g_ScriptProfiler) || rd<B>(image,sdk::glob::AuraFleet_HostilityOverride)){
        count(AccessSkip);return native();
    }
    const I id=rd<I>(bp,sdk::rt::CBypass_id);
    const I slot=id&sdk::rt::TPdxRef_index_mask;
    if(slot>=Round::endpoints || slot<scope->bypass){
        count(AccessSkip);return native();
    }
    if(!scope->access){
        scope->access=new(std::nothrow) Round::Entry[Round::endpoints]{};
        if(!scope->access){count(AccessSkip);return native();}
    }
    auto& e=scope->access[slot];
    const U type=rd<U>(bp,sdk::ent::CBypass::type);
    const bool same=e.bp==bp && e.type==type && e.owner==country && e.id==id && e.cid==s.country;
    if(!same || (e.reason==pure::Ok && e.epoch!=scope->epoch)){
        if(e.bp && !same)scope->renew();
        // A pair needs its own proof, even for the end without a lock.
        // Never admit a non-paired lock through this exception.
        const auto why=rd<I>(bp,sdk::ent::CBypass::linked_to)==~I(0)
            ?pure::Classify(image,bp,country):pure::CheckPair(image,bp,country);
        ++s.n[Why0+int(why)];
        e={bp,type,country,id,s.country,0,B(why),0};
    }
    if(e.reason!=pure::Ok){count(AccessUnknown);return native();}
    // Unrecognised predicates still run and end the validity of all current
    // answers. Never accept an older positive answer after such a boundary.
    if(e.epoch==scope->epoch){
        count(AccessHits);
        const bool expected=e.answer!=0;
        if(s.accessArm==1)return expected;
        auto before=Draws::take();
        const bool result=raw();
        count(AccessChecks);
        if(result!=expected||!(before==Draws::take())){
            if(!(before==Draws::take()))count(Random);
            mismatch(AccessDiff);
        }
        return result;
    }
    count(AccessNew);
    const auto epoch=scope->epoch;
    const bool result=raw();
    if(epoch==scope->epoch && !scope->invalid && !week->abort){
        e.answer=B(result);e.epoch=epoch;
    }
    return result;
}
bool Access(U bp,U country){
    const auto caller=U(_ReturnAddress())-image;
    return AccessCore(bp,country,caller,[&](){return accessRaw(bp,country);});
}
std::string AccessStats(){
    auto n=[](int k){return std::to_string(counts[k].load());};
    std::string out="bypass_access_once="+std::to_string(accessSetting.load())+
        "(calls="+n(AccessCalls)+" hits="+n(AccessHits)+" checked="+n(AccessChecks)+
        " first="+n(AccessNew)+" unknown="+n(AccessUnknown)+" skipped="+n(AccessSkip)+
        " mismatch="+n(AccessDiff)+" disabled="+std::to_string(int(!accessReady||rejected.load()))+" reasons=";
    for(int i=Why0;i<=WhyEnd;++i){if(i!=Why0)out+='/';out+=n(i);}
    return out+")";
}
