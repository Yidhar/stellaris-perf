// Included next to SearchCountry. Reuse the existing materializer hook and
// write observer. No additional detours, Tls token or pointer survives Week.
namespace military {
template<class Run>
Ptr run(Ptr result,const Request& q,Ptr* owner,Run native){
    using namespace sources;
    if(!week || active || depth || asking || verification || reuse || pair_mode>=0)
        return native();
    const auto arm=week->route;
    if(!arm || failed.load(std::memory_order_relaxed))return native();
    auto& pool=week->dist;
    auto fallback=[&]()->Ptr{++falls;pool.invalid=true;return native();};
    if(pool.invalid || !stillCurrent() || arm!=requested.load() || prune_mode.load()==2 ||
       mode.load()!=1 || profile.load()!=0 || q.caller!=sdk::site::BorderBypass_Miss+sdk::rt::FleetSource_callSize ||
       !q.from || !q.to || q.from==q.to || !q.country || !q.path || !q.cache || !q.lock ||
       !owner || *owner!=q.country || rd<B>(image,sdk::glob::g_ScriptProfiler))return fallback();
    if(id(q.path,sdk::rt::FleetSource_pathCount) || read<Ptr>(q.path,sdk::rt::FleetSource_pathHead) ||
       read<Ptr>(q.path,sdk::rt::FleetSource_pathTail))return fallback();
    const U objects=rd<U>(image,sdk::db::CGalacticObject);
    const Id src=id(q.from,sdk::rt::CGalacticObject_id),dst=id(q.to,sdk::rt::CGalacticObject_id);
    if(!real(rd<U>(image,sdk::db::CCountry),week->s.country,U(q.country),sdk::rt::CCountry_id) ||
       !real(objects,src,U(q.from),sdk::rt::CGalacticObject_id) ||
       !real(objects,dst,U(q.to),sdk::rt::CGalacticObject_id))return fallback();
    const U list=U(q.country)+sdk::ent::CCountry::usable_bypasses;
    const Ptr allowed=rd<Ptr>(list,sdk::rt::BypassIds_data);
    const Id length=rd<Id>(list,sdk::rt::BypassIds_count);
    if(!length || !allowed || rd<Id>(objects,sdk::rt::FleetSource_maxSystem)>=border::Prefix::capacity)return fallback();
    if(!pool.owner){
        pool.owner=q.country;pool.cache=q.cache;pool.lock=q.lock;pool.allowed=allowed;pool.length=length;
    }else if(pool.owner!=q.country || pool.cache!=q.cache || pool.lock!=q.lock ||
             pool.allowed!=allowed || pool.length!=length)return fallback();
    auto* line=pool.select(q.from,src);
    if(!line){++falls;return native();}
    Check probe{q.from,q.to,q.country,q.cache,q.lock,q.path,line};
    ++runs;
    if(!probe.later)probe.probe();
    if(arm==1 && probe.prediction){
        ++matched;
        return country_finish(result,probe.prediction,q.to,q.path,q.country,q.cache,q.lock);
    }
    Verification v{false,false};
    const auto rng=Draws::take();
    Ptr answer;
    {
        Local<Check*> observing(active,&probe);
        Local<Verification*> trace(verification,arm==2?&v:nullptr);
        answer=native();
    }
    if(probe.later)probe.probe();
    if(probe.built)++copied;
    const bool hit=probe.prediction!=nullptr;
    if(hit)++matched;
    if(!(rng==Draws::take())||!stillCurrent()||probe.wrong||answer!=result)probe.wrong=true;
    if(arm==2 && hit){
        v.candidate.take(probe.prediction);
        if(!probe.seen || !v.ref.reached || v.ref.unavailable || v.candidate.unavailable ||
           v.ref.steps!=v.candidate.steps || v.bad_write || !border::sameWrites(v.ref.steps,v.candidate.steps) ||
           read<int64_t>(result,sdk::rt::SDistanceJumpInfo_cost)!=probe.prediction->cost ||
           read<uint16_t>(result,sdk::rt::SDistanceJumpInfo_jumps)+size_t(1)!=v.candidate.steps.size())probe.wrong=true;
        ++checked;nodes+=v.ref.steps.size();writeCount+=v.writes;
        if(!probe.wrong){
            if(id(q.path,sdk::rt::FleetSource_pathCount)!=v.ref.steps.size())probe.wrong=true;
            Ptr p=read<Ptr>(q.path,sdk::rt::FleetSource_pathTail),last=nullptr;
            for(const auto& e:v.ref.steps){
                if(!p||read<Ptr>(p,sdk::rt::FleetSource_stepNext)!=last||
                   id(p,sdk::rt::FleetSource_stepID)!=e.system||id(p,sdk::rt::FleetSource_stepMethod)!=e.method){
                    probe.wrong=true;break;
                }
                last=p;p=read<Ptr>(p,sdk::rt::FleetSource_stepPrev);
            }
            if(p||last!=read<Ptr>(q.path,sdk::rt::FleetSource_pathHead))probe.wrong=true;
        }
    }
    if(probe.wrong){
        ++bad;pool.invalid=true;
        if(!failed.exchange(true)){
            state::Note(state::Id::MilitaryBorder,state::Level::Locked,"route_mismatch");
            Log("military_border_sources: failed gen=%u country=%u src=%u dst=%u hit=%d",
                week->s.gen,week->s.country,src,dst,int(hit));
        }
    }
    return answer;
}
} // namespace military
