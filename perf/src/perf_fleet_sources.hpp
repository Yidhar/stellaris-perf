// Included once in perf_gateway.cpp. Do not intercept a successful engine
// cache lookup, alter the engine's table, or step outside a military scan.
namespace sources {
using U=uintptr_t;
using I=uint32_t;
using B=uint8_t;
using fleet_path::Key;
using fleet_path::Prefix;
using fleet_path::Node;
using Minister=bool(*)(U);
using Assign=void(*)(U,U,U,U);
using Calc=void(*)(U,U,U);
using Lookup=U(*)(U,U,U,U,I,I);
using Check=bool(*)(U,U);
Minister weekly;
Assign assign;
Calc calc;
Lookup lookup;
Check relation;
bool ready=false;
std::atomic<int> setting{};
std::atomic<int> accessSetting{};
Check accessRaw{};
bool accessReady=false, armed=false, enableAccess=false;
#include "bypass_pure.hpp"
#include "wormhole_lock.hpp"
namespace pure {
#include "wormhole_triggers.hpp"
bool pairedReady=false;
inline Reason CheckPair(P ip,P bp,P c) {
    if(!pairedReady)return Lock;
    __try{
        if(!worm_lock::Eligible(ip,bp,c))return Lock;
        const P controller=worm_lock::Controller(ip,bp);
        if(controller==~P(0))return System;
        if(!pairedTrees(ip,readAt<P>(bp,sdk::ent::CBypass::type),c,controller))return Country;
        return Ok;
    }__except(EXCEPTION_EXECUTE_HANDLER){return Fault;}
}
} // namespace pure
std::atomic<U> revision{},peakBytes{},peakFleets{},spills{};
inline void updateMax(std::atomic<U>& a,U value){
    auto prior=a.load(std::memory_order_relaxed);
    while(value>prior&&!a.compare_exchange_weak(prior,value,std::memory_order_relaxed)){}
}
std::atomic<bool> rejected{};
std::atomic<unsigned> busy{};
template<class T> inline T rd(U p,ptrdiff_t o=0){return read<T>((const void*)p,o);}
enum Count { Ministers,Groups,Queries,Kernels,Native,Positive,Negative,Checks,NegChecks,Steps,
             Completed,Exhausted,BadInput,BypassTable,SystemTable,Unsafe,Invalid,WriteSet,Random,Wrong,
             AccessCalls,AccessHits,AccessChecks,AccessDiff,AccessNew,AccessUnknown,AccessInvalidate,AccessSkip,
             Why0,WhyEnd=Why0+pure::Fault, Total };
struct Report {
    I country=0,mode=0,gen=0,pathArm=0,accessArm=0;
    U n[Total]{};
};
std::atomic<U> counts[Total]{};
struct Week {U self,ai;Report s;bool assigned=false,abort=false;U rev=0;int route=0;military::Bank dist;};
struct Round {
    struct Entry {U bp,type,owner;I id,cid,epoch;B reason,answer;};
    static constexpr size_t endpoints=2048;
    Entry* access=nullptr;
    I epoch=1;
    ~Round(){delete[] access;}
    void renew(){if(!++epoch)invalid=true;clear();}
    static constexpr size_t bytes=2*1024*1024;
    U cache=0,owner=0;
    I bypass=0,systems=0,capacity=0,used=0;
    struct Lane {I fleet=0;Prefix prefix;};
    Lane rows[32];
    bool invalid=false,measured=false,shortTable=false,declined=false;
    void clear(){for(I i=0;i<used;++i)rows[i].prefix.reset();}
    Prefix* select(I id){
        for(I i=0;i<used;++i)if(rows[i].fleet==id)return &rows[i].prefix;
        const size_t needed=sizeof(Round)+(used+1ull)*capacity*sizeof(fleet_path::Cell);
        if(used==_countof(rows) || needed>bytes){++spills;return nullptr;}
        auto& lane=rows[used++];lane.fleet=id;
        updateMax(peakFleets,used);updateMax(peakBytes,needed);
        return &lane.prefix;
    }
};
struct Request {
    U from,to,fleet,table,path;
    I src,dst,fid,mode,aiQueries,aiHits,aiUsed;B probe;
    bool search=false,negative=false,unsafe=false,checked=false,finished=false;
    Node* goal=nullptr;
    Prefix* line=nullptr;
    Key k{};
};
thread_local Week* week{};
thread_local Round* step{};
thread_local Request* ask{};
thread_local bool search=false;
inline void count(Count j) {++week->s.n[j];}
inline void cancel() {if(step){step->invalid=true;step->clear();}if(week)week->abort=true;}
// No pointer to a caller's stack survives an unwind or a nested entry.
template<class T> struct Local {
    T& slot; T previous; int exceptions;
    Local(T& dst,T value):slot(dst),previous(dst),exceptions(std::uncaught_exceptions()){slot=value;}
    ~Local(){if(std::uncaught_exceptions()!=exceptions)cancel();slot=previous;}
};
struct Active {Active(){++busy;} ~Active(){--busy;}};
inline void mismatch(Count kind) {
    if(kind!=Wrong)count(kind);
    count(Wrong);
    if(!rejected.exchange(true)){
        // WeekEntry shares this fuse. Preserve the install reason for an
        // unavailable access hook even if the path check later fails.
        const char* why=kind==AccessDiff ? "access_mismatch" : kind==Random ? "rng_mismatch" :
                        kind==WriteSet ? "write_mismatch" : "path_mismatch";
        state::Note(state::Id::FleetSources,state::Level::Locked,why);
        if(accessReady) state::Note(state::Id::BypassAccess,state::Level::Locked,why);
        Log("fleet_sources disabled: kind=%d country=%u from=%u to=%u fleet=%u",int(kind),week->s.country,
            ask?ask->src:0,ask?ask->dst:0,ask?ask->fid:0);
    }
    cancel();
}
inline bool stillCurrent(){
    return week && !week->abort && week->rev==revision.load(std::memory_order_acquire) &&
        week->s.gen && ai::InCountryUpdate() &&
        ai::PhaseGeneration()==week->s.gen && ai::CountryObject()==week->ai &&
        rd<I>(week->ai,sdk::rt::FleetSource_aiID)==week->s.country;
}
struct Draws {
    I cursor,seed,queue;
    static Draws take(){return {rd<I>(week->ai,sdk::rt::FleetSource_aiRng),rd<I>(week->ai,sdk::rt::FleetSource_aiSeed),rd<I>(week->ai,sdk::rt::FleetSource_aiQueue)};}
    bool operator==(const Draws&)const=default;
};
bool WeekEntry(U self) {
    const auto version=revision.load(std::memory_order_acquire);
    const int pathMode=setting.load(std::memory_order_acquire),accessMode=accessSetting.load(std::memory_order_acquire);
    const auto extra=military::requested.load(std::memory_order_relaxed);
    if((!pathMode&&!accessMode&&!extra)||rejected.load()||!ai::InCountryUpdate())return weekly(self);
    if(week){cancel();return weekly(self);}
    const U object=ai::CountryObject();
    const I gen=ai::PhaseGeneration();
    if(!object || !gen)return weekly(self);
    Active activeCall;
    Week current{self,object,{}};
    current.rev=version; current.route=extra;
    auto& r=current.s;
    r.gen=gen;r.country=rd<I>(object,sdk::rt::FleetSource_aiID);
    r.pathArm=pathMode;r.accessArm=accessMode;r.mode=(std::max)(pathMode,accessMode);
    if(r.mode==2 && pathMode)r.pathArm=2;
    if(r.mode==2 && accessMode)r.accessArm=2;
    Local<Week*> binding(week,&current);++r.n[Ministers];
    auto ret=weekly(self);
    for(int i=0;i<Total;++i)if(r.n[i])counts[i].fetch_add(r.n[i],std::memory_order_relaxed);
    return ret;
}
void Assignment(U self,U a,U b,U c){
    if(!week)return assign(self,a,b,c);
    if(week->assigned||self!=week->self||U(_ReturnAddress())!=image+sdk::rt::FleetSource_assignRet){
        cancel();return assign(self,a,b,c);
    }
    Local<bool> within(week->assigned,true);
    assign(self,a,b,c);
}
void Scan(U self,U a,U b){
    if(!week)return calc(self,a,b);
    if(!week->assigned||!stillCurrent()||step||self!=week->self||
       U(_ReturnAddress())!=image+sdk::rt::FleetSource_calcRet){
        cancel();return calc(self,a,b);
    }
    Round round;
    Local<Round*> binding(step,&round);count(Groups);
    calc(self,a,b);
}
#include "fleet_access.hpp"
bool Relation(U controller,U other){
    // Only this rare slow branch can enter the unbounded diplomatic
    // evaluation. Do not latch a result that went through a script.
    if(search && ask && U(_ReturnAddress())==image+sdk::rt::FleetSource_relationRet &&
         (!controller || !other || (rd<I>(other,sdk::rt::CCountry_id)&sdk::rt::TPdxRef_index_mask)>=rd<I>(controller,sdk::rt::FleetSource_relationCount)))
        ask->unsafe=true;
    return relation(controller,other);
}
inline bool real(U db,I id,U p,ptrdiff_t at) {
    const I k=id&sdk::rt::TPdxRef_index_mask;
    if(!db||!p||id==~I(0)||rd<I>(p,at)!=id||k>=rd<I>(db,sdk::rt::TPdxRefDatabase_capacity))return false;
    const U slots=rd<U>(db,sdk::rt::TPdxRefDatabase_slots);
    return slots && rd<U>(slots,k*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object)==p;
}
bool covers(U db,I count) {
    if(!db)return false;
    const auto high=rd<I>(db,sdk::rt::FleetSource_maxSystem);
    if(high==~I(0))return true;
    const I cap=rd<I>(db,sdk::rt::TPdxRefDatabase_capacity);
    const U slots=rd<U>(db,sdk::rt::TPdxRefDatabase_slots);
    if(!slots || high>=cap)return false;
    for(I i=count;i<=high;++i)
        if(rd<U>(slots,i*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object))return false;
    return true;
}
// No reads of the game from other threads. All three cache extents refer to
// the unmodified, already-built AI phase; missing coverage is not permission.
bool Eligible(Request& r,U a,U b,U path,U data,U owner) {
    if(!stillCurrent()||!data||!owner||a!=r.from||b!=r.to||a==b||!path||
       rd<I>(path,sdk::rt::FleetSource_pathCount)||rd<U>(path,sdk::rt::FleetSource_pathHead)||
       rd<U>(path,sdk::rt::FleetSource_pathTail)||rd<B>(image,sdk::glob::g_ScriptProfiler)||
       rd<B>(image,sdk::glob::AuraFleet_HostilityOverride))return false;
    const U c=rd<U>(data,sdk::rt::FleetSource_dataCountry);
    const I flags=rd<I>(data,sdk::rt::FleetSource_dataFlags);
    const U systems=rd<U>(image,sdk::db::CGalacticObject);
    if(!c || rd<I>(c,sdk::rt::CCountry_id)!=week->s.country ||
       rd<U>(data)!=rd<U>(image,sdk::rt::FleetSource_dummyFleet) ||
       rd<U>(data,sdk::rt::FleetSource_origin)!=a ||
       rd<U>(owner)!=rd<U>(image,sdk::rt::FleetSource_dummyCountry) || rd<I>(owner,sdk::rt::FleetSource_ownerFlags)!=0 ||
       !(flags&sdk::rt::FleetSource_lane) || (flags&~I(sdk::rt::FleetSource_lane|sdk::rt::FleetSource_skipHostile|1)) ||
       (!(flags&sdk::rt::FleetSource_skipHostile) && rd<int>(data,sdk::rt::FleetSource_dataCloak)>0) ||
       !real(systems,r.src,a,sdk::rt::CGalacticObject_id) || !real(systems,r.dst,b,sdk::rt::CGalacticObject_id) ||
       !real(rd<U>(image,sdk::db::CFleet),r.fid,r.fleet,sdk::rt::CFleet_id))return false;
    I n=rd<I>(systems,sdk::rt::FleetSource_maxSystem)+1;
    if(!n || n>Prefix::limit || (r.src&sdk::rt::TPdxRef_index_mask)>=n || (r.dst&sdk::rt::TPdxRef_index_mask)>=n)return false;
    auto& s=*step;
    const I sy=rd<I>(c,sdk::rt::FleetSource_systemCount),bp=rd<I>(c,sdk::rt::FleetSource_bypassCount);
    if(!s.measured){
        s.measured=true;s.owner=c;s.cache=r.table;s.bypass=bp;s.systems=sy;s.capacity=n;
        if(!covers(systems,sy)){count(SystemTable);s.invalid=true;return false;}
        if(!covers(rd<U>(image,sdk::glob::TPdxRef_CBypass_pDatabase),bp)){
            count(BypassTable);s.shortTable=true;
            if(!week->s.accessArm){s.invalid=true;return false;}
        }
    }
    if(s.invalid || s.owner!=c || s.cache!=r.table || s.systems!=sy || s.bypass!=bp || s.capacity!=n)return false;
    r.k={r.fleet,r.from,c,rd<U>(owner),r.table,week->s.gen,r.fid,r.src,week->s.country,rd<I>(owner,sdk::rt::FleetSource_ownerFlags),r.mode,{}};
    memcpy(r.k.data,(void*)data,sizeof r.k.data);
    r.path=path;return true;
}

// Check the real table AFTER the source step has been dropped or marked.
bool cacheWrites(Request& r,U item) {
    const U table=r.table;
    if(!item||item!=r.path||rd<I>(table,sdk::rt::FleetSource_cacheQueries)!=r.aiQueries+1||
       rd<I>(table,sdk::rt::FleetSource_cacheHits)!=r.aiHits||
       rd<I>(table,sdk::rt::FleetSource_cacheEntries)!=r.aiUsed+1||
       rd<U>(table,sdk::rt::FleetSource_cacheData)+r.aiUsed*sdk::rt::FleetSource_itemSize!=item||
       rd<B>(item,sdk::rt::FleetSource_itemKey)!=r.probe||rd<I>(item,sdk::rt::FleetSource_itemFrom)!=r.src||
       rd<I>(item,sdk::rt::FleetSource_itemTo)!=r.dst||rd<I>(item,sdk::rt::FleetSource_itemMode)!=r.mode)return false;
    const bool keep=rd<B>(item,sdk::rt::FleetSource_pathKeep)!=0;
    U p=rd<U>(item,sdk::rt::FleetSource_pathTail),next=0;
    I length=0;
    for(auto* v=r.goal;v && (v->prev||keep);v=v->prev){
        if(!p||rd<U>(p,sdk::rt::FleetSource_stepNext)!=next||
            rd<I>(p,sdk::rt::FleetSource_stepID)!=rd<I>(U(v->system),sdk::rt::CGalacticObject_id)||
            rd<I>(p,sdk::rt::FleetSource_stepMethod)!=v->method||
            rd<B>(p,sdk::rt::FleetSource_stepFlag)!=B(!v->prev&&keep))return false;
        ++length;next=p;p=rd<U>(p,sdk::rt::FleetSource_stepPrev);
    }
    return !p && rd<U>(item,sdk::rt::FleetSource_pathHead)==next &&
        rd<I>(item,sdk::rt::FleetSource_pathCount)==length;
}
U LookupEntry(U table,U arg,U a,U b,I extra,I flags){
    if(!step || !week)return lookup(table,arg,a,b,extra,flags);
    if(step->invalid || step->declined || !week->s.mode)return lookup(table,arg,a,b,extra,flags);
    if(ask || !stillCurrent() || U(_ReturnAddress())-image!=sdk::rt::FleetSource_lookupRet ||
        !a || !b || !arg || !table || extra!=~I(0) || flags!=sdk::rt::FleetSource_lookupMode){
        cancel();return lookup(table,arg,a,b,extra,flags);
    }
    const U fleet=rd<U>(U(_AddressOfReturnAddress()),sdk::rt::FleetSource_stackFleet);
    if(!fleet){cancel();return lookup(table,arg,a,b,extra,flags);}
    const I fid=rd<I>(fleet,sdk::rt::CFleet_id);
    Request q{};
    q.fleet=fleet;q.table=table;q.from=a;q.to=b;q.fid=fid;
    q.src=rd<I>(a,sdk::rt::CGalacticObject_id);q.dst=rd<I>(b,sdk::rt::CGalacticObject_id);q.mode=flags;
    if(week->s.pathArm==2){
        q.aiQueries=rd<I>(table,sdk::rt::FleetSource_cacheQueries);
        q.aiHits=rd<I>(table,sdk::rt::FleetSource_cacheHits);
        q.aiUsed=rd<I>(table,sdk::rt::FleetSource_cacheEntries);
        q.probe=rd<B>(arg,sdk::rt::FleetSource_probe);
    }
    count(Queries);Local<Request*> binding(ask,&q);
    auto result=lookup(table,arg,a,b,extra,flags);
    if(!q.search)count(Native);
    if(q.checked) {
        if(!cacheWrites(q,result))mismatch(WriteSet);
        else {count(Checks);if(q.negative)count(NegChecks);}
    }
    return result;
}

void take(const Node* a,const uint8_t* st,I n,bool all) {
    auto& r=*ask;auto& w=*step;
    if(!r.line)return;
    if(!a||!st||n!=w.capacity||!n||n>Prefix::limit||U(st)!=U(a)+n*sizeof(Node)||
       w.invalid || r.unsafe || !stillCurrent()){
        w.clear();return;
    }
    ULONG_PTR low,high;GetCurrentThreadStackLimits(&low,&high);
    if(U(a)<low||U(st)+n*sdk::rt::AStarState_stride>high){w.clear();count(Invalid);return;}
    if(r.line && r.line->take(r.k,a,st,n,all)){
        count(Completed);if(all)count(Exhausted);
    }else count(Invalid);
}
void Finish(U node,U path,U ret) {
    if(!ask||!search||!ask->search||!step || step->invalid)return;
    auto& r=*ask;
    if(ret!=image+sdk::site::FleetBypass_Materialize+sdk::rt::FleetSource_callSize||path!=r.path||r.finished){
        r.unsafe=true;return;
    }
    r.finished=true;
    if(r.checked){
        if(r.negative || !r.goal){mismatch(Wrong);return;}
        auto* actual=(Node*)node;
        for(auto* v=r.goal;v;v=v->prev){
            if(!actual||v->system!=actual->system||v->method!=actual->method||v->cost!=actual->cost){
                mismatch(Wrong);return;
            }
            count(Steps);actual=actual->prev;
        }
        if(actual)mismatch(Wrong);
        return;
    }
    const I dest=r.dst&sdk::rt::AStarSystem_index_mask;
    const U p=node-dest*sizeof(Node);
    take((Node*)p,(const uint8_t*)(p+step->capacity*sizeof(Node)),step->capacity,false);
}
extern "C" {
void FleetExhaustEntry();
void* FleetExhaustNext=nullptr;
void FleetSearchExhausted(const Node* records,const uint8_t* st,I n){
    if(!ask||!search||!step||step->invalid)return;
    if(ask->checked){if(!ask->negative)mismatch(Wrong);return;}
    take(records,st,n,true);
}
}
template<class Fn>
Ptr RequestPath(U ret,Ptr result,Ptr a,Ptr b,Ptr path,Ptr data,Ptr* access,Fn run) {
    if(!ask || !step)return run();
    auto& r=*ask;
    if(search || r.search || ret!=image+sdk::rt::FleetSource_kernelRet || depth || verification ||
       mode.load()==2 || prune_mode.load()==2 || source_mode.load()==2) {
        cancel();return run();
    }
    count(Kernels);r.search=true;
    if((!week->s.pathArm && !week->s.accessArm) || step->invalid || step->declined)return run();
    if(!Eligible(r,U(a),U(b),U(path),U(data),U(access))){step->renew();count(BadInput);return run();}
    if(!week->s.pathArm){
        Local<bool> entered(search,true);
        Ptr answer=run();
        return answer;
    }
    r.line=step->select(r.fid);
    if(!r.line){cancel();return run();}
    auto& prefix=*r.line;
    if(prefix.live && prefix.key==r.k)r.goal=prefix.path(r.dst,r.to,r.negative);
    if(r.goal || r.negative){
        count(r.negative?Negative:Positive);
        if(week->s.pathArm==1) {
            if(r.goal){
                const void* value=fleet_finish(r.goal,nullptr,path);
                memcpy(result,value,sizeof(int64_t));
            } else {
                const int64_t cost=-int64_t(sdk::rt::FleetSource_failureMagnitude);
                memcpy(result,&cost,sizeof cost);
            }
            return result;
        }
        r.checked=true;
    }else prefix.reset();
    const Draws before=Draws::take();
    Local<bool> entered(search,true);
    auto realResult=run();
    if(r.checked){
        const int64_t expected=r.negative ? -int64_t(sdk::rt::FleetSource_failureMagnitude):r.goal->cost;
        if(r.finished==r.negative || realResult!=result || rd<int64_t>(U(result))!=expected || r.unsafe)
            mismatch(Wrong);
    }
    if(!(before==Draws::take())){
        if(r.checked)mismatch(Random);
        step->renew();r.unsafe=true;
    }
    if(r.unsafe){step->renew();count(Unsafe);}
    return realResult;
}

inline bool code(U ip,size_t n,I h){
    I v=2166136261u;
    for(size_t i=0;i<n;++i)v=(v^rd<B>(image+ip,i))*16777619u;
    return h==v;
}
inline bool link(U pc,U fn){
    return rd<B>(image+pc)==sdk::rt::FleetSource_callOpcode &&
        pc+sdk::rt::FleetSource_callSize+rd<int32_t>(image+pc,sdk::rt::FleetSource_callDisp)==fn;
}
template<class F>
bool bind(U fn,F detour,F& saved){
    void* p=(void*)(image+fn);
    return MH_CreateHook(p,(void*)detour,(void**)&saved)==MH_OK && EnableHook(p)==MH_OK;
}
void Install(){
    // Check the unmodified bodies while the gateway hooks are still queued.
    void* end=(void*)(image+sdk::fn::FleetBypass_Search+sdk::rt::FleetSource_exhaustDelta);
    ready=
        code(sdk::fn::FleetSource_Minister,sdk::rt::FleetSource_Minister_bytes,sdk::rt::FleetSource_Minister_fingerprint) &&
        code(sdk::fn::FleetSource_Assign,sdk::rt::FleetSource_Assign_bytes,sdk::rt::FleetSource_Assign_fingerprint) &&
        code(sdk::fn::FleetSource_Calc,sdk::rt::FleetSource_Calc_bytes,sdk::rt::FleetSource_Calc_fingerprint) &&
        code(sdk::fn::FleetSource_Lookup,sdk::rt::FleetSource_Lookup_bytes,sdk::rt::FleetSource_Lookup_fingerprint) &&
        code(sdk::fn::FleetSource_CachedRelation,sdk::rt::FleetSource_CachedRelation_bytes,sdk::rt::FleetSource_CachedRelation_fingerprint) &&
        code(sdk::fn::FleetBypass_Search,sdk::rt::FleetSource_Kernel_bytes,sdk::rt::FleetSource_Kernel_fingerprint) &&
        code(sdk::fn::FleetBypass_Finish,sdk::rt::FleetSource_Finish_bytes,sdk::rt::FleetSource_Finish_fingerprint) &&
        link(sdk::site::FleetSource_assign,sdk::fn::FleetSource_Assign) &&
        link(sdk::site::FleetSource_calc,sdk::fn::FleetSource_Calc) &&
        link(sdk::site::FleetSource_lookup,sdk::fn::FleetSource_Lookup) &&
        link(sdk::site::FleetSource_kernel,sdk::fn::FleetBypass_Search) &&
        link(sdk::site::FleetSource_relation,sdk::fn::FleetSource_CachedRelation) &&
        bind(sdk::fn::FleetSource_Minister,WeekEntry,weekly) &&
        bind(sdk::fn::FleetSource_Assign,Assignment,assign) &&
        bind(sdk::fn::FleetSource_Calc,Scan,calc) &&
        bind(sdk::fn::FleetSource_Lookup,LookupEntry,lookup) &&
        bind(sdk::fn::FleetSource_CachedRelation,Relation,relation) &&
        MH_CreateHook(end,(void*)FleetExhaustEntry,&FleetExhaustNext)==MH_OK && EnableHook(end)==MH_OK;
    accessReady=ready && enableAccess && pure::Validate(image) &&
        code(sdk::fn::FleetSource_Slow,sdk::rt::FleetSource_Slow_bytes,sdk::rt::FleetSource_Slow_fingerprint) &&
        code(sdk::fn::FleetSource_BypassAccess,sdk::rt::BypassOnce_Cached_bytes,sdk::rt::BypassOnce_Cached_fingerprint) &&
        bind(sdk::fn::FleetSource_Slow,Access,accessRaw);
    pure::pairedReady=accessReady && worm_lock::Validate(image) && pure::ValidateTrees(image);
    pure::closedReady=pure::pairedReady && pure::ValidateClosed(image);
    if(accessReady)Log("paired wormholes validated=%d closed=%d",int(pure::pairedReady),int(pure::closedReady));
    Log("fleet_sources validated=%d bypass_access_once validated=%d",int(ready),int(accessReady));
}
std::string Stats(){
    static constexpr const char* keys[]={"weekly","groups","queries","kernel","native","positive","negative","checked","neg_checks","nodes",
        "built","exhausted","ineligible","bypass_short","system_short","unsafe","invalid","write_diff","random_diff","mismatch"};
    static_assert(_countof(keys)==AccessCalls);
    std::string s="fleet_sources="+std::to_string(setting.load())+"(";
    for(int j=0;j<AccessCalls;++j){
        if(j)s+=' ';s+=keys[j];s+='=';s+=std::to_string(counts[j].load());
    }
    return AccessStats()+" | "+s+" peak_bytes="+std::to_string(peakBytes.load())+" peak_fleets="+std::to_string(peakFleets.load())+
        " spills="+std::to_string(spills.load())+" disabled="+std::to_string(int(!ready||rejected.load()))+")";
}
} // namespace sources
