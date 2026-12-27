#include "perf_autodesign.hpp"
#include "perf_tweaks.hpp"
#include "perf_hooks.hpp"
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
    uint64_t pure, reused, constant, checked, mismatch, draws, visits, repeated, invalid;
};
struct Published {
    Count calls[Total]{},cycles[Total]{},child[Total]{};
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
    const Fit<P> fit; // also covers the non-profiled early returns
    const bool root=P==Create || (timers && (P==Add || P==Defaults));
    if (!root && !depth) return native();
    const bool profile=timers && detail.load(std::memory_order_relaxed)!=0;
    const int mode=setting.load(std::memory_order_relaxed);
    if (!root && !profile && (!creating || !mode || (P!=And && P!=Weight))) return native();
    if constexpr (P==Create || P==Add || P==Defaults) ++depth;
    U prior=country;
    if constexpr (P==Create) { ++creating; ++serial; country=a; }
    uint64_t* parent=children;
    uint64_t nested=0;
    const auto start=profile ? __rdtsc():0;
    if (profile) children=&nested;
    U answer;
    if constexpr (P==And) {
        // Exactly the ordinary, tooltip-free call site. Logical nodes,
        // scripted prerequisites, foreign countries and nested designs fall back.
        int fast=(mode && creating==1 && b==country && !c && !uint32_t(d) &&
                  caller==image+sdk::site::Auto_CheckTech+5) ? fastTech(a,b) : -1;
        if (fast<0 || mode==0) answer=native();
        else if (mode==1) answer=U(fast);
        else {
            const uint32_t before=get<uint32_t>(image,sdk::glob::CRandom_counter);
            answer=native();
            check((uint8_t)answer==fast,before,P,a);
        }
    } else if constexpr (P==Weight) {
        if (profile && creating==1) {
            auto& entry=seen[hash(a)]; ++local.visits;
            if (entry.serial==serial && entry.component==a) ++local.repeated;
            entry={a,serial};
        }
        // Empty modifier list = exact constant. Do not skip the script profiler.
        const U weight=a+sdk::rt::AutoWeight_factor;
        if (mode && creating==1 && !get<uint8_t>(image,sdk::glob::AutoWeight_profiler) &&
            !get<int>(weight,sdk::rt::AutoWeight_n)) {
            ++local.constant;
            const auto value=get<int64_t>(weight,sdk::rt::AutoWeight_base);
            if (mode==1) { memcpy((void*)b,&value,sizeof value); answer=b; }
            else {
                const uint32_t before=get<uint32_t>(image,sdk::glob::CRandom_counter);
                answer=native();
                check(answer==b && get<int64_t>(b)==value,before,P,a);
            }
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
        ++local.calls[P];local.cycles[P]+=dt;local.child[P]+=nested;
    } else if constexpr (P==Create) ++local.calls[P];
    if constexpr (P==Create) { --creating;country=prior;++serial; }
    if constexpr (P==Create || P==Add || P==Defaults) if (!--depth) flush();
    return answer;
}
// Standard Win64 integer arguments, including stack arguments of the slot pass.
template<Part P>
U detour(U a,U b,U c,U d,U e,U f,U g,U h,U i,U j) {
    using Fn=U(*)(U,U,U,U,U,U,U,U,U,U);
    return invoke<P>(a,b,c,d,(U)_ReturnAddress(),[&]{return reinterpret_cast<Fn>(trampoline[P])(a,b,c,d,e,f,g,h,i,j);});
}
} // namespace

uint64_t FitGeneration() { return installed ? currentFit : 0; }

void Install(uintptr_t base) {
    image=base;
    timers=detail.load()!=0;
    void* targets[]={(void*)detour<Create>,(void*)detour<Defaults>,(void*)detour<Add>,(void*)detour<Commit>,(void*)detour<Sections>,(void*)detour<Populate>,(void*)detour<MainSlots>,(void*)detour<AltSlots>,(void*)detour<Candidates>,(void*)detour<Weight>,(void*)detour<Filter>,(void*)detour<Available>,(void*)detour<Potential>,(void*)detour<Possible>,(void*)detour<And>,(void*)detour<Tech>,(void*)detour<Name>,(void*)detour<Valid>,(void*)detour<Random>};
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
    for (unsigned n=0;n<Total;++n) {
        if (n==Tech || (!timers && n!=Create && n!=Populate && n!=Weight && n!=And)) continue;
        auto p=(void*)(base+guards[n].addr);
        if (MH_CreateHook(p,targets[n],(void**)&trampoline[n])!=MH_OK ||
            EnableHook(p)!=MH_OK) {Log("design_static hook failed: %s",labels[n]);setting=0;return;}
    }
    installed=true;
    Log("design_static validated (timers=%d)",int(timers));
}
void Apply(int optimize,int profile) {
    setting=(!image || installed) && optimize>=0 && optimize<=2 ? optimize:0;
    detail=profile!=0;
}
std::string Stats() {
    char text[224];
    snprintf(text,sizeof text,"design_static=%d(create=%llu tech=%llu reuse=%llu constant=%llu checked=%llu mismatch=%llu)",
        setting.load(),global.calls[Create].load(),global.pure.load(),global.reused.load(),global.constant.load(),
        global.checked.load(),global.mismatch.load());
    return text;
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
    fputs("}}\n",f);fclose(f);
    MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING);
}
} // namespace perf::autodesign
