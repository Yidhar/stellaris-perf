// CComponentTemplate::CanBeBuiltBy(template, country, EDesignOwner).
// Three integer arguments, result in AL. No tooltip parameter; both the
// owner and the member prerequisite path use a null output. This is not
// IsAllowed: that one depends on previous slots and must always run.
using BuildFn=bool(*)(U,U,uint32_t);
thread_local availability::Bucket* buildTable{};
// 0 = outside a valid fitting, high bit set = valid fitting. 1 is never a live token.
constexpr uint64_t noBuildFit=1;
thread_local uint64_t armedFit{noBuildFit};
std::atomic<int> buildMode{};
std::atomic<bool> buildFailed{};
bool buildReady, buildActive;

struct BuildTag {};
enum BuildCounter { Lookups, Bypass, Tested, Changed, RandomChanged, BuildStride };
constexpr int ZeroFitCandidates=4*BuildStride;
ThreadCounts<BuildTag,ZeroFitCandidates+1> builds;

// Nothing in this allow-list is inferred from a text file or a cache hit.
// A nonempty valid_for_country may only be an unadorned AND of one positive
// has_technology leaf, with no map writes, logger or profiler. The layouts
// and exact virtual methods are checked before enabling that case.
bool simpleCountryTech;
bool checkPredicateTables() {
    auto table=[](U vt,U actual,U mask) {
        auto target=[vt](int slot){return get<U>(image+vt,slot*sizeof(U));};
        return target(sdk::vt::CTrigger_Evaluate)==image+sdk::fn::CTrigger_Evaluate &&
            target(sdk::vt::CTrigger_ActualEvaluate)==image+actual &&
            target(sdk::vt::CTrigger_GetSupportedScopes)==image+mask &&
            target(sdk::vt::CTrigger_IsScopeOk)==image+sdk::fn::CTrigger_IsScopeOk;
    };
    uint32_t h=2166136261;
    for (U j=0;j<sdk::rt::AutoBuild_actualLength;++j)
        h=(h^get<uint8_t>(image+sdk::fn::AutoBuild_actual,j))*16777619u;
    return h==sdk::rt::AutoBuild_actualHash &&
        table(sdk::vt::AutoBuild_andTable,sdk::fn::CAndTrigger_ActualEvaluate,sdk::fn::AutoBuild_maskAny) &&
        table(sdk::vt::AutoBuild_techTable,sdk::fn::AutoBuild_actual,sdk::fn::AutoBuild_maskCountry);
}
bool simpleTechnology(U a) {
    auto plain=[](U node,U vt) {
        return node && get<U>(node)==image+vt && !get<uint8_t>(node,sdk::rt::CTrigger_owns_map) && !get<U>(node,sdk::rt::CTrigger_map);
    };
    const U root=a+sdk::rt::AutoBuild_predicate;
    if (!simpleCountryTech || get<int>(a,sdk::rt::AutoBuild_countryConditions)!=1 || !plain(root,sdk::vt::AutoBuild_andTable))
        return false;
    const U v=get<U>(root,sdk::rt::CTrigger_children+sdk::rt::CPdxArray_data);
    if (!v) return false;
    const U leaf=get<U>(v);
    return plain(leaf,sdk::vt::AutoBuild_techTable) && get<U>(leaf,sdk::rt::AutoBuild_technology)!=0;
}
bool pureBuild(U component) {
    // For both country paths, reject custom prerequisite graphs.
    const U root=component+sdk::rt::AutoBuild_prerequisite;
    int n=get<int>(root,sdk::rt::AutoAnd_n);
    if (!n) return true;
    if (n<0 || n>4) return false;
    auto data=get<U>(root,sdk::rt::AutoAnd_data);
    if (!data) return false;
    // The ordinary owner path may already have decoded the same program
    // in fastTech during this call. Never run a technology lookup twice.
    auto& pm=programs[hash(root)];
    if (pm.serial==serial && pm.root==root && pm.children==data && pm.n==n) return true;
    for(int j=0;j<n;++j) {
        auto node=get<U>(data,j*sizeof(U));
        if (!node || get<U>(get<U>(node),sdk::vt::AutoPrereq_check*sizeof(U))!=image+sdk::fn::Auto_Tech ||
            !get<U>(node,sdk::rt::AutoTech_tech)) return false;
    }
    return true;
}
static __declspec(noinline) availability::Bucket* getBuildTable() {
    if (!buildTable) buildTable=static_cast<availability::Bucket*>(
        RegisterTable(sizeof(availability::Bucket)*availability::buckets));
    return buildTable;
}
static __declspec(noinline) bool fitBuild(U a,U b,uint32_t owner,int mode) {
    const auto native=reinterpret_cast<BuildFn>(trampoline[Available]);
    // An invalidated fitting must never share a reusable generation zero,
    // even if a caller bypasses the Candidates dispatch.
    if (!currentFit) return native(a,b,owner);
    auto table=buildTable;
    if (!table) table=getBuildTable();
    if (!table) return native(a,b,owner);
    const availability::Key key{a,b,currentFit,owner};
    bool hit;
    auto* line=table[availability::index(a)].probe(key,hit);
    const bool expected=hit && line->answer;
    if (hit && mode==1) return expected;
    const bool verify=mode==2;
    const int group=verify ? ((ai::InCountryUpdate()?0:2)+!fromCreate)*BuildStride:0;
    const auto before=verify?get<uint32_t>(image,sdk::glob::CRandom_counter):0;
    // Verify the actual engine answer including AND, not the fastTech replacement.
    const bool prior=checkingBuild;
    if (verify) checkingBuild=true;
    const bool actual=native(a,b,owner);
    if (verify) checkingBuild=prior;
    const bool valid=currentFit!=0 && currentFit==key.generation;
    const bool safe=valid && (hit || pureBuild(a));
    if (verify) {
        const bool rng=before!=get<uint32_t>(image,sdk::glob::CRandom_counter);
        builds.Add(group+Lookups);
        if (!safe) builds.Add(group+Bypass);
        if (hit) builds.Add(group+Tested);
        if (hit && actual!=expected) builds.Add(group+Changed);
        if (safe && rng) builds.Add(group+RandomChanged);
        if ((hit && expected!=actual) || (safe && rng)) {
            ::perf::state::Note(::perf::state::Id::Available, ::perf::state::Level::Locked, "verification");
            if(!buildFailed.exchange(true))
                Log("design_available: verification failed (%p country=%p owner=%u expected=%d actual=%d rng=%d); disabled",
                    (void*)a,(void*)b,owner,int(expected),int(actual),int(rng));
            buildMode.store(0);
            return actual;
        }
    }
    if (!hit && safe) line->store(key,actual);
    return actual;
}
static __declspec(noinline) bool availableForAi(U a,U b,uint32_t owner) {
    const auto raw=reinterpret_cast<BuildFn>(trampoline[Available]);
    const int mode=buildMode.load(std::memory_order_relaxed);
    if (!mode || !a || !b || b!=country || owner>2 ||
        get<uint8_t>(image,sdk::glob::AutoWeight_profiler)) return raw(a,b,owner);
    if (get<int>(a,sdk::rt::AutoBuild_countryConditions) && !simpleTechnology(a))
        return raw(a,b,owner);
    return fitBuild(a,b,owner,mode);
}

// No profiler, setting, key access or statistics on the ordinary default-design path.
// Non-AI and stale tokens cannot match. Never grant a lease at the Create entry.
bool availableDetour(U a,U b,uint32_t owner) {
    if (armedFit!=currentFit) return reinterpret_cast<BuildFn>(trampoline[Available])(a,b,owner);
    return availableForAi(a,b,owner);
}
bool profiledAvailable(U a,U b,uint32_t owner) {
    if (!detail.load(std::memory_order_relaxed)) return availableDetour(a,b,owner);
    const auto raw=reinterpret_cast<BuildFn>(trampoline[Available]);
    return uint8_t(invoke<Available>(a,b,owner,0,U(_ReturnAddress()),[&]{return U(raw(a,b,owner));}))!=0;
}
