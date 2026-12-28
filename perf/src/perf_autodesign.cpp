#include "perf_state.hpp"
#include "perf_autodesign.hpp"
#include "perf_default_fitting.hpp"
#include "perf_defaults_pool.hpp"
#include "perf_defaults_role.hpp"
#include "perf_defaults_fields.hpp"
#include "perf_defaults_token.hpp"
#include "perf_phase.hpp"
#include "perf_tweaks.hpp"
#include "perf_hooks.hpp"
#include "perf_ai.hpp"
#include "perf_available.hpp"
#include "perf_count.hpp"
#include "perf_weight.hpp"
#include "stellaris_sdk.hpp"
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace perf::autodesign {
namespace {
using U = uintptr_t;
using Count = std::atomic<uint64_t>;
enum Part { Create, Defaults, Add, Commit, Sections, Populate, MainSlots, AltSlots, Candidates, Weight, Filter, Available, Potential, Possible, And, Tech, Name, Valid, Random, Total };
constexpr const char* labels[] = { "Create", "Defaults", "Add", "Commit", "Sections", "Populate", "MainSlots", "AltSlots", "Candidates", "Weight", "Filter", "Available", "Potential", "Possible", "And", "Tech", "Name", "Valid", "Random" };
struct Guard { U addr; size_t length; uint32_t checksum; };
constexpr Guard guards[]={
    {sdk::fn::Auto_Create,sdk::rt::Auto_Create_bytes,sdk::rt::Auto_Create_fingerprint},
    {sdk::fn::Auto_Defaults,sdk::rt::Auto_Defaults_bytes,sdk::rt::Auto_Defaults_fingerprint},
    {sdk::fn::Auto_Add,sdk::rt::Auto_Add_bytes,sdk::rt::Auto_Add_fingerprint},
    {sdk::fn::Auto_Commit,sdk::rt::Auto_Commit_bytes,sdk::rt::Auto_Commit_fingerprint},
    {sdk::fn::Auto_Sections,sdk::rt::Auto_Sections_bytes,sdk::rt::Auto_Sections_fingerprint},
    {sdk::fn::Auto_Populate,sdk::rt::Auto_Populate_bytes,sdk::rt::Auto_Populate_fingerprint},
    {sdk::fn::Auto_MainSlots,sdk::rt::Auto_MainSlots_bytes,sdk::rt::Auto_MainSlots_fingerprint},
    {sdk::fn::Auto_AltSlots,sdk::rt::Auto_AltSlots_bytes,sdk::rt::Auto_AltSlots_fingerprint},
    {sdk::fn::Auto_Candidates,sdk::rt::Auto_Candidates_bytes,sdk::rt::Auto_Candidates_fingerprint},
    {sdk::fn::Auto_Weight,sdk::rt::Auto_Weight_bytes,sdk::rt::Auto_Weight_fingerprint},
    {sdk::fn::Auto_Filter,sdk::rt::Auto_Filter_bytes,sdk::rt::Auto_Filter_fingerprint},
    {sdk::fn::Auto_Available,sdk::rt::Auto_Available_bytes,sdk::rt::Auto_Available_fingerprint},
    {sdk::fn::Auto_Potential,sdk::rt::Auto_Potential_bytes,sdk::rt::Auto_Potential_fingerprint},
    {sdk::fn::Auto_Possible,sdk::rt::Auto_Possible_bytes,sdk::rt::Auto_Possible_fingerprint},
    {sdk::fn::Auto_And,sdk::rt::Auto_And_bytes,sdk::rt::Auto_And_fingerprint},
    {sdk::fn::Auto_Tech,sdk::rt::Auto_Tech_bytes,sdk::rt::Auto_Tech_fingerprint},
    {sdk::fn::Auto_Name,sdk::rt::Auto_Name_bytes,sdk::rt::Auto_Name_fingerprint},
    {sdk::fn::Auto_Valid,sdk::rt::Auto_Valid_bytes,sdk::rt::Auto_Valid_fingerprint},
    {sdk::fn::Auto_Random,sdk::rt::Auto_Random_bytes,sdk::rt::Auto_Random_fingerprint},
};
static_assert(sizeof(guards)/sizeof(Guard)==Total);
U image{};
U trampoline[Total]{};
std::atomic<int> setting{},detail{};
bool installed, timers;
struct Counters {
    uint64_t calls[Total], cycles[Total], child[Total];
    uint64_t design_self[Total];
    uint64_t pure, reused, constant, checked, mismatch, draws, visits, repeated, invalid;
};
struct Published {
    Count calls[Total]{},cycles[Total]{},child[Total]{};
    Count design_self[Total]{};
    Count pure{}, reused{}, constant{}, checked{}, mismatch{}, draws{}, visits{}, repeated{}, invalid{};
} global;
thread_local Counters local{};
thread_local unsigned depth, creating;
thread_local U country;
thread_local uint64_t serial;
// The AI may recycle a design, or change its role and populate it again,
// before the country update ends. The normal Populate inside Create belongs
// to that first fit. A recursive fit poisons the outer lease as well.
thread_local uint64_t nextFit, currentFit;
thread_local bool checkingBuild{};
thread_local unsigned fitDepth;
thread_local bool fromCreate;
template<Part P>
struct Fit {
    Fit() {
        if constexpr (P==Create || P==Populate) {
            if (fitDepth==0) {
                fromCreate=P==Create;
                constexpr uint64_t tag=uint64_t{1}<<63;
                currentFit=nextFit<tag-1 ? tag | ++nextFit : 0; // never recycle a token
            } else if (P==Create || !fromCreate || fitDepth!=1) {
                currentFit=0;
            }
            ++fitDepth;
        }
    }
    ~Fit() {
        if constexpr (P==Create || P==Populate) {
            if (--fitDepth==0) currentFit=0;
        }
    }
};
thread_local uint64_t* children;

void flush() {
    for(int i=0;i<Total;++i) if (local.calls[i]) {
        global.calls[i].fetch_add(local.calls[i],std::memory_order_relaxed);
        global.cycles[i].fetch_add(local.cycles[i],std::memory_order_relaxed);
        global.child[i].fetch_add(local.child[i],std::memory_order_relaxed);
        global.design_self[i].fetch_add(local.design_self[i],std::memory_order_relaxed);
    }
#define ADD(x) global.x.fetch_add(local.x,std::memory_order_relaxed)
    ADD(pure); ADD(reused); ADD(constant); ADD(checked); ADD(mismatch);
    ADD(draws); ADD(visits); ADD(repeated); ADD(invalid);
#undef ADD
    local={};
}
template<class T> __forceinline T get(U p,ptrdiff_t offset=0) {
    T x;
    memcpy(&x,reinterpret_cast<const void*>(p+offset),sizeof x);
    return x;
}
// The engine walks one component list per slot. The only direct Weight call
// inside the fingerprinted Candidates body uses the same R8 scope throughout
// the loop. Never infer scope identity from the address of that stack object.
constexpr unsigned kBuckets=availability::buckets;
struct ComponentLine { U component; uint64_t epoch, value; };
struct ComponentBucket { ComponentLine way[2]; };
static_assert(sizeof(ComponentBucket)==48);
struct Candidate {
    U scope, stage;
    int mode;
    bool ready;
};
struct ComponentTable {
    ComponentBucket* buckets;
    uint64_t fit, epoch;
    ScopeKey key;
    Candidate* active;
};
thread_local ComponentTable memo{};
U weightReturn;

// Research upgrades: only the two checked calls in UpgradeShipComponents and
// their direct weapon-slot scans. All offsets, masks and edges come from the SDK.
constexpr U kUpgrade=sdk::fn::Research_Upgrade, kNation=sdk::fn::Research_Nation;
constexpr U kUpgradeBytes=sdk::rt::Research_Upgrade_bytes, kUpgradeHash=sdk::rt::Research_Upgrade_fingerprint;
constexpr U kNationBytes=sdk::rt::Research_Nation_bytes, kNationHash=sdk::rt::Research_Nation_fingerprint;
constexpr U callBytes=sdk::rt::Research_call_size;
constexpr U checkRet=sdk::site::Research_Dry+callBytes, applyRet=sdk::site::Research_Apply+callBytes;
constexpr U scanRet=sdk::site::Research_Scan+callBytes;
bool validUpgrade() {
    auto body=[](U start,U n,U expected){
        uint32_t f=2166136261;
        for (U i=0;i<n;++i) f=(f^get<uint8_t>(image+start,i))*16777619u;
        return f==expected;
    };
    auto edge=[](U ret,U target){
        return callBytes==1+sizeof(int32_t) && get<uint8_t>(image+ret-callBytes)==0xe8 &&
               ret+get<int32_t>(image+ret-sizeof(int32_t))==target;
    };
    return body(kUpgrade,kUpgradeBytes,kUpgradeHash) && body(kNation,kNationBytes,kNationHash) &&
           edge(checkRet,kUpgrade) && edge(applyRet,kUpgrade) && edge(scanRet,sdk::fn::Auto_Candidates);
}
constexpr U kSections=sdk::rt::Research_sections, kSectionCount=sdk::rt::Research_section_count;
constexpr U kComponentCount=sdk::rt::Research_component_count;
constexpr U kResearchSelf=sdk::rt::Research_self, kResearchFrom=sdk::rt::Research_from;
// The section arrays are append-only in the final (empty slot) loop of
// UpgradeComponents. The earlier in-place substitutions have already run.
// Count all sections: the OTHER slot selector can also append, even when
// the current section did not change. This is a monotone count, not a hash.
struct ResearchPass {
    U stage, sections, total;
    unsigned count;
    bool dry, busy;
};
thread_local ResearchPass* research;
bool sameStage(U section,U stage) {
    auto& p=*research;
    if (stage!=p.stage || !section || memo.active || p.busy) return false;
    if (p.dry) return true;
    const U sections=get<U>(stage,kSections);
    const unsigned count=get<unsigned>(stage,kSectionCount);
    if (!sections || !count || count>INT32_MAX) return false;
    if (p.sections && (p.sections!=sections || p.count!=count)) return false;
    U used=0;
    bool found=false;
    for (unsigned i=0;i<count;++i) {
        U row=get<U>(sections,sizeof(U)*i);
        if (!row) return false;
        found|=row==section;
        unsigned n=get<unsigned>(row,kComponentCount);
        if (n>INT32_MAX) return false;
        used+=n;
    }
    if (!found || used<p.total) return false;
    if (used!=p.total) memo.fit=0; // prepare() will advance the two-way table's epoch
    p.sections=sections;
    p.count=count;
    p.total=used;
    return true;
}
using UpgradeFn=uint8_t(*)(U,U,uint8_t,U);
UpgradeFn origUpgrade;
uint8_t runUpgrade(U owner,U stage,uint8_t dry,U extra,U caller) {
    if (research) {
        currentFit=0; // recursive entry poisons the rest of this pass too
        return origUpgrade(owner,stage,dry,extra);
    }
    if (caller!=checkRet && caller!=applyRet)
        return origUpgrade(owner,stage,dry,extra); // e.g. normal Populate
    if (fitDepth || memo.active) {
        currentFit=0;
        return origUpgrade(owner,stage,dry,extra);
    }
    if (!installed || !weightReturn || !owner || !stage || extra ||
        dry!=(caller==checkRet) || !weight::DesignMode() || depth || ai::InCountryUpdate())
        return origUpgrade(owner,stage,dry,extra);

    // Reuse the existing TLS token issuer, never an application-wide design ID.
    // Do not enter the And, constant-weight, or general GetRawFactor fast paths.
    const Fit<Populate> token;
    struct Scope {
        U prior;
        ResearchPass pass;
        Scope(U a,U s,bool test):prior(country),pass{s,0,0,0,test,false} {
            country=a; research=&pass;
        }
        ~Scope() {country=prior;research=nullptr;}
    } scope(owner,stage,dry!=0);
    return origUpgrade(owner,stage,dry,extra);
}
uint8_t inspectUpgrade(U owner,U stage,uint8_t dry,U extra) {
    return runUpgrade(owner,stage,dry,extra,U(_ReturnAddress())-image);
}

struct ComponentTag {};
enum ComponentCounter { Probes, Checked, ValueDiff, RngDiff, ScopeDiff, ReturnDiff, Stride };
ThreadCounts<ComponentTag,5*Stride> componentCounts;
U findWeightReturn(const uint8_t* start,size_t length,U target) {
    U found=0;
    for(size_t i=0;i+5<=length;++i) {
        if(start[i]!=0xe8) continue;
        const U next=U(start+i+5);
        if(next+get<int32_t>(U(start+i+1))!=target) continue;
        if(found) return 0;
        found=next;
    }
    return found;
}
bool prepare(Candidate& slot) {
    ScopeKey key;
    if (!BuildScopeKey((void*)slot.scope,&key) || !country ||
        key.id[0]!=get<uint32_t>(country,sdk::rt::CCountry_id) || key.local[1]!=slot.stage ||
        key.local[0] || key.local[2] || key.local[3]) return false;
    if (research && (key.type[0]!=kResearchSelf || key.type[1]!=kResearchFrom ||
                     key.id[1] || key.type[2] || key.type[3] || key.id[2] || key.id[3])) return false;
    if (!memo.buckets) {
        memo.buckets=static_cast<ComponentBucket*>(RegisterTable(sizeof(ComponentBucket)*kBuckets));
        if (!memo.buckets) return false;
    }
    if (memo.fit!=currentFit || memcmp(&memo.key,&key,sizeof key)) {
        if (memo.epoch==UINT64_MAX) return false;
        ++memo.epoch;
        memo.fit=currentFit;
        memo.key=key;
    }
    slot.ready=true;
    return true;
}
template<class Call>
__forceinline U componentWeight(U a,U b,U c,Call native) {
    Candidate& slot=*memo.active;
    // A nested call may have poisoned this fit after the slot was opened.
    // Epoch zero is also the empty-table value. Never probe or fill on zero.
    if (!currentFit || slot.scope!=c || (!slot.ready && !prepare(slot)) ||
        !memo.epoch || memo.fit!=currentFit) {
        memo.fit=0;
        slot.mode=0;
        return native();
    }
    const auto epoch=memo.epoch;
    auto& bucket=memo.buckets[availability::index(a)];
    auto* pick=&bucket.way[0];
    if (pick->component!=a || pick->epoch!=epoch) {
        auto& other=bucket.way[1];
        if ((other.epoch==epoch && other.component==a) ||
            (pick->epoch==epoch && other.epoch!=epoch)) pick=&other;
    }
    const bool hit=pick->component==a && pick->epoch==epoch;
    const uint64_t expected=pick->value;
    if (hit && slot.mode==1) {
        memcpy((void*)b,&expected,sizeof expected);
        return b;
    }

    // Verify never substitutes the predicted result. The lower factor hook
    // must also run its original, even if a settings reload races this slot.
    const bool verify=slot.mode==2;
    int base=0;
    uint32_t before=0;
    if (verify) {
        base=(research?4:(ai::InCountryUpdate()?0:2)+!fromCreate)*Stride;
        componentCounts.Add(base+Probes);
        ScopeKey live;
        if (!BuildScopeKey((void*)c,&live) || memcmp(&memo.key,&live,sizeof live)) {
            componentCounts.Add(base+ScopeDiff);
            currentFit=0;
            return native();
        }
        before=get<uint32_t>(image,sdk::glob::CRandom_counter);
    }
    const U result=native();
    if (verify) {
        const uint32_t after=get<uint32_t>(image,sdk::glob::CRandom_counter);
        if (result!=b) componentCounts.Add(base+ReturnDiff);
        if (hit) {
            componentCounts.Add(base+Checked);
            if (result!=b || get<uint64_t>(b)!=expected) componentCounts.Add(base+ValueDiff);
            if (before!=after) componentCounts.Add(base+RngDiff);
        }
    }
    if (result!=b) currentFit=0;
    if (!hit && currentFit && epoch && memo.fit==currentFit && epoch==memo.epoch)
        *pick={a,epoch,get<uint64_t>(b)};
    return result;
}

// A per-design memo of the decoded, immutable prerequisites. No cached
// country answer: even a same-address technology level change is observed.
constexpr unsigned slots=2048;
struct Program {
    uint64_t serial;
    U root,children;
    int n;
    struct Test { int tech, level; } tests[4];
};
thread_local Program programs[slots]{};
struct Seen { U component; uint64_t serial; };
thread_local Seen seen[slots]{};
static unsigned hash(U p) {
    return unsigned(((p>>4)*uint32_t(2654435761u))>>21)&(slots-1);
}
int fastTech(U root,U owner) {
    const int n=get<int>(root,sdk::rt::AutoAnd_n);
    if (n<=0 || n>4) return -1;
    const U data=get<U>(root,sdk::rt::AutoAnd_data);
    if (!data) return -1;
    auto& memo=programs[hash(root)];
    if (memo.serial!=serial || memo.root!=root || memo.children!=data || memo.n!=n) {
        memo.root=0;
        for (int j=0;j<n;++j) {
            const U node=get<U>(data,j*sizeof(U));
            if (!node || get<U>(get<U>(node),sdk::vt::AutoPrereq_check*sizeof(U))!=image+sdk::fn::Auto_Tech) return -1;
            const U tech=get<U>(node,sdk::rt::AutoTech_tech);
            if (!tech) return -1;
            memo.tests[j]={get<int>(tech,sdk::rt::AutoTech_id),get<int>(node,sdk::rt::AutoTech_level)};
        }
        memo.serial=serial; memo.root=root; memo.children=data; memo.n=n;
    } else ++local.reused;
    ++local.pure;
    const int count=get<int>(owner,sdk::rt::AutoLevel_count);
    const U index=get<U>(owner,sdk::rt::AutoLevel_index);
    const U table=get<U>(owner,sdk::rt::AutoLevel_table);
    for (int j=0;j<n;++j) {
        auto test=memo.tests[j];
        if (test.tech<0 || test.tech>=count) return 0;
        if (!index) return -1;
        const int at=get<int>(index,ptrdiff_t(test.tech)*sizeof(int));
        if (at<0) return 0;
        if (!table) return -1;
        if (get<int>(table,ptrdiff_t(at)*sdk::rt::AutoLevel_stride+sdk::rt::AutoLevel_value)<test.level) return 0;
    }
    return 1;
}
void check(bool same,uint32_t before,Part p,U what) {
    ++local.checked;
    if (!same || before!=get<uint32_t>(image,sdk::glob::CRandom_counter)) {
        ++local.mismatch;
        if (local.mismatch<=4) Log("design_static divergence: %s component=%p country=%p",labels[p],(void*)what,(void*)country);
    }
}
template<Part P,typename Call>
__forceinline U invoke(U a,U b,U c,U d,U caller,Call native) {
    const bool outer=(P==Create || P==Populate) && !fitDepth;
    const Fit<P> fit;
    const bool root=outer || (timers && (P==Add || P==Defaults));
    if (!root && !depth) {
        if constexpr (P==Weight) {
            if (research && currentFit && memo.active) {
                if (research->busy || caller!=weightReturn || !a || !b || !memo.active->mode ||
                    get<uint8_t>(image,sdk::glob::AutoWeight_profiler)) {
                    currentFit=0;
                    return native();
                }
                // Only the direct candidate weight. No second evaluation of
                // missed weights; a draw invalidates the rest of this pass.
                return componentWeight(a,b,c,[&] {
                    research->busy=true;
                    const auto rng=get<uint32_t>(image,sdk::glob::CRandom_counter);
                    const U result=native();
                    if (rng!=get<uint32_t>(image,sdk::glob::CRandom_counter)) currentFit=0;
                    research->busy=false;
                    return result;
                });
            }
        }
        return native();
    }
    const bool profile=timers && detail.load(std::memory_order_relaxed)!=0;
    const int mode=setting.load(std::memory_order_relaxed);
    if (!root && !profile && (!currentFit || (P!=And && P!=Weight) ||
        (!mode && !(P==Weight && memo.active)))) return native();
    if (root) ++depth;
    U prior=country;
    if (outer) {
        // Both are CCountry members. Populate takes the design in RDX, not a scope.
        ++creating; ++serial; country=a;
    }
    uint64_t* parent=children;
    uint64_t nested=0;
    const auto start=profile ? __rdtsc():0;
    if (profile) children=&nested;
    U answer;
    if constexpr (P==And) {
        // Exactly the ordinary, tooltip-free call site. Logical nodes,
        // scripted prerequisites, foreign countries and nested designs fall back.
        int fast=(mode && !checkingBuild && currentFit && b==country && !c && !uint32_t(d) &&
                  caller==image+sdk::site::Auto_CheckTech+5) ? fastTech(a,b) : -1;
        if (fast<0 || mode==0) answer=native();
        else if (mode==1) answer=U(fast);
        else {
            const uint32_t before=get<uint32_t>(image,sdk::glob::CRandom_counter);
            answer=native();
            check((uint8_t)answer==fast,before,P,a);
        }
    } else if constexpr (P==Weight) {
        if (profile && currentFit) {
            auto& entry=seen[hash(a)]; ++local.visits;
            if (entry.serial==serial && entry.component==a) ++local.repeated;
            entry={a,serial};
        }
        // Empty modifier list = exact constant. Do not skip the script profiler.
        const U weight=a+sdk::rt::AutoWeight_factor;
        if (!currentFit || get<uint8_t>(image,sdk::glob::AutoWeight_profiler)) answer=native();
        else if (mode && !get<int>(weight,sdk::rt::AutoWeight_n)) {
            ++local.constant;
            const auto value=get<int64_t>(weight,sdk::rt::AutoWeight_base);
            if (mode==1) { memcpy((void*)b,&value,sizeof value); answer=b; }
            else {
                const uint32_t before=get<uint32_t>(image,sdk::glob::CRandom_counter);
                answer=native();
                check(answer==b && get<int64_t>(b)==value,before,P,a);
            }
        } else if (caller==weightReturn && memo.active && memo.active->mode && b &&
                   (mode || get<int>(weight,sdk::rt::AutoWeight_n))) {
            answer=componentWeight(a,b,c,native);
        } else answer=native();
    } else {
        answer=native();
        if constexpr (P==Random) ++local.draws;
        if constexpr (P==Create) if (!answer) ++local.invalid;
    }
    if (profile) {
        const auto dt=__rdtsc()-start;
        children=parent;
        if (parent) *parent+=dt;
        if (creating) local.design_self[P] += dt>nested ? dt-nested : 0;
        ++local.calls[P];local.cycles[P]+=dt;local.child[P]+=nested;
    } else if (outer) ++local.calls[P];
    if (outer) {
        --creating; country=prior; ++serial;
    }
    if (root && !--depth) flush();
    return answer;
}
#include "perf_available_impl.hpp"
#include "perf_defaults.hpp"
// Standard Win64 integer arguments, including stack arguments of the slot pass.
template<Part P>
U detour(U a,U b,U c,U d,U e,U f,U g,U h,U i,U j) {
    using Fn=U(*)(U,U,U,U,U,U,U,U,U,U);
    const U ret=U(_ReturnAddress());
    auto fn=[&]{return invoke<P>(a,b,c,d,ret,[&]{return reinterpret_cast<Fn>(trampoline[P])(a,b,c,d,e,f,g,h,i,j);});};
    using namespace defaults;
    if constexpr (P==Defaults) return group(a,ret,fn);
    if constexpr (P==Add) if (caller(ret,sdk::site::AutoDefault_Add)) return request(a,b,d,f,fn);
    if constexpr (P==Create) if (demand && caller(ret,sdk::site::AutoDefault_Create)) return create(a,b,d,e,f,g,fn);
    if constexpr (P==Commit) if (caller(ret,sdk::site::AutoDefault_Commit)) preCommit();
    const U answer=fn();
    if constexpr (P==Weight) if (record) score(a,b,answer);
    return answer;
}
// Match the ten integer arguments of the slot pass (scope in R8, stage
// in R9, country first on stack). The window-free path never touches memo.
using CandidateFn=U(*)(U,U,U,U,U,U,U,U,U,U);
__declspec(noinline) U fitCandidates(U a,U b,U c,U d,U e,U f,U g,U h,U i,U j) {
    auto native=[&]{return reinterpret_cast<CandidateFn>(trampoline[Candidates])(a,b,c,d,e,f,g,h,i,j);};
    if (!currentFit || memo.active) {
        currentFit=0;
        armedFit=noBuildFit;
        return native();
    }
    // Tiny fittings often never enumerate weapons. Open the cache lazily
    // at the existing Candidates boundary, not at each design constructor.
    if (!research && ai::InCountryUpdate() && e==country && c && d && buildMode.load(std::memory_order_relaxed))
        armedFit=currentFit;  // guarded above; a zero token can never be armed
    const int batch=weight::DesignMode();
    if (!installed || !weightReturn || !batch || !c || !d || e!=country) {
        memo.fit=0;
        return timers ? invoke<Candidates>(a,b,c,d,U(_ReturnAddress()),native) : native();
    }
    Candidate slot{c,d,batch,false};
    struct Window {
        Window(Candidate& slot) {
            memo.active=&slot;
            weight::checkingComponents=slot.mode==2;
        }
        ~Window() {memo.active=nullptr;weight::checkingComponents=false;}
    } window(slot);
    return timers ? invoke<Candidates>(a,b,c,d,U(_ReturnAddress()),native) : native();
}
#include "perf_market_rule.hpp"
// There is only one physical Candidates entry. Validate the research
// lease first, then wrap the *unopened* component window with the market
// rule. The public FitGeneration() deliberately hides research from other
// caches; the market rule uses this one private token for this one scan.
static_assert(scanRet == market_rule::upgrade);
static __forceinline U routeCandidates(U caller,U a,U b,U c,U d,U e,U f,U g,U h,U i,U j) {
    if (research && currentFit && (caller!=scanRet || e!=country || !sameStage(b,d)))
        currentFit=0;
    const auto next=[&]() -> U {
        if (!currentFit) {
            if (fitDepth) {
                armedFit=noBuildFit;
                if (buildMode.load(std::memory_order_relaxed)==2) builds.Add(ZeroFitCandidates);
            }
            return reinterpret_cast<CandidateFn>(trampoline[Candidates])(a,b,c,d,e,f,g,h,i,j);
        }
        return fitCandidates(a,b,c,d,e,f,g,h,i,j);
    };
    if (!market_rule::ready) return next();
    return market_rule::Run(caller,c,d,e,next);
}
U candidatesDetour(U a,U b,U c,U d,U e,U f,U g,U h,U i,U j) {
    const U caller=U(_ReturnAddress())-image;
    return routeCandidates(caller,a,b,c,d,e,f,g,h,i,j);
}
// CCountry::AddSectionComponentsToShipDesign(CShipDesign&, int).
// No hidden result or stack arguments. Preserve R8D even on builds that ignore it.
void populateDetour(U owner, U design, int seed) {
    using Fn=void(*)(U,U,int);
    const U ret=U(_ReturnAddress());
    invoke<Populate>(owner,design,U(seed),0,ret,[&]{
        reinterpret_cast<Fn>(trampoline[Populate])(owner,design,seed);
        return U{};
    });
    if (defaults::demand && defaults::caller(ret,sdk::site::AutoDefault_Populate))
        defaults::postPopulate(design);
}
} // namespace

void Install(uintptr_t base) {
    struct Audit {
        bool candidates{};
        ~Audit() {
            state::Check(state::Id::Design, installed);
            state::Check(state::Id::Batch, weightReturn && trampoline[Candidates], "component_hook", state::Level::Partial);
            state::Check(state::Id::Available, buildReady, "build_hook");
            if (buildReady) state::Check(state::Id::Available,candidates,"candidate_hook");
            state::Check(state::Id::DesignTimers,timers,"enable_before_launch");
            state::Check(state::Id::Defaults, defaults::ready, "profile_or_task_layout");
            if (defaults::ready) state::Check(state::Id::Defaults,weightReturn!=0,"candidate_weight");
            state::Check(state::Id::Market, market_rule::ready, "not_prepared_or_hook");
        }
    } audit;
    image=base;
    timers=detail.load()!=0;
    void* targets[]={(void*)detour<Create>,(void*)detour<Defaults>,(void*)detour<Add>,(void*)detour<Commit>,(void*)detour<Sections>,(void*)populateDetour,(void*)detour<MainSlots>,(void*)detour<AltSlots>,(void*)candidatesDetour,(void*)detour<Weight>,(void*)detour<Filter>,(timers ? (void*)profiledAvailable : (void*)availableDetour),(void*)detour<Potential>,(void*)detour<Possible>,(void*)detour<And>,(void*)detour<Tech>,(void*)detour<Name>,(void*)detour<Valid>,(void*)detour<Random>};
    if (!timers) targets[Random]=(void*)defaults::draw;
    for (unsigned n=0;n<Total;++n) {
        const auto& g=guards[n];
        const auto* p=(const uint8_t*)(base+g.addr);
        uint32_t value=2166136261;
        for (size_t k=0;k<g.length;++k) value=(value^p[k])*16777619u;
        if (value!=g.checksum) {Log("design_static unavailable: %s body differs",labels[n]);return;}
    }
    const auto* site=(const uint8_t*)(base+sdk::site::Auto_CheckTech);
    if (*site!=0xe8 || site+5+get<int>((U)site,1)!=(const uint8_t*)(base+sdk::fn::Auto_And)) {
        Log("design_static unavailable: eligibility site changed");return;
    }
    // Both complete bodies have passed the SDK fingerprints above. Require
    // one direct edge, not an arbitrary caller reusing the scope pointer.
    weightReturn=findWeightReturn(reinterpret_cast<const uint8_t*>(base+sdk::fn::Auto_Candidates),
                                  sdk::rt::Auto_Candidates_bytes,base+sdk::fn::Auto_Weight);
    if (!weightReturn) Log("design_batch: no unique candidate weight call; component table disabled");
    for (unsigned n=0;n<Total;++n) {
        if (n==Available) {
            auto p=(void*)(base+guards[n].addr);
            simpleCountryTech=checkPredicateTables();
            if (!simpleCountryTech) {
                state::Note(state::Id::Available, state::Level::Partial, "country_predicate_layout");
                Log("design_available: not caching country predicates (layout)");
            }
            const bool want=timers || buildMode.load()!=0;
            if (MH_CreateHook(p,targets[n],(void**)&trampoline[n])!=MH_OK ||
                (want && EnableHook(p)!=MH_OK)) {
                Log("design_available: cannot install build check, disabled");
                buildFailed=true;buildMode=0;
            } else {
                buildReady=true;buildActive=want;
            }
            continue;
        }
        if (n==Candidates && !weightReturn && !timers) continue;
        if (n==Tech || (!timers && n!=Create && n!=Populate && n!=Candidates && n!=Weight && n!=And)) continue;
        auto p=(void*)(base+guards[n].addr);
        if (MH_CreateHook(p,targets[n],(void**)&trampoline[n])!=MH_OK ||
            EnableHook(p)!=MH_OK) {
            if (n==Candidates) {
                weightReturn=0;
                Log("design_batch: candidate hook failed; component table disabled");
                continue;
            }
            Log("design_static hook failed: %s",labels[n]);setting=0;return;
        }
        if (n==Candidates) audit.candidates=true;
    }
    if (weightReturn && validUpgrade()) {
        void* p=(void*)(image+kUpgrade);
        if (MH_CreateHook(p,(void*)inspectUpgrade,(void**)&origUpgrade)==MH_OK && EnableHook(p)==MH_OK) {
            Log("design_batch: research upgrade window installed");
        } else {
            ::perf::state::Note(::perf::state::Id::Batch, ::perf::state::Level::Partial, "upgrade_hook");
            Log("design_batch: research upgrade hook unavailable");
        }
    } else {
        ::perf::state::Note(::perf::state::Id::Batch, ::perf::state::Level::Partial, "upgrade_signature");
        Log("design_batch: research upgrade fingerprint unavailable");
    }
    // Create optional trampolines without turning them on. A failure must
    // not affect the existing fitting, research or market optimizations.
    if (!timers && default_role::validate(image,false) && default_tasks::ready(image)) {
        defaults::ready=true;
        for (auto p:defaults::additional) {
            if (MH_CreateHook((void*)(base+guards[p].addr),targets[p],(void**)&trampoline[p])!=MH_OK) {
                defaults::ready=false; break;
            }
        }
    }
    if (!defaults::ready) Log("design_defaults_parallel unavailable: profile, layout or task entry");
    installed=true;
    Log("design_static validated (timers=%d)",int(timers));
    // Do not register a second Candidates hook. Keep the normal fitting optimization if the rule check fails.
    if (market_rule::request.load(std::memory_order_relaxed) && installed && weightReturn && trampoline[Candidates])
        market_rule::ready=market_rule::Install(base);
}
// Preserve the trampoline while the game runs. Attach/detach only on the
// main tick boundary, outside worker loops. No hooks added for mode 0.
bool NeedsAiContext() { return buildMode.load(std::memory_order_relaxed)!=0; }
void SyncAvailableAtTick() {
    if (!buildReady || !installed) return;
    const bool want=timers || buildMode.load(std::memory_order_relaxed)!=0;
    if (want==buildActive) return;
    auto target=(void*)(image+sdk::fn::Auto_Available);
    if ((want?MH_QueueEnableHook(target):MH_QueueDisableHook(target))==MH_OK &&
        MH_ApplyQueued()==MH_OK) buildActive=want;
    else {
        buildMode=0;buildFailed=true;buildReady=false;
        ::perf::state::Note(::perf::state::Id::Available, ::perf::state::Level::Locked, "transition");
        Log("design_available: activation failed; original path retained");
    }
}
void SyncDefaultsAtTick() {
    defaults::sync();
    if (default_fitting::failed.load(std::memory_order_relaxed) && !state::Read(state::Id::Defaults).reason)
        state::Note(state::Id::Defaults, state::Level::Locked, "failed_see_batch_log");
}
void SetDefaults(int mode) {
    const auto n=mode>=1 && mode<=3?unsigned(mode):0u;
    if (default_fitting::requested.exchange(n)!=n) Log("design_defaults_parallel=%u",n);
}
void Apply(int optimize,int profile,int /*batch*/,int available) {
    const auto requested=(!image || installed) && !buildFailed && available>=0 && available<=2 ? available:0;
    if (buildMode.exchange(requested)!=requested) Log("design_available=%d",requested);
    setting=(!image || installed) && optimize>=0 && optimize<=2 ? optimize:0;
    detail=profile!=0;
}
void SetMarket(int mode) {
    market_rule::SetMode(mode);
    if (image && market_rule::request.load() && !market_rule::ready)
        Log("market_rule_once unavailable: enable before launch; check candidate and rule signatures");
}
bool InCreate() { return currentFit && fromCreate; }
bool Fitting() { return fitDepth!=0; }
// Fitting() stays true so the lower factor detour bypasses both its tables.
uint64_t FitGeneration() { return installed && !research ? currentFit : 0; }
std::string Stats(double ms_per_cycle) {
    char text[512];
    snprintf(text,sizeof text,"design_static=%d(create=%llu tech=%llu reuse=%llu constant=%llu checked=%llu mismatch=%llu)",
        setting.load(),global.calls[Create].load(),global.pure.load(),global.reused.load(),global.constant.load(),
        global.checked.load(),global.mismatch.load());
    const auto self_ms=[&](Part p){return global.design_self[p].load()*ms_per_cycle;};
    const double led=self_ms(Weight)+self_ms(Possible)+self_ms(Potential)+self_ms(Candidates)+self_ms(And)+self_ms(Filter)+self_ms(Available)+self_ms(Create);
    const int n=snprintf(text+strlen(text),sizeof text-strlen(text)," design_self_ms(weight=%.3f possible=%.3f potential=%.3f candidates=%.3f and=%.3f filter=%.3f available=%.3f create=%.3f total=%.3f)",self_ms(Weight),self_ms(Possible),self_ms(Potential),self_ms(Candidates),self_ms(And),self_ms(Filter),self_ms(Available),self_ms(Create),led);
    (void)n;
    std::string result(text);
    result+=" design_available="+std::to_string(buildMode.load());
    if (buildMode.load()==2 || buildFailed.load()) {
        result+=" available_zero_fit_candidates="+std::to_string(builds.Sum(ZeroFitCandidates));
        const char* names[]={"ai_create","ai_refit","non_ai_create","non_ai_refit"};
        for (int i=0;i<4;++i) {
            const int k=i*BuildStride;
            snprintf(text,sizeof text," available_%s(calls=%llu bypass=%llu checked=%llu value_diff=%llu rng_diff=%llu)",
                names[i],builds.Sum(k+Lookups),builds.Sum(k+Bypass),builds.Sum(k+Tested),
                builds.Sum(k+Changed),builds.Sum(k+RandomChanged));
            result+=text;
        }
    }
    if (weight::DesignMode()==2) {
        const char* names[]={"ai_create","ai_refit","non_ai_create","non_ai_refit","research"};
        for (int i=0;i<5;++i) {
            const int k=i*Stride;
            snprintf(text,sizeof text," components_%s(probes=%llu checked=%llu value_diff=%llu rng_diff=%llu scope_diff=%llu return_diff=%llu)",
                     names[i],componentCounts.Sum(k+Probes),componentCounts.Sum(k+Checked),
                     componentCounts.Sum(k+ValueDiff),componentCounts.Sum(k+RngDiff),
                     componentCounts.Sum(k+ScopeDiff),componentCounts.Sum(k+ReturnDiff));
            result+=text;
        }
    }
    result+=defaults::stats();
    result+=market_rule::Stats();
    return result;
}
void Publish(double scale) {
    if (!installed || (!timers && setting.load()!=2)) return;
    auto path=LogDirectory()+L"\\design_stats.json";auto tmp=path+L".tmp";
    FILE* f=_wfopen(tmp.c_str(),L"w");
    if (!f) return;
    fprintf(f,"{\"mode\":%d,\"timers\":%d,\"pure\":%llu,\"reuse\":%llu,\"constant\":%llu,\"checked\":%llu,"
        "\"mismatch\":%llu,\"visits\":%llu,\"repeated\":%llu,\"draws\":%llu,\"invalid\":%llu,\"parts\":{",
        setting.load(),int(timers),global.pure.load(),global.reused.load(),global.constant.load(),global.checked.load(),
        global.mismatch.load(),global.visits.load(),global.repeated.load(),global.draws.load(),global.invalid.load());
    for (int n=0;n<Total;++n) {
        const auto t=global.cycles[n].load(),c=global.child[n].load();
        fprintf(f,"%s\"%s\":[%llu,%.6f,%.6f]",n?",":"",labels[n],global.calls[n].load(),t*scale,(t>c?t-c:0)*scale);
    }
    fputs("},\"design_self\":{",f);
    for (int n=0;n<Total;++n) fprintf(f,"%s\"%s\":%.6f",n?",":"",labels[n],global.design_self[n].load()*scale);
    fputs("}}\n",f);fclose(f);
    MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING);
}
} // namespace perf::autodesign
