// Included in the gateway TU. No engine state is read by a new thread. A
// round is exactly one *joined* movement pass, not a day or a rendering frame.
namespace failed_path {
using U=uintptr_t;
using I=uint32_t;
using B=uint8_t;
using Find=U (*)(Ptr,Ptr,Ptr);
using Dispatch=U (*)(Ptr,Ptr,Ptr,Ptr);
using Worker=U (*)(Ptr);
using Gate=int (*)(Ptr,Ptr,Ptr);
using Edge=int (*)(const void*,Ptr,int,Ptr,Ptr);
Find originalFind;
Dispatch originalDispatch;
Worker originalWorker;
Gate checkSystem;
Edge checkEdge;
bool ready;
std::atomic<bool> broken{};
std::atomic<int> requested{};
constexpr I hintLimit=65536,recordLimit=2048,period=10;
struct Key {
    I fid,src,dst,settings,access,owner,flags,level,cloak,origin;
    bool operator==(const Key&) const=default;
};
struct Hint { Key key; u tick; I delay; u native; };
struct Row {
    Key key{};
    I delay{},proof{},why{},count{},size{},edges{},error{};
    bool failed{};
    u cost{},native{};
    bool unknown{};
};
struct Pass {
    u tick{};
    U game{};
    int arm{};
    bool indexed{},pending{};
    I minCountry{};
    u minimum{};
    proof_edges::Index index{};
    std::atomic<I> used{};
    Row rows[recordLimit]{};
};
Pass pass;
Hint hints[hintLimit]{};
std::atomic<bool> runningPass{};
thread_local bool worker;
struct Entry { I flags, country; Row* row; bool visited, predicted; };
thread_local Entry* find;
struct Totals {
    Counter batches{},maps{},build{},rows{},failed{},eligible{},proofs{},hits{},verified{},mismatch{},
            denied{},network{},limit{},guards{},backoff{},nodes{},edges{},time{};
} tally;
enum Why : I { First=1,Delay,NoIndex,Context,WrongTarget,EmptyTable,ShortSystem,ShortBypass,
    Blocker,Module,Flags,Hostile,Owner,Malformed,Attempt,NoKernel,Cheap };
template<class T>T get(U p,ptrdiff_t k=0){return sources::rd<T>(p,k);}
inline U pointer(U k){return get<U>(image,k);}
inline bool leaf(U p,ptrdiff_t slot,U fn) {return p && get<U>(p) && get<U>(get<U>(p),slot)==image+fn;}
inline I key(I n){return n&I(sdk::rt::TPdxRef_index_mask);}
inline bool live(U db,I no,U obj,ptrdiff_t off){return sources::real(db,no,obj,off);}
inline bool empty(U path) {
    return path && !get<I>(path,sdk::rt::FleetSource_pathCount) &&
       !get<U>(path,sdk::rt::FleetSource_pathHead) && !get<U>(path,sdk::rt::FleetSource_pathTail);
}
struct Random {
    I counter,seed,mirror;
    bool operator==(const Random&) const=default;
    static Random read(){return {get<I>(image,sdk::glob::CRandom_counter),get<I>(image,sdk::glob::CRandom_seed),
                                 get<I>(image,sdk::glob::CSystem_RandomCount)};}
};
void stop(const char* why) {
    if(!broken.exchange(true)){
        state::Note(state::Id::FailedPath,state::Level::Locked,why);
        Log("failed_path_proof disabled: %s",why);
    }
}
// Detect any controller whose out-of-range diplomatic access might invoke
// script. Empty slots are not countries. A null entry has a separate early exit.
I countryCoverage() {
    const U db=pointer(sdk::db::CCountry);
    if(!db)return 0;
    I n=get<I>(db,sdk::rt::FleetSource_maxSystem)+1;
    U slots=get<U>(db,sdk::rt::TPdxRefDatabase_slots);
    if(!slots || !n || n>hintLimit || n>get<I>(db,sdk::rt::TPdxRefDatabase_capacity))return 0;
    I low=~I(0);
    for(I i=0;i<n;++i) {
        U c=get<U>(slots,i*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object);
        if(!c)continue;
        I len=get<I>(c,sdk::rt::FleetSource_relationCount);
        if(key(get<I>(c,sdk::rt::CCountry_id))!=i || len>sdk::rt::TPdxRef_index_mask ||
           !get<U>(c,sdk::rt::FleetSource_relationData))return 0;
        if(len<low)low=len;
    }
    return low;
}
bool validIndex() {
    if(!pass.index.build(image))return false;
    const auto& index=pass.index;
    for(I k=0;k<index.n;++k) {
        U p=U(index.nodes[k].system);
        if(p && !leaf(p,sdk::rt::WormLock_validSlot,sdk::fn::AutoDefault_True))return false;
    }
    // Rebuild from actual directed active_connections. If expansion ever
    // fails, the original per-system bypass marks still force fallback.
    pass.index.connect(image);
    pass.minCountry=countryCoverage();
    return true;
}
I guard(const Row& x,Ptr a,Ptr b,Ptr path,Ptr data,Ptr owner) {
    const auto& index=pass.index;
    if(!pass.indexed)return NoIndex;
    if(!empty(U(path)) || !owner || a==b || index.slot(a)<0 || index.slot(b)<0 ||
       !live(pointer(sdk::db::CFleet),x.key.fid,get<U>(U(data)),sdk::rt::CFleet_id))return WrongTarget;
    const U c=get<U>(U(data),sdk::rt::FleetSource_dataCountry);
    if(!live(pointer(sdk::db::CCountry),x.key.owner,c,sdk::rt::CCountry_id) ||
       !leaf(c+sdk::rt::Proof_countryValid,sdk::rt::WormLock_validSlot,sdk::fn::AutoDefault_True))return Owner;
    const U other=get<U>(U(owner));
    if(!other || other!=pointer(sdk::rt::FleetSource_dummyCountry) || x.key.level>=8 ||
       !leaf(other+sdk::rt::Proof_countryValid,sdk::rt::WormLock_validSlot,sdk::fn::AutoDefault_False))return Context;
    if(get<I>(c,sdk::rt::FleetSource_systemCount)<index.n || !get<U>(c,sdk::rt::Proof_systemData))return ShortSystem;
    const I count=get<I>(c,sdk::rt::FleetSource_bypassCount);
    if(count>sdk::rt::TPdxRef_index_mask || (count && !get<U>(c,sdk::rt::Proof_bypassData)))return EmptyTable;
    if(key(x.key.owner)>=index.minRelations)return Blocker;
    U mod=get<U>(c,sdk::rt::Proof_module);
    if(!leaf(mod,sdk::rt::Proof_moduleSlot,sdk::fn::AutoDefault_True) &&
       !leaf(mod,sdk::rt::Proof_moduleSlot,sdk::fn::AutoDefault_False))return Module;
    if(x.key.access!=~I(0) || (x.key.settings!=2 && x.key.settings!=3) ||
       (x.key.flags&~I(sdk::rt::Proof_extraFleet-1)) || !(x.key.flags&sdk::rt::FleetSource_lane) ||
       (x.key.cloak && (int32_t(x.key.cloak)<0 || !(x.key.flags&sdk::rt::FleetSource_skipHostile))) ||
       get<B>(image,sdk::glob::g_ScriptProfiler) ||
       get<B>(image,sdk::glob::AuraFleet_HostilityOverride))return Flags;
    // The cost routine never loads cloak if skipHostile is set. The
    // independent hostile gate still checks detection using the engine's
    // original strength. Its intel lookup and date leaves are fingerprinted.
    // Never accept a follower branch, or a short hostility table.
    if((x.key.flags&sdk::rt::Proof_hostileFlag) && key(x.key.owner)>=pass.minCountry)return Hostile;
    return Attempt;
}
// Only the ordinary directed lane passes an ordinal to ValidateEdge. The
// validator reads only the first word of this predecessor record. Keep data
// (including the special origin) and the access struct exactly as received.
void evaluate(Row& x,Ptr a,Ptr b,Ptr path,Ptr data,Ptr owner) {
    x.why=guard(x,a,b,path,data,owner);
    if(x.why!=Attempt)return;
    const auto& index=pass.index;
    path_proof::Proof p;
    using Access=bool(*)(Ptr,Ptr);
    const auto canUse=(Access)(image+sdk::fn::FleetSource_BypassAccess);
    Ptr c=get<Ptr>(U(data),sdk::rt::FleetSource_dataCountry);
    const I limit=get<I>(U(c),sdk::rt::FleetSource_bypassCount);
    const auto outcome=p.prove(index,key(x.key.src),key(x.key.dst),
        [&](unsigned v) {return checkSystem(index.nodes[v].system,data,owner);},
        [&](unsigned from,unsigned v,unsigned ordinal) {
            if(ordinal>=proof_edges::Index::capacity) {
                // Every incoming directed entry is present. Its source and
                // target must pass the same cached permission calls as the
                // engine. This is a superset: skip the extra membership
                // restriction, never synthesize or rely on a TLS ordinal.
                const auto& arc=index.links[ordinal-proof_edges::Index::capacity];
                return path_proof::mayLink(key(id(arc.source,sdk::rt::CBypass_id)),
                    key(id(arc.target,sdk::rt::CBypass_id)),limit,
                    [&]{return canUse(c,arc.source) && canUse(c,arc.target);},x.unknown) ? 0 : 1;
            }
            const U node[4]={U(index.nodes[from].system)};
            return checkEdge(node,index.nodes[v].system,int(ordinal),data,owner);
        });
    x.proof=I(outcome);
    x.size=p.count;x.count=p.visited;x.edges=p.edges;
    // An over-approximation proves the answer, not the absence of side
    // effects on a different branch of the native search. Do not suppress
    // a possible uncached access script anywhere in that search.
    if (x.unknown || (limit<index.portLimit &&
        (index.connectReason!=proof_edges::Good || limit<index.activeLimit))) {
        x.why=ShortBypass;
        return;
    }
    if(outcome!=path_proof::Closed)x.delay=period;
}
template<class Fn>
Ptr kernel(Ptr result,Ptr a,Ptr b,Ptr path,Ptr data,Ptr access,Fn run) {
    Entry& f=*find;
    if(f.visited || !a || !b || !result || !data || !access)return run();
    f.visited=true;
    U ship=get<U>(U(data)),c=get<U>(U(data),sdk::rt::FleetSource_dataCountry);
    if(!ship || !c || ship==pointer(sdk::rt::FleetSource_dummyFleet))return run();
    const I fid=get<I>(ship,sdk::rt::CFleet_id);
    if(key(fid)>=hintLimit || !live(pointer(sdk::db::CFleet),fid,ship,sdk::rt::CFleet_id))return run();
    I pos=pass.used.fetch_add(1,std::memory_order_relaxed);
    if(pos>=recordLimit)return run();
    Row& x=pass.rows[pos];x={};f.row=&x;
    x.key={fid,id(a,sdk::rt::CGalacticObject_id),id(b,sdk::rt::CGalacticObject_id),
           f.flags,f.country,get<I>(c,sdk::rt::CCountry_id),get<I>(U(data),sdk::rt::FleetSource_dataFlags),
           get<I>(U(access),sdk::rt::FleetSource_ownerFlags),get<I>(U(data),sdk::rt::FleetSource_dataCloak),
           id(get<Ptr>(U(data),sdk::rt::FleetSource_origin),sdk::rt::CGalacticObject_id)};
    auto native=[&]() {
        const u start=now();
        Ptr resultPtr=run();
        x.native=now()-start;
        return resultPtr;
    };
    const Hint& prior=hints[key(fid)];
    if(prior.tick+1!=pass.tick || prior.key!=x.key){x.why=First;return native();}
    if(prior.delay){x.why=Delay;x.delay=prior.delay-1;return native();}
    // Time only chooses whether to try a fresh proof, never the answer.
    if(prior.native<pass.minimum){x.why=Cheap;return native();}
    x.native=prior.native; // a proof hit is not a new engine measurement
    const auto t=now();
    const Random saved=Random::read();
    evaluate(x,a,b,path,data,access);
    if (pass.arm==2 && saved!=Random::read()) {
        x.error=1;stop("probe_random_delta");
    }
    x.cost=now()-t;
    if(x.why!=Attempt || x.proof!=path_proof::Closed || broken.load(std::memory_order_relaxed))return native();
    f.predicted=true;
    const int64_t sentinel=-int64_t(sdk::rt::FleetSource_failureMagnitude);
    if(pass.arm==1){memcpy(result,&sentinel,sizeof sentinel);return result;}
    const B keep=get<B>(U(path),sdk::rt::FleetSource_pathKeep);
    const Random before=Random::read();
    Ptr returned=native();
    if(returned!=result || get<int64_t>(U(result))!=sentinel || !empty(U(path)) ||
       keep!=get<B>(U(path),sdk::rt::FleetSource_pathKeep) || before!=Random::read()){
        x.error=1;stop("wrong_result_path_or_rng");
    }
    return returned;
}
U entry(Ptr data,Ptr params,Ptr path) {
    U caller=U(_ReturnAddress())-image;
    if(!worker || find || !params || caller!=sdk::site::Proof_find+sdk::rt::FleetSource_callSize)
        return originalFind(data,params,path);
    Entry temp{get<I>(U(params),sdk::rt::Proof_findFlags),get<I>(U(params),sdk::rt::Proof_findCountry)};
    sources::Local<Entry*> scope(find,&temp);
    U r=originalFind(data,params,path);
    if(temp.row) {
        temp.row->failed=!(r&255);
        if(temp.predicted && !temp.row->failed){temp.row->error=1;stop("findpath_succeeded");}
    }
    return r;
}
U work(Ptr task) {
    sources::Local<bool> inside(worker,runningPass.load(std::memory_order_acquire) && !worker);
    return originalWorker(task);
}
void finish() {
    const I n=pass.used.load();
    if(n>recordLimit){++pass.tick;return;}
    u failures=0,probes=0,hits=0,visits=0,edges=0,cost=0,mismatch=0,cold=0,net=0,cap=0,delay=0;
    for(I i=0;i<n;++i) {
        const auto& x=pass.rows[i];
        auto& h=hints[key(x.key.fid)];
        // If an ID was seen twice in this pass, neither result is a hint.
        // Merge only after join. No worker writes to another worker's record.
        if(h.tick==pass.tick)h.key.fid=~I(0);
        else h={x.key,pass.tick,x.delay,x.native};
        if(!x.failed)h.key.fid=~I(0);
        failures+=x.failed;
        mismatch+=x.error;
        cost+=x.cost;
        if(x.why==Delay){++delay;continue;}
        if(x.why==First){++cold;continue;}
        if(x.why!=Attempt)continue;
        ++probes;
        visits+=x.size;edges+=x.edges;
        net+=x.proof==path_proof::Network;
        cap+=x.proof==path_proof::EdgeBudget || x.proof==path_proof::NodeBudget;
        hits+=x.proof==path_proof::Closed;
    }
    for(I i=0;i<n;++i) {
        const auto& x=pass.rows[i];
        if(x.failed && !x.delay && x.native>=pass.minimum &&
           hints[key(x.key.fid)].key.fid==x.key.fid){pass.pending=true;break;}
    }
    tally.rows+=n;tally.failed+=failures;tally.eligible+=n-cold;tally.proofs+=probes;tally.hits+=hits;
    if(pass.arm==2)tally.verified+=hits;
    tally.mismatch+=mismatch;tally.nodes+=visits;tally.edges+=edges;
    tally.time+=cost;tally.network+=net;tally.limit+=cap;tally.guards+=n-cold-delay-probes;tally.backoff+=delay;
}
U dispatch(Ptr raw,Ptr fun,Ptr sched,Ptr extra) {
    const int setting=requested.load(std::memory_order_acquire);
    if(!OnTickThread() || runningPass.load() || U(_ReturnAddress())!=image+sdk::site::Proof_dispatch+sdk::rt::FleetSource_callSize)
        return originalDispatch(raw,fun,sched,extra);
    ++pass.tick;
    const U game=pointer(sdk::glob::g_CurrentGameState);
    if(!setting || !game || broken || !ready || !installed || loading || depth || profile || mode==2 ||
       source_mode==2 || prune_mode==2 || sources::setting==2 || sources::accessSetting==2 ||
       get<I>(image,sdk::glob::g_nThreadSafetyState)!=sdk::rt::Proof_safetyValue ||
       get<B>(image,sdk::glob::CRandom_Forbidden)!=1 || get<B>(image,sdk::glob::CRandom_LogEnabled) ||
       get<B>(image,sdk::glob::CRandom_HistoryEnabled)){
        pass.pending=false;
        return originalDispatch(raw,fun,sched,extra);
    }
    if(pass.game!=game){pass.game=game;pass.pending=false;++pass.tick;}
    pass.arm=setting;
    pass.minimum=(frequency*30+999999)/1000000;
    pass.used=0;
    auto t=now();
    pass.indexed=pass.pending && validIndex();
    pass.pending=false;
    tally.build+=now()-t;
    ++tally.batches;
    if(pass.indexed)++tally.maps;
    runningPass.store(true,std::memory_order_release);
    const auto r=originalDispatch(raw,fun,sched,extra);
    runningPass.store(false,std::memory_order_release);
    finish();
    return r;
}
bool can(U caller) {
    return worker && find && !find->visited && caller==sdk::rt::FleetSource_kernelRet &&
        !depth && !current && !verification && !asking && !frontier && !reuse &&
        !sources::week && !sources::step && !sources::ask && !sources::search && !broken;
}

void install() {
    checkSystem=(Gate)(image+sdk::fn::FleetSource_CheckSystem);
    checkEdge=(Edge)(image+sdk::fn::FleetBypass_ValidateEdge);
    // Original, unmodified bytes: called before the hook batch is applied.
    ready=sources::link(sdk::site::Proof_dispatch,sdk::fn::Proof_Dispatch) &&
          sources::link(sdk::site::Proof_find,sdk::fn::FleetBypass_FindPath) &&
          sources::link(sdk::site::Proof_edge,sdk::fn::FleetBypass_ValidateEdge) &&
          sources::link(sdk::site::FleetSource_kernel,sdk::fn::FleetBypass_Search) &&
          sources::code(sdk::fn::FleetBypass_Search,sdk::rt::FleetSource_Kernel_bytes,sdk::rt::FleetSource_Kernel_fingerprint) &&
          sources::code(sdk::fn::FleetSource_CachedRelation,sdk::rt::FleetSource_CachedRelation_bytes,sdk::rt::FleetSource_CachedRelation_fingerprint) &&
          sources::code(sdk::fn::FleetSource_BypassAccess,sdk::rt::BypassOnce_Cached_bytes,sdk::rt::BypassOnce_Cached_fingerprint) &&
          sources::code(sdk::fn::Gate_Collect,sdk::rt::Gate_Collect_bytes,sdk::rt::Gate_Collect_fingerprint) &&
          sources::code(sdk::fn::Proof_Dispatch,sdk::rt::Proof_Dispatch_bytes,sdk::rt::Proof_Dispatch_fingerprint) &&
          sources::code(sdk::fn::Proof_Worker,sdk::rt::Proof_Worker_bytes,sdk::rt::Proof_Worker_fingerprint) &&
          sources::code(sdk::fn::FleetBypass_FindPath,sdk::rt::Proof_Find_bytes,sdk::rt::Proof_Find_fingerprint) &&
          sources::code(sdk::fn::FleetBypass_ValidateEdge,sdk::rt::Proof_Edge_bytes,sdk::rt::Proof_Edge_fingerprint) &&
          sources::code(sdk::fn::FleetSource_CheckSystem,sdk::rt::Proof_System_bytes,sdk::rt::Proof_System_fingerprint) &&
          sources::code(sdk::rt::Proof_Lane,sdk::rt::Proof_Lane_bytes,sdk::rt::Proof_Lane_fingerprint) &&
          sources::code(sdk::rt::Proof_Friendly,sdk::rt::Proof_Friendly_bytes,sdk::rt::Proof_Friendly_fingerprint) &&
          sources::code(sdk::rt::Proof_Access,sdk::rt::Proof_Access_bytes,sdk::rt::Proof_Access_fingerprint) &&
          sources::code(sdk::rt::Proof_Hostile,sdk::rt::Proof_Hostile_bytes,sdk::rt::Proof_Hostile_fingerprint) &&
          sources::code(sdk::rt::Proof_Cost,sdk::rt::Proof_Cost_bytes,sdk::rt::Proof_Cost_fingerprint) &&
          sources::code(sdk::rt::Proof_Tail,sdk::rt::Proof_Tail_bytes,sdk::rt::Proof_Tail_fingerprint) &&
          sources::code(sdk::rt::Proof_Gate1,sdk::rt::Proof_Gate1_bytes,sdk::rt::Proof_Gate1_fingerprint) &&
          sources::code(sdk::rt::Proof_Gate2,sdk::rt::Proof_Gate2_bytes,sdk::rt::Proof_Gate2_fingerprint) &&
          sources::code(sdk::rt::Proof_Gate3,sdk::rt::Proof_Gate3_bytes,sdk::rt::Proof_Gate3_fingerprint) &&
          sources::code(sdk::rt::Proof_Hyper,sdk::rt::Proof_Hyper_bytes,sdk::rt::Proof_Hyper_fingerprint) &&
          sources::code(sdk::rt::Proof_enemy,sdk::rt::Proof_enemy_bytes,sdk::rt::Proof_enemy_fingerprint) &&
          sources::code(sdk::rt::Proof_checkFleets,sdk::rt::Proof_checkFleets_bytes,sdk::rt::Proof_checkFleets_fingerprint) &&
          sources::code(sdk::rt::Proof_own,sdk::rt::Proof_own_bytes,sdk::rt::Proof_own_fingerprint) &&
          sources::code(sdk::rt::Proof_Detect,sdk::rt::Proof_Detect_bytes,sdk::rt::Proof_Detect_fingerprint) &&
          sources::code(sdk::rt::Proof_Intel,sdk::rt::Proof_Intel_bytes,sdk::rt::Proof_Intel_fingerprint) &&
          sources::code(sdk::rt::Proof_DateA,sdk::rt::Proof_DateA_bytes,sdk::rt::Proof_DateA_fingerprint) &&
          sources::code(sdk::rt::Proof_DateB,sdk::rt::Proof_DateB_bytes,sdk::rt::Proof_DateB_fingerprint) &&
          sources::code(sdk::rt::Proof_IntelLookup,sdk::rt::Proof_IntelLookup_bytes,sdk::rt::Proof_IntelLookup_fingerprint) &&
          sources::bind(sdk::fn::Proof_Worker,work,originalWorker) &&
          sources::bind(sdk::fn::FleetBypass_FindPath,entry,originalFind) &&
          sources::bind(sdk::fn::Proof_Dispatch,dispatch,originalDispatch);
    if(!ready)stop("hook_or_layout");
}
std::string stats() {
    char buf[640];
    snprintf(buf,sizeof buf," failed_path_proof=%d(ready=%d disabled=%d batches=%llu maps=%llu build_us=%.3f kernels=%llu failed=%llu previous=%llu attempts=%llu proofs=%llu checked=%llu mismatches=%llu nodes=%llu edges=%llu network=%llu budget=%llu guards=%llu cooldown=%llu check_us=%.3f)",
        requested.load(),int(ready),int(broken.load()),tally.batches.load(),tally.maps.load(),
        tally.build.load()*1.e6/frequency,tally.rows.load(),tally.failed.load(),tally.eligible.load(),tally.proofs.load(),
        tally.hits.load(),tally.verified.load(),tally.mismatch.load(),tally.nodes.load(),tally.edges.load(),
        tally.network.load(),tally.limit.load(),tally.guards.load(),tally.backoff.load(),tally.time.load()*1.e6/frequency);
    return buf;
}
} // namespace failed_path
