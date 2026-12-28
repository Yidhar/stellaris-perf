// Only the market-eligibility subquery in a single Candidates window.
// Resource tradeability, price, candidate weights and design selection still use the engine.
// Included by perf_autodesign.cpp: share the existing Candidates detour, do not hook it twice.
namespace market_rule {
bool ready;
using U=uintptr_t;
using Ask=uint32_t (*)(const void*,unsigned,const void*,void*);
using Find=U (*)(U,unsigned);
Ask native;
U image;
std::atomic<unsigned> request{};
std::atomic<bool> failed{};
std::atomic<unsigned> feedback{};
template<class T> T rd(U p,ptrdiff_t o=0){ T x;memcpy(&x,(const void*)(p+o),sizeof x);return x; }
U active(U db){return reinterpret_cast<Find>(image+sdk::fn::CGameRules_Lookup)(db+sdk::rt::CGameRules_rule_table,sdk::rt::Market_rule_index);}
struct List {
    U v[16];unsigned n;
    bool load(U p,ptrdiff_t data,ptrdiff_t count) {
        n=p?rd<unsigned>(p,count):0;
        if (!n)return true;
        if (n>16)return false;
        U a=rd<U>(p,data);
        if (!a)return false;
        memcpy(v,(const void*)a,n*sizeof(U));return true;
    }
    bool same(U p,ptrdiff_t data,ptrdiff_t count) const {
        if(n!=(p?rd<unsigned>(p,count):0))return false;
        if(!n)return true;
        U a=rd<U>(p,data);
        return a && !memcmp(v,(const void*)a,n*sizeof(U));
    }
    bool has(U key) const {
        for(unsigned i=0;i<n;i++)if(v[i]==key)return true;
        return false;
    }
};
// A proof over the effective script, not just the scripted rule's name. Reject all side effects,
// saved target references, caller-controlled scopes, context changes, foreign expressions and maps.
// In particular, a valid-civic predicate may call modded IsPossible *if the civic is owned*.
struct Proof {
    unsigned budget=48,types{},civic{},valid{},perk{};
    U deniedVT{},deniedBody{};
    int walk(U x,unsigned depth,const List& civics,const List& perks){
        if(!x||depth>10||!budget)return 1;
        --budget;
        const U vt=rd<U>(x), k=vt-image;
        const U body=rd<U>(vt,sizeof(void*)*sdk::vt::CTrigger_ActualEvaluate)-image;
        deniedVT=k;deniedBody=body;
        if(rd<U>(vt,sizeof(void*)*sdk::vt::CTrigger_Evaluate)!=image+sdk::fn::CTrigger_Evaluate ||
           rd<U>(vt,sizeof(void*)*sdk::vt::CTrigger_IsScopeOk)!=image+sdk::fn::CTrigger_IsScopeOk ||
           rd<uint8_t>(x,sdk::rt::CTrigger_owns_map)||rd<U>(x,sdk::rt::CTrigger_map))return 2;
        if(!depth && (k!=sdk::rt::CAndTrigger_vtable||body!=sdk::fn::CAndTrigger_ActualEvaluate))return 3;
        if(body==sdk::fn::CAndTrigger_ActualEvaluate||body==sdk::fn::COrTrigger_ActualEvaluate||
           body==sdk::fn::CNorTrigger_ActualEvaluate||body==sdk::fn::CNandTrigger_ActualEvaluate){
            if(rd<U>(vt,sizeof(void*)*sdk::vt::CTrigger_GetSupportedScopes)!=image+sdk::fn::Market_ZeroMask)return 4;
            const U a=rd<U>(x,sdk::rt::CTrigger_children+sdk::rt::CPdxArray_data);
            const unsigned n=rd<unsigned>(x,sdk::rt::CTrigger_children+sdk::rt::CPdxArray_count);
            if(!a||!n||n>16)return 5;
            for(unsigned i=0;i<n;++i)
                if(int e=walk(rd<U>(a,sizeof(U)*i),depth+1,civics,perks))return e;
            return 0;
        }
        if(k==sdk::rt::Market_CScriptedTrigger_vtable && body==sdk::fn::CScriptedTrigger_ActualEvaluate){
            if(rd<uint8_t>(x,sdk::rt::CScriptedTrigger_mode)!=sdk::rt::Market_script_direct)return 6;
            return walk(rd<U>(x,sdk::rt::CScriptedTrigger_inner),depth+1,civics,perks);
        }
        // Only comparisons of immutable database references. No third-party leaf can be substituted.
        if(k==sdk::rt::Market_CIsCountryTypeTrigger_vtable && body==sdk::fn::CIsCountryTypeTrigger_ActualEvaluate){++types;return rd<U>(x,sdk::rt::Market_predicate_definition)?0:7;}
        if(k==sdk::rt::Market_CHasCivicTrigger_vtable && body==sdk::fn::CHasCivicTrigger_ActualEvaluate){++civic;}
        else if(k==sdk::rt::Market_CHasValidCivicTrigger_vtable && body==sdk::fn::CHasValidCivicTrigger_ActualEvaluate){++valid;}
        else if(k==sdk::rt::Market_CHasCrisisPerkTrigger_vtable && body==sdk::fn::CHasCrisisPerkTrigger_ActualEvaluate){++perk;}
        else return 8;
        U q=rd<U>(x,sdk::rt::Market_predicate_definition);
        if(!q)return 9;
        // HasCrisisPerk searches a *nested* list: iterate levels, then their perks.
        // No level means false. Without a proof of every inner row leave all nonempty cases alone.
        if(k==sdk::rt::Market_CHasCrisisPerkTrigger_vtable)return perks.n?11:0;
        return civics.has(q)?10:0;
    }
};
struct Entry {
    U db,script,country,type,gov,cp,overridePtr;
    uint32_t id;
    List civics,perks;
    int block;
    bool value;
    int begin(U d,U c){
        __try{
            if(!d||!c||d!=rd<U>(image,sdk::glob::CGameRules_Instance))return 12;
            db=d;country=c;
            type=rd<U>(c,sdk::rt::Market_country_type);gov=rd<U>(c,sdk::rt::Market_country_government);cp=rd<U>(c,sdk::rt::Market_country_crisis);
            if(!type||!gov||!civics.load(gov,sdk::rt::Market_civic_data,sdk::rt::Market_civic_count)||!perks.load(cp,sdk::rt::Market_level_data,sdk::rt::Market_level_count))return 13;
            overridePtr=rd<U>(image,sdk::glob::CGameRules_override);
            script=active(d);
            if(!script||rd<unsigned>(script,sdk::rt::CScriptedRule_index)!=sdk::rt::Market_rule_index)return 14;
            Proof proof;
            int result=proof.walk(script+sdk::rt::CScriptedRule_tree,0,civics,perks);
            // Match the audited vanilla or Secrets Beyond The Gates leaf sets.
            const bool stock = proof.types == sdk::rt::Market_base_type && proof.civic == sdk::rt::Market_base_civic &&
                               proof.valid == sdk::rt::Market_base_valid && proof.perk == sdk::rt::Market_base_perk;
            const bool extended = proof.types == sdk::rt::Market_extended_type && proof.civic == sdk::rt::Market_extended_civic &&
                                  proof.valid == sdk::rt::Market_extended_valid && proof.perk == sdk::rt::Market_extended_perk;
            if (!result && !stock && !extended) result=15;
            if(result && feedback.load(std::memory_order_relaxed)<8 && feedback.fetch_add(1)<8)Log("market_rule_once: rejected candidate id=%u gate=%d type=%u civic=%u valid=%u perk=%u vt=%llx body=%llx",
                id,result,proof.types,proof.civic,proof.valid,proof.perk,proof.deniedVT,proof.deniedBody);
            return result;
        }__except(EXCEPTION_EXECUTE_HANDLER){return 16;}
    }
    bool same(U d,U c) const {
        // Same Candidates and no structural mutations during the pure weight scan are required.
        // Check the live input values as well: no digest or pointer standing for array contents.
        __try {
            return c==country && d==db && rd<U>(image,sdk::glob::CGameRules_override)==overridePtr && (!overridePtr||active(d)==script) &&
                rd<U>(c,sdk::rt::Market_country_type)==type && rd<U>(c,sdk::rt::Market_country_government)==gov && rd<U>(c,sdk::rt::Market_country_crisis)==cp &&
                civics.same(gov,sdk::rt::Market_civic_data,sdk::rt::Market_civic_count) && perks.same(cp,sdk::rt::Market_level_data,sdk::rt::Market_level_count);
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};
// One TLS stack scope per complete CComponentTemplate candidate walk. Nested scans
// keep no active table; returning to the interrupted one invalidates its witness.
struct Window {
    U owner;
    uint64_t lease;
    bool poisoned;
    Entry e;
    unsigned arm;
    bool seen,inside;
    uint64_t calls,hits,bypass,changed,bad,rng,checked,mix;
};
thread_local Window* cur{};
enum Stat {
    Calls, Hits, Checked, Bypass, Bad, Rng, Changed, Foreign,
    First, Second, Upgrade, FirstHits, SecondHits, UpgradeHits,
    FirstChecked, SecondChecked, UpgradeChecked,
    CreatePass, RefitPass, OutsidePass,
    CreateHits, RefitHits, OutsideHits,
    CreateChecked, RefitChecked, OutsideChecked, N
};
using Count=ThreadCounts<struct MarketTag,N>;
inline unsigned rng(){return *reinterpret_cast<volatile const unsigned*>(image+sdk::glob::CRandom_counter);}
__declspec(noinline) uint32_t AskCountry(const void* db,unsigned index,const void* country,void* reason){
    // The caller is already known to have tested that this country is valid.
    Window* w=cur;
    if(!w || index!=sdk::rt::Market_rule_index || U(_ReturnAddress())!=image+sdk::site::Market_Query + sdk::rt::Market_call_size || reason || !country ||
       rd<U>(U(_AddressOfReturnAddress()),sdk::rt::Market_parent_return)!=image+sdk::site::Market_Resource + sdk::rt::Market_call_size ||
       w->inside) return native(db,index,country,reason);
    if(w->owner!=U(country)){++w->mix;return native(db,index,country,reason);}
    // Never let a nested pass or an invalid fitting supply a later answer.
    if(w->poisoned || !currentFit || currentFit!=w->lease ||
       failed.load(std::memory_order_relaxed) || !MarketAllowed() || phase::GuiDepth() ||
       rd<uint8_t>(image,sdk::glob::g_ScriptProfiler)){
        w->poisoned=true;
        return native(db,index,country,reason);
    }
    // A fitting verification scope must always finish with the real engine value.
    const unsigned arm=(weight::checkingComponents || weight::DesignMode()==2) ? 2u : w->arm;
    bool hit=false,bypass=false,changed=false,fresh=false;
    uint32_t answer=0;
    bool diff=false,rngDiff=false;
    auto& cache=w->e;
    if(arm){
        const auto id=rd<uint32_t>(U(country),sdk::rt::CCountry_id);
        if(!w->seen){
            fresh=w->seen=true;
            cache.id=id;
            cache.block=id==UINT32_MAX?18:cache.begin(U(db),U(country));
            bypass=cache.block!=0;
        }else if(cache.block)bypass=true;
        else if(cache.id!=id||!cache.same(U(db),U(country))){
            changed=true;bypass=true;cache.block=17;
        }else{
            hit=true;answer=cache.value;
        }
    }
    if(!hit||arm==2){
        w->inside=true;
        const auto before=arm==2?rng():0;
        const uint32_t real=native(db,index,country,reason);
        if(arm==2){
            w->checked+=hit;
            rngDiff=!bypass&&before!=rng();
            diff=hit&&real!=answer;
        }
        w->inside=false;
        answer=real;
        if(fresh&&!bypass)cache.value=answer!=0;
    }
    ++w->calls;w->hits+=hit;w->bypass+=bypass;w->changed+=changed;w->bad+=diff;w->rng+=rngDiff;
    if (diff || rngDiff) ::perf::state::Note(::perf::state::Id::Market, ::perf::state::Level::Locked, "value_or_rng");
    if((diff||rngDiff) && !failed.exchange(true))
        Log("market_rule_once divergence: id=%u cached=%d engine=%u rng=%d; disabled",
            cache.id,int(cache.value),answer,int(rngDiff));
    return answer;
}
constexpr U ordinary = sdk::site::Market_Ordinary + sdk::rt::Market_call_size;
constexpr U power = sdk::site::Market_Power + sdk::rt::Market_call_size;
constexpr U upgrade = sdk::site::Market_Upgrade + sdk::rt::Market_call_size;
struct Binding {
    Window* old;
    explicit Binding(Window* w):old(cur){cur=w;}
    ~Binding(){cur=old;}
};
template<class F>
__declspec(noinline) U Run(U caller,U c,U d,U e,const F& next){
    const unsigned cfg=request.load(std::memory_order_relaxed);
    // A valid research upgrade now owns its own private generation. A zero
    // token (including rejected or recursive upgrades) never opens a cache.
    if(cur || !cfg || !c || !d || !e || memo.active || !MarketAllowed() ||
       !installed || !weightReturn || !trampoline[Candidates] ||
       !currentFit || !fitDepth || country!=e ||
       (caller!=ordinary && caller!=power && caller!=upgrade) ||
       phase::GuiDepth() || failed.load(std::memory_order_relaxed) ||
       rd<uint8_t>(image,sdk::glob::g_ScriptProfiler)){
        if(cur)cur->poisoned=true;
        Binding pause(nullptr);
        return next();
    }
    Window w{};
    w.arm=cfg;
    w.owner=e;
    w.lease=currentFit;
    // Physical slot loops and logical fitting lifetimes are different:
    // an independent refit can run the same ordinary loop as a new design.
    const int origin = !currentFit ? 2 : fromCreate ? 0 : 1;
    const U result=[&]{
        Binding binding(&w);
        return next();
    }();
    // Count accepted windows separately from actual rule hits. Some scans
    // (for example upgrades without any market predicate) make no such query.
    const int pass = caller == ordinary ? 0 : caller == power ? 1 : 2;
    Count::Add(First + pass);
    if (w.hits) Count::Add(FirstHits + pass, w.hits);
    if (w.checked) Count::Add(FirstChecked + pass, w.checked);
    Count::Add(CreatePass + origin);
    if (w.hits) Count::Add(CreateHits + origin, w.hits);
    if (w.checked) Count::Add(CreateChecked + origin, w.checked);
    if(w.calls){
        Count::Add(Calls,w.calls);
        if(w.hits)Count::Add(Hits,w.hits);
        if(w.checked)Count::Add(Checked,w.checked);
        if(w.bypass)Count::Add(Bypass,w.bypass);
        if(w.changed)Count::Add(Changed,w.changed);
        if(w.bad)Count::Add(Bad,w.bad);
        if(w.rng)Count::Add(Rng,w.rng);
    }
    if(w.mix)Count::Add(Foreign,w.mix);
    return result;
}
void SetMode(int mode){request=mode==1||mode==2?unsigned(mode):0;}
bool branch(U site, U target, unsigned char opcode) {
    return rd<uint8_t>(image,site) == opcode &&
           site + sdk::rt::Market_call_size + rd<int32_t>(image,site + sdk::rt::Market_rel32_offset) == target;
}
bool call(U site, U target) { return branch(site, target, sdk::rt::Market_call_opcode); } // x64 CALL rel32
bool fingerprint(U code, size_t length, uint32_t expected) {
    uint32_t h=2166136261;
    const auto* bytes=reinterpret_cast<const uint8_t*>(image+code);
    for (size_t i=0;i<length;++i) h=(h^bytes[i])*16777619u;
    return h==expected;
}

bool Install(U base) {
    image=base;
    if (!call(sdk::site::Market_Query, sdk::fn::CGameRules_EvaluateWithCountryAsThis) ||
        !call(sdk::site::Market_Resource, sdk::fn::CMarket_IsValidResource) ||
        !call(sdk::site::Market_Evaluate, sdk::fn::CScriptedRule_Evaluate) ||
        !call(sdk::site::Market_Lookup, sdk::fn::CGameRules_Lookup) ||
        rd<uint64_t>(image, sdk::fn::CGameRules_Lookup) != sdk::rt::CGameRules_Lookup_head ||
        !branch(sdk::site::Market_PerkTail, sdk::fn::CCountry_HasCrisisPerk, sdk::rt::Market_jump_opcode) ||
        !fingerprint(sdk::fn::CGameRules_EvaluateWithCountryAsThis, sdk::rt::Market_country_bytes, sdk::rt::Market_country_fingerprint) ||
        !fingerprint(sdk::fn::CMarket_IsValidResource, sdk::rt::Market_resource_bytes, sdk::rt::Market_resource_fingerprint) ||
        !fingerprint(sdk::fn::CCanBuyOnMarketTrigger_ActualEvaluate, sdk::rt::Market_buy_bytes, sdk::rt::Market_buy_fingerprint) ||
        !fingerprint(sdk::fn::CHasCrisisPerkTrigger_ActualEvaluate, sdk::rt::Market_perk_bytes, sdk::rt::Market_perk_fingerprint) ||
        !fingerprint(sdk::fn::CCountry_HasCrisisPerk, sdk::rt::Market_check_perk_bytes, sdk::rt::Market_check_perk_fingerprint)) {
        Log("market_rule_once unavailable: market ABI or script call sites changed");
        return false;
    }
    if (!fingerprint(sdk::fn::Auto_Candidates, sdk::rt::Auto_Candidates_bytes, sdk::rt::Auto_Candidates_fingerprint) ||
        !call(sdk::site::Market_Ordinary, sdk::fn::Auto_Candidates) ||
        !call(sdk::site::Market_Power, sdk::fn::Auto_Candidates) ||
        !call(sdk::site::Market_Upgrade, sdk::fn::Auto_Candidates)) {
        Log("market_rule_once unavailable: Candidates or its callers changed");
        return false;
    }
    void* p=(void*)(image+sdk::fn::CGameRules_EvaluateWithCountryAsThis);
    // The parent has already installed and fingerprinted Candidates. Only add the country wrapper.
    const bool ok=MH_CreateHook(p,(void*)AskCountry,(void**)&native)==MH_OK && perf::EnableHook(p)==MH_OK;
    Log("market_rule_once: %s",ok?"using existing Candidates window":"country hook unavailable");
    return ok;
}
std::string Stats(){
    if(!ready)return request.load()?" | market_rule_once=unavailable":"";
    char b[640];
    snprintf(b,sizeof b," | market_rule_once=%u(calls=%llu hits=%llu checked=%llu bypass=%llu "
             "changed=%llu mismatch=%llu rng=%llu foreign=%llu disabled=%d "
             "passes=%llu/%llu/%llu pass_hits=%llu/%llu/%llu pass_checked=%llu/%llu/%llu "
             "fit_pass=%llu/%llu/%llu fit_hits=%llu/%llu/%llu fit_checked=%llu/%llu/%llu)",request.load(),
             Count::Sum(Calls),Count::Sum(Hits),Count::Sum(Checked),Count::Sum(Bypass),Count::Sum(Changed),
             Count::Sum(Bad),Count::Sum(Rng),Count::Sum(Foreign),int(failed.load()),
             Count::Sum(First),Count::Sum(Second),Count::Sum(Upgrade),
             Count::Sum(FirstHits),Count::Sum(SecondHits),Count::Sum(UpgradeHits),
             Count::Sum(FirstChecked),Count::Sum(SecondChecked),Count::Sum(UpgradeChecked),
             Count::Sum(CreatePass),Count::Sum(RefitPass),Count::Sum(OutsidePass),
             Count::Sum(CreateHits),Count::Sum(RefitHits),Count::Sum(OutsideHits),
             Count::Sum(CreateChecked),Count::Sum(RefitChecked),Count::Sum(OutsideChecked));
    return b;
}
} // namespace market_rule
