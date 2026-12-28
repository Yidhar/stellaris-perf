// Only the unit-cost jump finder, on a miss of the country's own table.
// The writer is ALWAYS the original one, including its locked subpath inserts.
namespace star {
using P=uintptr_t;
using Node=border::Node;
using Interior=bool(*)(Ptr);
Interior weekly{};
CountrySearch original{};
bool armed=false,ready=false;
std::atomic<int> requested{};
std::atomic<bool> fault{};
std::atomic<unsigned> users{};
Counter serial{};
enum Field{Weeks,Calls,Skipped,Built,Hits,Checked,Steps,Logical,Observed,Failures,
           NoPathWrites,BadWrites,Random,Wrong,Spill,FieldCount};
Counter totals[FieldCount]{};
struct Lane {Ptr src{};Id sid{};fleet_path::Prefix prefix;};
struct Batch {
    P ai{},country{},table{},lock{},db{},list{};
    Id gen{},cid{},arm{},capacity{},used{},nUsable{};
    bool invalid=false,negative=false;
    border::Write failed{};
    u stats[FieldCount]{};
    Lane rows[32];
    Lane* line(Ptr from,Id sid){
        for(Id i=0;i<used;++i)if(rows[i].sid==sid)return rows[i].src==from?rows+i:nullptr;
        constexpr size_t budget=2*1024*1024;
        if(used==_countof(rows) || sizeof(Batch)+(used+1ull)*capacity*sizeof(fleet_path::Cell)>budget)return nullptr;
        auto& lane=rows[used++];lane.src=from;lane.sid=sid;return &lane;
    }
};
struct Draws {
    Id cursor,seed,queue;
    static Draws take(const Batch& s){
        auto p=Ptr(s.ai);
        return {id(p,sdk::rt::FleetSource_aiRng),id(p,sdk::rt::FleetSource_aiSeed),id(p,sdk::rt::FleetSource_aiQueue)};
    }
    bool operator==(const Draws&)const=default;
};
thread_local Batch* batch{};
struct Job {
    Ptr out,from,to,path;
    Id src,dst;
    Lane* lane{};
    Node* goal{};
    bool finished=false;
    Verification check{};
};
thread_local Job* job{};
template<class T> struct Scope {
    T*& slot;
    explicit Scope(T*& s,T* v):slot(s){slot=v;}
    ~Scope(){slot=nullptr;}
};
inline void reject(Field reason){
    auto& s=*batch;
    if(reason!=Wrong)++s.stats[reason];
    ++s.stats[Wrong];s.invalid=true;
    if(!fault.exchange(true)){
        state::Note(state::Id::StarSources,state::Level::Locked,
                    reason==Random ? "rng_mismatch" : reason==BadWrites ? "write_mismatch" : "path_mismatch");
        Log("star_sources disabled: reason=%u gen=%u country=%u from=%u to=%u",
            unsigned(reason),s.gen,s.cid,job?job->src:0,job?job->dst:0);
    }
}
inline bool live(Ptr p,P db,Id full,ptrdiff_t offset){
    const Id i=full&sdk::rt::TPdxRef_index_mask;
    if(!db || !p || full==~Id(0) || id(p,offset)!=full ||
        i>=id(Ptr(db),sdk::rt::TPdxRefDatabase_capacity))return false;
    const Ptr slots=read<Ptr>(Ptr(db),sdk::rt::TPdxRefDatabase_slots);
    return slots && read<Ptr>(slots,i*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object)==p;
}
inline bool currentScan(const Batch& s){
    return !s.invalid && !fault.load() && s.gen && ai::InCountryUpdate() &&
           ai::PhaseGeneration()==s.gen && ai::CountryObject()==s.ai &&
           id(Ptr(s.ai),sdk::rt::FleetSource_aiID)==s.cid &&
           !read<uint8_t>(Ptr(image),sdk::glob::g_ScriptProfiler);
}
inline bool eligible(Batch& s,Job& q,Ptr* owner,Ptr cache,Ptr lock){
    if(!q.from || !q.to || q.from==q.to || !q.out || !q.path || !owner || !*owner ||
       !currentScan(s) || depth || verification ||
       id(q.path,sdk::rt::FleetSource_pathCount) || read<P>(q.path,sdk::rt::FleetSource_pathHead) ||
       read<P>(q.path,sdk::rt::FleetSource_pathTail))return false;
    const P c=P(*owner);
    if(c+sdk::rt::StarRoute_table!=P(cache) || c+sdk::rt::StarRoute_lock!=P(lock) ||
       !live(*owner,read<P>(Ptr(image),sdk::db::CCountry),s.cid,sdk::rt::CCountry_id))return false;
    const auto db=read<P>(Ptr(image),sdk::db::CGalacticObject);
    if(!live(q.from,db,q.src,sdk::rt::CGalacticObject_id)||!live(q.to,db,q.dst,sdk::rt::CGalacticObject_id))return false;
    const Id n=id(Ptr(db),sdk::rt::FleetSource_maxSystem)+1;
    if(!n||n>fleet_path::Prefix::limit||slot(q.from)>=n||slot(q.to)>=n)return false;
    const Id count=id(*owner,sdk::rt::StarRoute_usableCount);
    const P data=read<P>(*owner,sdk::rt::StarRoute_usable+sdk::rt::BypassIds_data);
    if(!count||!data)return false;
    if(!s.country){
        s.country=c;s.table=P(cache);s.lock=P(lock);s.db=db;s.capacity=n;s.nUsable=count;s.list=data;
    }
    return s.country==c && s.table==P(cache) && s.lock==P(lock) && s.db==db &&
           s.capacity==n && s.nUsable==count && s.list==data;
}
inline void probe(Job& q){
    bool negative=false;
    auto& p=q.lane->prefix;
    if(p.live)q.goal=p.path(q.dst,P(q.to),negative);
    if(q.goal)++batch->stats[Hits];
}
inline void Finish(Ptr out,Ptr node,Ptr path,Ptr cache,Ptr lock,Ptr nodes,const uint8_t* flags,unsigned n){
    auto& q=*job;auto& s=*batch;
    if(q.finished || out!=q.out||path!=q.path||P(cache)!=s.table||P(lock)!=s.lock||!node||
       n!=s.capacity||!currentScan(s)){reject(Wrong);return;}
    q.finished=true;
    if(q.goal){
        auto& v=q.check;
        v.ref.take(node);v.candidate.take(q.goal);
        if(v.ref.unavailable||v.candidate.unavailable||v.ref.steps.empty()){
            reject(Wrong);return;
        }
        v.cache=cache;v.wi=v.ref.steps.size()-1;
        v.wj=v.wi?v.wi-1:0;
        if(v.ref.steps!=v.candidate.steps||!border::sameWrites(v.ref.steps,v.candidate.steps)){
            reject(BadWrites);return;
        }
    }else{
        // R12/R14/R15 are passed by the existing country writer stub.
        // Never preserve stack addresses, nor a state-1 (tentative) node.
        ULONG_PTR low,high;GetCurrentThreadStackLimits(&low,&high);
        fleet_path::Key key{};key.sid=q.src;key.source=P(q.from);
        auto& p=q.lane->prefix;
        if(P(nodes)>=low && P(nodes)+n*sizeof(Node)==P(flags) &&
           P(flags)+n*sdk::rt::AStarState_stride<=high && P(nodes)+slot(q.to)*sizeof(Node)==P(node) &&
           p.take(key,(const Node*)nodes,flags,n,false))++s.stats[Built];
        else {p.reset();s.invalid=true;++s.stats[Skipped];}
    }
}
inline void Observe(P site,Ptr table,const u* key,Ptr value){
    auto& s=*batch;
    if(!key||!value)return;
    if(job && job->goal && job->finished && site==sdk::site::BorderBypass_Insert+sdk::rt::FleetSource_callSize){
        job->check.observed(table,{*key,read<u>(value,sdk::rt::SDistanceJumpInfo_cost),
                                   read<uint16_t>(value,sdk::rt::SDistanceJumpInfo_jumps)});
    }else if(s.negative && site==sdk::site::StarRoute_Failure+sdk::rt::FleetSource_callSize){
        s.negative=false;
        const border::Write actual{*key,read<u>(value,sdk::rt::SDistanceJumpInfo_cost),
                                   read<uint16_t>(value,sdk::rt::SDistanceJumpInfo_jumps)};
        if(P(table)!=s.table || !(s.failed==actual))reject(BadWrites);
        else ++s.stats[NoPathWrites];
    }
}
inline bool matches(const Job& q,Ptr answer){
    const auto& v=q.check;
    if(answer!=q.out || !q.finished || v.bad_write || v.ref.steps.empty())return false;
    const auto n=v.ref.steps.size();
    if(read<int64_t>(q.out,sdk::rt::SDistanceJumpInfo_cost)!=q.goal->cost ||
       read<uint16_t>(q.out,sdk::rt::SDistanceJumpInfo_jumps)!=n-1 ||
       id(q.path,sdk::rt::FleetSource_pathCount)!=n)return false;
    auto p=read<Ptr>(q.path,sdk::rt::FleetSource_pathTail);Ptr last=nullptr;
    for(const auto& e:v.ref.steps){
        if(!p||read<Ptr>(p,sdk::rt::FleetSource_stepNext)!=last||
           id(p,sdk::rt::FleetSource_stepID)!=e.system||id(p,sdk::rt::FleetSource_stepMethod)!=e.method)
            return false;
        last=p;p=read<Ptr>(p,sdk::rt::FleetSource_stepPrev);
    }
    return !p && last==read<Ptr>(q.path,sdk::rt::FleetSource_pathHead);
}
Ptr Entry(Ptr out,Ptr from,Ptr to,Ptr path,Ptr* owner,Ptr cache,Ptr lock){
    const auto native=[&](){return original(out,from,to,path,owner,cache,lock);};
    if(!batch||batch->invalid)return native();
    auto& s=*batch;
    if(job || P(_ReturnAddress())!=image+sdk::site::StarRoute_Miss+sdk::rt::FleetSource_callSize){
        s.invalid=true;return native();
    }
    if(s.negative){reject(BadWrites);return native();}
    ++s.stats[Calls];
    Job q{out,from,to,path,id(from,sdk::rt::CGalacticObject_id),id(to,sdk::rt::CGalacticObject_id)};
    if(!eligible(s,q,owner,cache,lock)){
        s.invalid=true;++s.stats[Skipped];return native();
    }
    q.lane=s.line(from,q.src);
    if(!q.lane){++s.stats[Spill];return native();}
    Scope<Job> active(job,&q);
        probe(q);
    if(q.goal && s.arm==1){
        // Unused position 3 holds the goal slot at the native call site.
        // The fifth argument is scratch, overwritten by the writer.
        return country_finish(out,q.goal,Ptr(P(slot(to))),path,nullptr,cache,lock);
    }
    const auto before=Draws::take(s);
    Ptr ans=native();
    if(!(Draws::take(s)==before))reject(Random);
    if(q.goal){
        if(!matches(q,ans))reject(BadWrites);
        else{
            ++s.stats[Checked];const u len=q.check.ref.steps.size();
            s.stats[Steps]+=len;s.stats[Logical]+=len*(len-1)/2;s.stats[Observed]+=q.check.writes;
        }
    }else if(!q.finished){
        ++s.stats[Failures];
        // No negative caching: preserve the engine caller's failure insert.
        if(s.arm==2){
            const auto hops=read<uint16_t>(out,sdk::rt::SDistanceJumpInfo_jumps);
            if(ans!=out || hops!=UINT16_MAX || id(path,sdk::rt::FleetSource_pathCount))reject(Wrong);
            s.failed={border::pairKey(q.src,q.dst),read<u>(out,sdk::rt::SDistanceJumpInfo_cost),hops};
            s.negative=true;
        }
    }
    return ans;
}
struct Active { Active(){++users;} ~Active(){--users;} };
bool Weekly(Ptr self){
    const auto choice=requested.load(std::memory_order_acquire);
    if(!choice || fault.load() || !ai::InCountryUpdate() ||
        P(_ReturnAddress())!=image+sdk::rt::StarRoute_weeklyReturn)return weekly(self);
    if(batch){batch->invalid=true;return weekly(self);}
    const auto aiPtr=ai::CountryObject();
    if(!aiPtr)return weekly(self);
    Active hold;
    Batch local{};
    local.ai=aiPtr;local.gen=ai::PhaseGeneration();local.cid=id(Ptr(aiPtr),sdk::rt::FleetSource_aiID);
    local.arm=Id(choice);++local.stats[Weeks];
    Scope<Batch> active(batch,&local);
    const bool answer=weekly(self);
    if(local.negative)reject(BadWrites);
    for(Id j=0;j<FieldCount;++j)if(local.stats[j])totals[j].fetch_add(local.stats[j],std::memory_order_relaxed);
    return answer;
}
inline int validMode(int level){
    return level>=0&&level<=2?level:0;
}
inline bool matchesBody(P fn,P len,Id expected){
    Id h=2166136261u;
    for(P i=0;i<len;++i)h=(h^read<uint8_t>(Ptr(image+fn+i),0))*16777619u;
    return h==expected;
}
inline void Install(){
    // This path shares the country solution writer, but never intercepts
    // an already successful country table lookup.
    const auto a=Ptr(image+sdk::fn::StarRoute_Weekly),b=Ptr(image+sdk::fn::StarRoute_Search);
    ready=sources_installed &&
        matchesBody(sdk::fn::StarRoute_Loop,sdk::rt::StarRoute_Loop_bytes,sdk::rt::StarRoute_Loop_hash)&&
        matchesBody(sdk::fn::StarRoute_Weekly,sdk::rt::StarRoute_Weekly_bytes,sdk::rt::StarRoute_Weekly_hash)&&
        matchesBody(sdk::fn::StarRoute_Query,sdk::rt::StarRoute_Query_bytes,sdk::rt::StarRoute_Query_hash)&&
        matchesBody(sdk::fn::StarRoute_Search,sdk::rt::StarRoute_Search_bytes,sdk::rt::StarRoute_Search_hash)&&
        matchesBody(sdk::fn::StarRoute_Edge,sdk::rt::StarRoute_Edge_bytes,sdk::rt::StarRoute_Edge_hash)&&
        matchesBody(sdk::fn::Gate_Collect,sdk::rt::Gate_Collect_bytes,sdk::rt::Gate_Collect_fingerprint)&&
        matchesBody(sdk::fn::Gate_Append,sdk::rt::Gate_Append_bytes,sdk::rt::Gate_Append_fingerprint)&&
        MH_CreateHook(a,(Ptr)Weekly,(Ptr*)&weekly)==MH_OK &&
        MH_CreateHook(b,(Ptr)Entry,(Ptr*)&original)==MH_OK &&
        EnableHook(b)==MH_OK && EnableHook(a)==MH_OK;
    Log("star_sources validated=%d",int(ready));
}
inline void Apply(int level){
    requested.store(ready?validMode(level):0,std::memory_order_release);
}
inline void Drain(){requested=0;while(users.load())Sleep(1);}
inline std::string Stats(){
    constexpr const char* labels[]={"weeks","calls","skipped","built","hits","checked","nodes","writes","observed",
                                    "failed","negative","write_diff","random_diff","mismatch","spill"};
    static_assert(_countof(labels)==FieldCount);
    std::string s="star_sources="+std::to_string(requested.load())+"(";
    for(Id j=0;j<FieldCount;++j){
        if(j)s+=' ';
        s+=labels[j];s+='=';s+=std::to_string(totals[j].load());
    }
    return s+" disabled="+std::to_string(int(!ready||fault.load()))+")";
}
} // namespace star
