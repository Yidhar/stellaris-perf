// Included inside perf_autodesign.cpp. Speculation covers only the first
// CreateShipDesign. The engine always owns the list walk, all real draws,
// role assignment, second fitting, validation, naming and registration.
namespace defaults {
using namespace perf::default_fitting;
using default_fields::Snapshot;

inline I readI(U at) { return *reinterpret_cast<const volatile I*>(at); }
inline I counter() { return readI(image+sdk::glob::CRandom_counter); }
inline I seed() { return readI(image+sdk::glob::CRandom_seed); }
inline I mirror() { return readI(image+sdk::glob::CSystem_RandomCount); }
inline I date() {
    U state=get<U>(image,sdk::glob::g_CurrentGameState);
    return state ? get<I>(state,sdk::rt::CGameState_date_hours)/24 : 0;
}
inline bool caller(U pc,U wanted) { return pc==image+wanted+sdk::rt::AutoDefault_callBytes; }
struct History {
    I id{},day{};
    std::vector<Prediction> sequence; // DB ordinals only; no game pointers survive a batch.
};
constexpr I bound=512;
History history[bound];
struct Score { U component; int64_t value; };
struct Result {
    Snapshot first{},second{};
    std::vector<Score> scores;
    U object{};
    I thread{},draws{},split{},error{},unexpected{},start{};
};
struct Item {
    Prediction spec{};
    U hull{};
    I origin{};
    Result left,right;
};
constexpr I draftSpan=80;
struct Window {
    History* hist{};
    U nation{},data{};
    I id{},day{},state{},length{},mode{},index{},ordinal{};
    I validAdopted{},workerValid{},registeredN{},checkCalls{},repacked{};
    I retriesUsed{},adopted{},workerAdopted{},checked{},samples{},created{},discarded{},missing{},veto{},waves{},peak{};
    uint64_t scores{},fields{};
    bool active{},stop{},birthSite{},fedPlan{},awPlan{},realHostAwake{},declined{};
    bool borrowed() const { return fedPlan || awPlan; }
    std::vector<Item> wave;
    std::vector<Prediction> actual;
    std::vector<Prediction> draft;
    I next{},streak{},breaks{},rejoins{},planned{},draftUsed{};
    bool ordinary{},drafting{},broken{};
};
struct Demand {
    Item* selected{};
    I start{},state{},draws{},nativeDraws{},badDraw{};
    bool committed{},created{};
    Result original;
};
struct Dispatch {
    U nation;
    I state,mode;
    Item* items;
    bool reverse,twins;
};
struct Totals {
    Count groups{},seen{},adopted{},worker{},checked{},samples{},discarded{},retries{},veto{},misses{};
} totals;
thread_local Window* batch;
thread_local Demand* demand;
thread_local Result* privateEval;
thread_local Result* record;
bool ready;
std::atomic<bool> attached{};

void fail(Window& w,const char* stage,const char* why) {
    w.active=false;
    w.stop=true;
    if (!failed.exchange(true)) Log("design_defaults_parallel disabled day=%u country=%u index=%u stage=%s reason=%s",
                                     w.day,w.id,w.index,stage,why);
}
void bypass(Window& w,I reason) {
    w.veto=reason;
    w.active=false;
    w.stop=true;
}
#include "perf_defaults_cooldown.hpp"
void score(U item,U dest,U returned) noexcept {
    auto& r=*record;
    if (!dest || dest!=returned || r.scores.size()>=2000000) { r.error=1; return; }
    if (r.error) return;
    try { r.scores.push_back({item,get<int64_t>(dest)}); } catch(...) { r.error=2; }
}
using DrawFn=I(*)(U,I);
I draw(U file,I line) {
    if (privateEval) {
        // None of the approved Create/role bodies need a global draw.
        // Isolate unexpected calls, then reject the whole precomputed wave.
        return Predict(seed(),privateEval->start+privateEval->unexpected++);
    }
    auto native=reinterpret_cast<DrawFn>(trampoline[Random]);
    if (!demand) return native(file,line);
    const U pc=U(_ReturnAddress());
    const I ord=caller(pc,sdk::site::AutoDefault_Seed)?0:caller(pc,sdk::site::AutoDefault_RoleSeed)?1:
                caller(pc,sdk::site::AutoDefault_SectionSeed)?2:caller(pc,sdk::site::AutoDefault_SlotSeed)?3:4;
    if (ord==4) return native(file,line); // e.g. serial name retries
    auto& d=*demand;
    const I before=counter(),v=native(file,line);
    if (ord!=d.nativeDraws || before!=I(d.start+ord) || counter()!=I(before+1) ||
        v!=Predict(d.state,before)) ++d.badDraw;
    ++d.nativeDraws;
    return v;
}
bool equal(const Result& a,const Result& b,char* msg,size_t cap,bool second) {
    if (a.error || b.error || a.unexpected || b.unexpected) {
        snprintf(msg,cap,"errors=%u/%u extra=%u/%u %s %s %s %s",a.error,b.error,a.unexpected,b.unexpected,
                 a.first.error,b.first.error,a.second.error,b.second.error);
        return false;
    }
    if ((!second || !a.first.words.empty() || !b.first.words.empty()) &&
        !default_fields::compare(a.first,b.first,msg,cap)) return false;
    if (second && a.draws!=b.draws) {
        snprintf(msg,cap,"branch %u/%u",a.draws,b.draws); return false;
    }
    if (second && a.draws==4 && !default_fields::compare(a.second,b.second,msg,cap)) return false;
    const size_t n=second?a.scores.size():a.split, m=second?b.scores.size():b.split;
    if (a.split!=b.split || n!=m) {
        snprintf(msg,cap,"weight lengths %u/%u %zu/%zu",a.split,b.split,n,m);return false;
    }
    for (size_t i=0;i<n;i++) {
        const auto& x=a.scores[i]; const auto& y=b.scores[i];
        if (x.component!=y.component || x.value!=y.value) {
            snprintf(msg,cap,"weight %zu template=%p/%p value=%lld/%lld",i,(void*)x.component,(void*)y.component,x.value,y.value);
            return false;
        }
    }
    return true;
}
using MakeFn=U(*)(U,U,U,U,U,U,U,U,U,U);
void calculate(Result& out,Item& t,Dispatch& p) {
    const I k=t.origin;
    auto f=reinterpret_cast<MakeFn>(image+sdk::fn::Auto_Create);
    const auto& key=t.spec.key;
    // Re-enter the normal fitting hooks: every worker owns a fresh TLS lease.
    const U d=f(p.nation,t.hull,0,key.owner,Predict(p.state,k),0,key.flag,0,0,0);
    out.object=d;
    if (!d || (d!=get<U>(image,sdk::glob::AutoDefault_nullDesign) && !default_role::detail::unregistered(image,d))) { out.error=3; return; }
    if (p.mode==1) return;
    out.split=I(out.scores.size());
    if (!default_fields::take(out.first,d,image)) { out.error=4; return; }
    if (p.mode==2) {
        out.draws=default_role::after(image,p.nation,t.hull,d,Predict(p.state,k+1),Predict(p.state,k+2),Predict(p.state,k+3));
        if (!out.draws || (out.draws==4 && !default_fields::take(out.second,d,image))) out.error=5;
    }
}
bool release(Result& r) noexcept {
    if (!r.object) return true;
    const U p=r.object;
    r.object=0;
    __try { return default_role::destroy(image,p); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void attempt(Result& out,Item& t,Dispatch& p) noexcept {
    try { calculate(out,t,p); } catch (...) { out.error=6; }
}
void make(Result& out,Item& t,Dispatch& p) noexcept {
    out.thread=GetCurrentThreadId(); out.start=t.origin;
    if (fitDepth || currentFit || memo.active || research || privateEval || record || ai::InCountryUpdate()) {
        out.error=7;return;
    }
    privateEval=&out;
    if (p.mode!=1) record=&out;
    __try { attempt(out,t,p); }
    __except(EXCEPTION_EXECUTE_HANDLER) { out.error=GetExceptionCode(); }
    record=nullptr;
    if (p.mode==2 && !release(out)) out.error=8;
    privateEval=nullptr;
    if (fitDepth || currentFit || memo.active || research) out.error=9;
}
void task(void* state,unsigned i) noexcept {
    auto& p=*static_cast<Dispatch*>(state);
    auto& t=p.items[p.twins?0:i];
    make((p.twins?i!=0:p.reverse)?t.right:t.left,t,p);
}
bool dispose(Window& w,Result& x) {
    if (!x.object) return true;
    ++w.discarded;
    if (release(x)) return true;
    fail(w,"cleanup","could not release temporary"); return false;
}
void clear(Window& w) {
    for (auto& i:w.wave) { dispose(w,i.left);dispose(w,i.right); }
    w.wave.clear();
}
bool checkSample(Window& w,Item* a,I n) {
    const I main=GetCurrentThreadId();
    I others=0;
    for (I i=0;i<n;i++) others+=a[i].left.thread!=main;
    if (!others) {bypass(w,11);return false;}
    // Choose among actual non-driver executions. The independent calculation
    // runs on the driver *before* any object of this wave is handed over.
    I pick=Predict(w.state,w.id^w.day^a->origin)%others;
    for (I i=0;i<n;i++) if (a[i].left.thread!=main && !pick--) {
        Item& chosen=a[i]; Result other;
        Dispatch p{w.nation,w.state,1,a,false,false};
        make(other,chosen,p);
        ++w.created;
        Snapshot real,copy;
        char why[384]="sample identity, ownership or layout";
        const bool same=other.thread==main && !other.error && !other.unexpected &&
              default_fields::take(real,chosen.left.object,image) && default_fields::take(copy,other.object,image) &&
              default_fields::compare(real,copy,why,sizeof why);
        dispose(w,other);
        if (!same) {fail(w,"spot",why);return false;}
        ++w.samples;
        return w.active;
    }
    return false;
}
bool run(Window& w,Item* a,I n,bool twins=false) {
    const I before=counter(),oldMirror=mirror(),tokens=default_token::count(image);
    const I passes=w.mode==2&&!twins?2:1;
    for (I pass=0;pass<passes;pass++) {
        Dispatch p{w.nation,w.state,w.mode,a,pass!=0,twins};
        default_tasks::Stats status{};
        const bool ok=default_tasks::run(image,twins?2:n,pass?8:16,pass!=0,&p,task,status);
        if (status.dispatched) ++w.waves;
        if (status.nThreads>w.peak) w.peak=status.nThreads;
        if (!ok) {
            const bool unchanged=before==counter() && w.state==seed() && oldMirror==mirror() &&
                                 tokens!=default_token::unknown && tokens==default_token::count(image);
            pool_cooldown::reject(w,status,a,n,pass,twins,unchanged);
            return false;
        }
        if (w.mode!=2) w.created+=n;
        for (I k=0;k<n;k++) {
            auto& x=pass?a[k].right:a[k].left;
            if (x.error||x.unexpected||(twins&&(a[k].right.error||a[k].right.unexpected))) {
                char why[300];snprintf(why,sizeof why,"entry %u: error %u unexpected %u %s %s",k,x.error,x.unexpected,x.first.error,x.second.error);
                fail(w,"worker",why);return false;
            }
        }
    }
    const bool sampled=w.mode==2 || checkSample(w,a,n);
    if (before!=counter() || w.state!=seed() || oldMirror!=mirror() || tokens!=default_token::count(image)) {
        fail(w,"join","random or token state changed");return false;
    }
    pool_cooldown::gate.reset();
    return sampled;
}
I guard(Window& w) {
    if (pool_cooldown::gate.blocked(w)) return pool_cooldown::cooling;
    if (!installed || timers || detail.load() || fitDepth || memo.active || ai::InCountryUpdate() ||
        research || privateEval || !perf::OnTickThread() || !weightReturn) return 1;
    if (!default_role::validate(image,true) || !default_tasks::ready(image)) return 2;
    if (get<uint8_t>(image,sdk::glob::AutoWeight_profiler) || get<uint8_t>(image,sdk::glob::CRandom_LogEnabled) ||
        get<uint8_t>(image,sdk::glob::CRandom_HistoryEnabled)) return 3;
    // The per-file random log has a separate switch. Access its
    // singleton on the original tick thread, never in the dispatch.
    const auto logger=reinterpret_cast<const unsigned char*(*)()>(image+sdk::fn::CRandomLog_Get)();
    if (!logger || (get<I>(U(logger),sdk::rt::CRandomLog_config)&1)) return 3;
    const auto lex=default_token::inspect(image,w.nation);
    if (!lex.ok() || lex.next!=readI(image+sdk::glob::CStaticLexer_Instance+sdk::rt::CStaticLexer_built) ||
        !get<U>(image+sdk::glob::CStaticLexer_Instance,sdk::rt::CStaticLexer_entries)) return 4;
    if (!Idle()) return 5;
    return 0;
}
bool registered(U countryPtr,I id) {
    const U db=get<U>(image,sdk::glob::TPdxRef_CCountry_pDatabase);
    const U ix=id&sdk::rt::TPdxRef_index_mask;
    if (!db || ix>=get<I>(db,sdk::rt::TPdxRefDatabase_capacity)) return false;
    const U table=get<U>(db,sdk::rt::TPdxRefDatabase_slots);
    return table && get<U>(table,ix*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object)==countryPtr;
}
U hullAt(const Window& w,I k) {
    return k<w.length?get<U>(w.data,k*sizeof(U)):0;
}
I locate(const Window& w,U hull) {
    for (I i=0;i<w.length;i++) if (hullAt(w,i)==hull) return i;
    return w.length;
}
bool prepareWave(Window& w,I first,I origin) {
    clear(w);
    if (w.stop) return false;
    auto& plan=w.drafting?w.draft:w.hist->sequence;
    auto end=End(plan.data(),I(plan.size()),first);
    if (w.drafting && end-first>draftSpan) end=first+draftSpan;
    if (w.borrowed() || w.drafting) {
        // Never extrapolate through observed serial registration draws.
        // Start the next independent span only at its actual native cursor.
        for (I j=first;j<end;++j) if (plan[j].boundary) {end=j+1;break;}
    }
    if (end-first<minWave) return false;
    try {w.wave.resize(end-first);} catch (...) {bypass(w,6);return false;}
    I r=origin;
    for (I i=first;i<end;i++) {
        auto& item=w.wave[i-first];
        item.spec=plan[i];
        item.origin=r; r+=item.spec.draws;
        item.hull=hullAt(w,item.spec.key.index);
        if (!item.hull) {bypass(w,7);return false;}
    }
    w.ordinal=first;
    if (!run(w,w.wave.data(),end-first)) {clear(w);return false;}
    return true;
}
void decline(Window& w,I reason) {
    clear(w);
    if (w.stop) return;
    if (!w.borrowed()) {bypass(w,reason);return;}
    w.active=false;w.declined=true;w.veto=reason; // continue observing the native list
}
// Called at the actual Add boundary, before either the first draw or Create.
// An unpredicted role/name draw invalidates every subsequent speculative item.
Item* select(Window& w,Prediction spec,I at,I origin) {
    if (!w.active || w.stop || at>=w.hist->sequence.size()) return nullptr;
    auto& old=w.hist->sequence[at];
    if (!(old.key==spec.key)) {decline(w,8);return nullptr;}
    if (at>=w.ordinal && at-w.ordinal<w.wave.size()) {
        auto& t=w.wave[at-w.ordinal];
        if (t.origin==origin) return &t;
        ++w.missing;
        if (w.borrowed()) {decline(w,9);return nullptr;}
        clear(w);
        if (w.mode==2 || w.stop) return nullptr;
        if (!Retry(w.retriesUsed)) {bypass(w,9);return nullptr;}
    }
    return prepareWave(w,at,origin)?&w.wave.front():nullptr;
}
void handBack(Window& w,Item& t,Demand&,U object) {
    ++w.adopted;
    if (w.drafting) ++w.draftUsed;
    if (t.left.thread!=GetCurrentThreadId()) ++w.workerAdopted;
    if (object!=get<U>(image,sdk::glob::AutoDefault_nullDesign)) {
        ++w.validAdopted;
        if (t.left.thread!=GetCurrentThreadId()) ++w.workerValid;
    }
    t.left.object=0; // From here on only Add can delete, reject or register it.
}
bool verifyRole(Window& w,Demand& d,Result& reference,U hull) noexcept {
    const auto r=d.start,s=d.state;
    privateEval=record=&reference;
    __try {
        reference.draws=default_role::after(image,w.nation,hull,reference.object,Predict(s,r+1),Predict(s,r+2),Predict(s,r+3));
        if (!reference.draws || (reference.draws==4 && !default_fields::take(reference.second,reference.object,image))) reference.error=10;
    }__except(EXCEPTION_EXECUTE_HANDLER) {reference.error=GetExceptionCode();}
    privateEval=record=nullptr;
    return !reference.error&&!reference.unexpected;
}
template<class F> U create(U a,U hull,U owner,U initial,U budget,U flag,F native) {
    if (!demand || privateEval) return native();
    if (!demand->selected) {
        auto d=native();
        demand->draws=(!d || d==get<U>(image,sdk::glob::AutoDefault_nullDesign) ||
            (get<I>(hull,sdk::rt::CShipSize_flags)&sdk::rt::AutoDefault_templateMask)) ? 1 : 2;
        return d;
    }
    auto& w=*batch;
    auto& d=*demand;
    auto* t=d.selected;
    if (d.created || d.badDraw || d.nativeDraws!=1 || a!=w.nation || !t || t->hull!=hull ||
        t->origin!=d.start || t->spec.key.actor!=get<I>(a,sdk::rt::CCountry_id) || I(owner)!=t->spec.key.owner ||
        I(flag)!=t->spec.key.flag || budget || I(initial)!=Predict(d.state,d.start) ||
        counter()!=I(d.start+1) || d.state!=seed()) {
        fail(w,"Create","different input or random position");return native();
    }
    d.created=true;
    auto& ref=d.original;
    const U predicted=t->left.object;
    const bool comparing=w.mode!=1;
    if (comparing) record=&ref;
    U original=0;
    if (comparing) {
        original=native();
        ref.split=I(ref.scores.size());
        record=nullptr;
        char why[360]="unreadable native result";
        if (!default_fields::take(ref.first,original,image) || !equal(t->left,ref,why,sizeof why,false) ||
            counter()!=I(d.start+1)) {
            fail(w,"Create compare",why);return original;
        }
    }
    const U result=w.mode==2 ? original : predicted;
    const bool valid=result && result!=get<U>(image,sdk::glob::AutoDefault_nullDesign);
    d.draws=(!valid || (get<I>(hull,sdk::rt::CShipSize_flags)&sdk::rt::AutoDefault_templateMask))?1:2;
    if (w.mode==3) {
        // A disposable serial control. Only it runs this predicted second
        // pass; the adopted object's role and second pass are still native.
        auto& second=t->right;
        second.object=original;
        ++w.created;
        const auto cursor=counter();
        const bool ok=verifyRole(w,d,second,hull);
        dispose(w,second);
        if (!ok || counter()!=cursor || !w.active) {
            fail(w,"control","invalid role, unexpected draw or destructor");
            return native();
        }
    }
    if (w.mode!=2) handBack(w,*t,d,result);
    if (w.mode==3) {
        w.scores+=t->left.split;w.fields+=t->left.first.words.size();
        // From this point keep only the second pass's ordered weights.
        ref.scores.clear();ref.split=0;
        ref.first.words.clear();
    }
    if (comparing) record=&ref;
    return result;
}
void postPopulate(U design) {
    if (!demand || privateEval) return;
    if (!demand->selected) {demand->draws=4;return;}
    auto& w=*batch;
    auto& d=*demand;
    record=nullptr;
    if (d.draws!=2 || d.nativeDraws!=4 || counter()!=I(d.start+4)) ++d.badDraw;
    d.draws=4;
    if (w.mode!=1 && !default_fields::take(d.original.second,design,image)) d.original.error=11;
}
void finishCheck(Window&,Demand&,Item&);
void preCommit() {
    if (!demand || privateEval || !demand->selected) return;
    record=nullptr;
    auto& d=*demand;
    if (counter()!=I(d.start+d.draws)) ++d.badDraw;
    d.committed=true;
    if (!failed) finishCheck(*batch,d,*d.selected);
}
void finishCheck(Window& w,Demand& d,Item& t) {
    ++w.checkCalls;
    w.repacked+=d.draws==4;
    w.registeredN+=d.committed;
    if (!d.created || !d.draws || d.badDraw || d.nativeDraws!=d.draws ||
        (!d.committed && counter()!=I(d.start+d.draws))) {
        fail(w,"draw","serial draw count, value or order differs");return;
    }
    if (w.mode!=1) {
        d.original.draws=d.draws;
        auto& other=w.mode==3?t.right:t.left;
        char why[384]{};
        if (!equal(other,d.original,why,sizeof why,true)) { fail(w,"final compare",why);return; }
        w.scores+=d.original.scores.size();
        w.fields+=d.original.first.words.size()+d.original.second.words.size();
        ++w.checked;
    }
}
#include "perf_defaults_repeat.hpp"
#include "perf_defaults_draft.hpp"
template<class F> U request(U a,U hull,U owner,U flag,F native) {
    auto* window=batch;
    if (!window || demand || privateEval || window->stop) return native();
    auto& w=*window;
    const I pos=w.index++;
    if (!a || !hull || pos>=maxItems || I(owner)>2 || (flag&255)>1) {
        bypass(w,10);return native();
    }
    I actor=get<I>(a,sdk::rt::CCountry_id);
    Prediction spec{{locate(w,hull),actor,I(owner),I(flag)&255},0};
    if (spec.key.index==w.length) {bypass(w,7);return native();}
    if (w.birthSite && (actor!=w.id || spec.key.owner || spec.key.flag)) {
        bypass(w,13);return native();
    }
    if (!w.birthSite && !pos && !spec.key.owner && !spec.key.flag && actor==w.id) {
        w.ordinary=draft::ordinary(a);
        if (draft::prepare(w) && (w.active || !guard(w))) w.drafting=w.active=true;
    }
    if (w.drafting && (a!=w.nation || spec.key.owner || spec.key.flag)) {
        draft::leave(w); // the native owner boundary starts a separate sequence
        if (w.stop) return native();
    }
    if (a!=w.nation) {
        if (!registered(a,actor) || !spec.key.owner || (pos && w.actual.back().key.owner==spec.key.owner)) {
            bypass(w,12);return native();
        }
        clear(w);w.nation=a;
        if (w.active) {
            const I reason=guard(w);
            if (reason) {bypass(w,reason);return native();}
        }
    }
    // Donors supply ordinals and branch counts only. All fitting inputs,
    // including the actual nation, are taken from the recipient's Add.
    if (!w.birthSite && !w.declined && !w.borrowed() && pos+1>=repeat::minCold) {
        if (pos+1==repeat::minCold && actor==w.id && !spec.key.owner) {
            w.realHostAwake=repeat::isAwakened(a);
            w.awPlan=repeat::usePrior(w,spec.key);
        } else if (spec.key.owner==1 && w.actual.back().key.owner!=1) {
            w.fedPlan=repeat::borrow(w,pos,spec.key);
        }
    }
    if (w.borrowed() && !w.declined && !w.active) {
        const I reason=guard(w);
        if (reason) {bypass(w,reason);return native();}
        w.active=true;
    }
    Demand d{};
    d.start=counter();d.state=seed();
    Item immediate;
    Item* item=w.drafting?draft::take(w,spec.key,d.start):select(w,spec,pos,d.start);
    if (!item && w.mode==2 && !failed && !w.stop && !w.declined) {
        immediate.spec=spec;immediate.hull=hull;immediate.origin=d.start;
        if (run(w,&immediate,1,true)) item=&immediate;
    }
    if (item && w.mode==2) {
        char why[360]{};
        if (!equal(item->left,item->right,why,sizeof why,true)) {fail(w,"A/B",why);item=nullptr;}
    }
    if (item && (!w.active || counter()!=d.start || seed()!=d.state)) {
        fail(w,"guard","state changed after dispatch");item=nullptr;
    }
    d.selected=item;
    struct RequestLease { ~RequestLease() { demand=nullptr;record=nullptr; } };
    U result;
    {
        demand=&d;
        RequestLease active;
        result=native();
    }
    if (item && !failed && !d.committed) finishCheck(w,d,*item);
    // For native-only requests learn the branch via Create and Populate
    // observers, without treating registration's extra draws as role draws.
    spec.draws=d.draws;
    if (w.realHostAwake || spec.key.owner==1) spec.boundary=counter()!=I(d.start+d.draws);
    if (w.borrowed() && !w.declined && pos<w.hist->sequence.size()) {
        const auto& prior=w.hist->sequence[pos];
        if (spec.draws!=prior.draws || (spec.boundary && !prior.boundary)) {
            ++w.missing;
            decline(w,9);
        }
    }
    if (w.actual.size()==pos) w.actual.push_back(spec);
    return result;
}
void publish(Window& w) {
    totals.groups.fetch_add(1,std::memory_order_relaxed);
    totals.seen.fetch_add(w.index,std::memory_order_relaxed);
    totals.adopted.fetch_add(w.adopted,std::memory_order_relaxed);
    totals.worker.fetch_add(w.workerAdopted,std::memory_order_relaxed);
    totals.checked.fetch_add(w.checked,std::memory_order_relaxed);
    totals.samples.fetch_add(w.samples,std::memory_order_relaxed);
    totals.discarded.fetch_add(w.discarded,std::memory_order_relaxed);
    totals.retries.fetch_add(w.retriesUsed,std::memory_order_relaxed);
    totals.veto.fetch_add(w.veto!=0,std::memory_order_relaxed);
    totals.misses.fetch_add(w.missing,std::memory_order_relaxed);
}
template<class F> U group(U a,U ret,F native) {
    const I mode=requested.load(std::memory_order_relaxed);
    if (privateEval) privateEval->error=12; // a speculative first fit cannot itself refresh
    if (!perf::OnTickThread()) return native();
    if (batch || demand || privateEval || fitDepth) {
        repeat::ticket.stage=0;
        // Keep the enclosing wave alive until its owner releases it. Neither
        // the nested Add nor its draws/scores belong to the suspended Add.
        if (batch) bypass(*batch,14);
        struct Suspended {
            Demand* outer;
            Result* recorder;
            ~Suspended() {demand=outer;record=recorder;}
        } suspended{demand,record};
        demand=nullptr;record=nullptr;
        return native();
    }
    if (!mode || !attached || failed.load(std::memory_order_relaxed) || !a) return native();
    repeat::Chain chain{};
    chain.site=repeat::kind(ret);
    if (chain.site==repeat::Daily) repeat::ticket.clear();
    else if (chain.site==repeat::Other) {repeat::ticket.clear();return native();}
    Window w{};
    w.birthSite=chain.site!=repeat::Daily;
    w.mode=mode;w.id=get<I>(a,sdk::rt::CCountry_id);w.state=seed();
    w.nation=a;w.day=date();
    U db=get<U>(image,sdk::glob::TGameDatabase_CShipSizeDatabase_pInstance);
    if (!db || !registered(a,w.id)) return native();
    w.length=get<I>(db,sdk::rt::AutoDefault_hullCount);
    w.data=get<U>(db,sdk::rt::AutoDefault_hullData);
    if (!w.length || !w.data || w.length>16384) return native();
    if (w.birthSite && !chain.enter(w,ret)) {
        repeat::refused.fetch_add(1,std::memory_order_relaxed);
        return native();
    }
    auto& h=w.birthSite?repeat::ticket.plan:history[w.id%bound];
    w.hist=&h;
    if (!w.birthSite && (h.id!=w.id || h.day>w.day)) h.sequence.clear();
    const bool hadHistory=!h.sequence.empty();
    try { w.actual.reserve(maxItems); } catch (...) {return native();}
    if (w.mode && (!h.sequence.empty() || w.mode==2)) {
        const I reason=guard(w);
        if (reason) {bypass(w,reason);publish(w); return native();}
        w.active=true;
    }
    struct Lease {
        Window& w;
        ~Lease() { batch=nullptr; clear(w); }
    };
    U result;
    {
        batch=&w;
        Lease active{w};
        result=native();
    }
    if (w.birthSite) chain.finish(w);
    else {
        h.id=w.id;h.day=w.day;
        draft::remember(w);
        draft::publish(w);
        if (w.fedPlan) repeat::fedAdopted.fetch_add(w.adopted-w.draftUsed,std::memory_order_relaxed);
        if (w.awPlan) repeat::coldAwake.fetch_add(w.adopted,std::memory_order_relaxed);
        repeat::remember(w);
        repeat::storeFederation(w);
        if (!w.stop && w.actual.size()==w.index) h.sequence.swap(w.actual);
        else if (!hadHistory || (w.veto!=pool_cooldown::unavailable && w.veto!=pool_cooldown::busy))
            h.sequence.clear(); // Keep a proven daily plan across a refused dispatch.
    }
    if (w.created!=w.discarded+w.adopted) fail(w,"lifetime","temporary count differs");
    publish(w);
    return result;
}

constexpr Part additional[]={Defaults,Add,Commit,Random};
inline bool needed(unsigned n) {
    for (auto p:additional) if (n==p) return true;
    return false;
}
// Hooks are created, but disabled by default. Switch only on the tick thread
// before workers start; never free a trampoline on a setting change.
void sync() {
    if (!installed || !ready || timers || batch) return;
    if (repeat::ticket.stage) repeat::ticket.clear(); // never carry a creation ticket across a tick
    const I currentMode=requested.load();
    if (pool_cooldown::gate.misses) pool_cooldown::gate.tick(currentMode,seed(),date());
    const bool want=currentMode!=0 && !failed.load();
    if (want && repeat::resetClock(seed(),date())) {
        draft::bank.clear();
        for (auto& h:history) h.sequence.clear();
    }
    if (want==attached) return;
    bool ok=true;
    for (auto n:additional) {
        auto p=(void*)(image+guards[n].addr);
        if ((want?MH_QueueEnableHook(p):MH_QueueDisableHook(p))!=MH_OK) ok=false;
    }
    if (ok && MH_ApplyQueued()==MH_OK) attached=want;
    else {
        failed=true;
        attached=false;
        for (auto n:additional) MH_QueueDisableHook((void*)(image+guards[n].addr));
        MH_ApplyQueued();
        Log("design_defaults_parallel: hook transition failed, staying native");
    }
    if (!attached) {
        repeat::clear();
        draft::bank.clear();
        for (auto& h:history) h.sequence.clear();
    }
}
std::string stats() {
    char buf[416];
    snprintf(buf,sizeof buf," design_defaults_parallel=%u(groups=%llu seen=%llu adopted=%llu from_worker=%llu checked=%llu spot=%llu discarded=%llu misses=%llu retries=%llu veto=%llu failed=%d)",
        requested.load(),totals.groups.load(),totals.seen.load(),totals.adopted.load(),totals.worker.load(),
        totals.checked.load(),totals.samples.load(),totals.discarded.load(),totals.misses.load(),
        totals.retries.load(),totals.veto.load(),int(failed.load()));
    std::string line(buf);
    snprintf(buf,sizeof buf," design_repeat(awake_use=%llu grants=%llu direct=%llu birth_use=%llu fed_use=%llu refused=%llu)",
        repeat::coldAwake.load(),repeat::learned.load(),repeat::direct.load(),
        repeat::birthAdopted.load(),repeat::fedAdopted.load(),repeat::refused.load());
    line+=buf;
    snprintf(buf,sizeof buf," design_draft(issued=%llu adopted=%llu breaks=%llu rejoins=%llu)",
             draft::issued.load(),draft::accepted.load(),draft::breaks.load(),draft::rejoins.load());
    return line+buf;
}
} // namespace defaults
