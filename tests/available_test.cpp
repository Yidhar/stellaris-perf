// Exercise the actual (TU-local) lease, Candidates and Available code, not a
// copy of the validity predicate. Only the engine and peer modules are stubs.
#include "../perf/src/perf_autodesign.cpp"
#include <cstdlib>

namespace perf {
void Log(const char*, ...) {}
std::wstring LogDirectory() { return {}; }
ScopeKey researchKey{};
bool BuildScopeKey(const void* ptr, ScopeKey* key) {
    if (ptr!=&researchKey) return false;
    *key=researchKey;
    return true;
}
void* RegisterTable(size_t n) { return std::calloc(1,n); }
namespace ai {
bool active=true;
bool InCountryUpdate() { return active; }
}
namespace weight { int DesignMode() { return 1; } }
namespace phase { int gui; int GuiDepth() { return gui; } }
}

namespace perf::autodesign {
bool allowMarket=true;
bool MarketAllowed() { return allowMarket; }
namespace {
unsigned tests, errors, calls, enumerations;
bool response, invalidate;
#define CHECK(x) do { ++tests; if (!(x)) { ++errors; std::printf("FAIL line %d: %s\n",__LINE__,#x); } } while (0)
alignas(64) unsigned char component[4096], state[64];
const U item=U(component), nation=U(state);
U expectedCountry=nation;
bool nativeBuild(U a,U b,uint32_t owner) {
    ++calls;
    CHECK(a==item && b==expectedCountry && !owner);
    if (invalidate) { const Fit<Create> nested; }
    return response;
}
U enumerate(U,U,U,U,U b,U,U,U,U,U) {
    ++enumerations;
    return availableDetour(item,b,0);
}
U query(CandidateFn fn) { return fn(0,0,item,item,nation,0,0,0,0,0); }
void resetTable() {
    std::free(buildTable);
    buildTable=nullptr;
    calls=enumerations=0;
}
// An outer create stays active after a reentrant create, but loses its lease.
void nestedPair(const char* name,CandidateFn fn,int mode) {
    resetTable();
    buildMode=mode;
    buildFailed=false;
    const auto before=errors;
    U answers[2]{};
    for (unsigned k=0;k<2;++k) {
        response=k==0;
        answers[k]=invoke<Create>(nation,0,0,0,0,[&] {
            CHECK(fitDepth==1 && currentFit && country==nation);
            invoke<Create>(nation,0,0,0,0,[] { CHECK(fitDepth==2 && !currentFit); return U{1}; });
            CHECK(fitDepth==1 && !currentFit && country==nation);
            return query(fn);
        });
        CHECK(calls==k+1 && enumerations==k+1);
        CHECK(answers[k]==U(response));
        CHECK(!fitDepth && !currentFit && !country && !memo.active);
    }
    CHECK(!buildTable && !buildFailed && buildMode==mode);
    std::printf("%s mode=%d answers=%u,%u native=%u enumerations=%u failed=%u\n",
                name,mode,unsigned(answers[0]),unsigned(answers[1]),calls,enumerations,errors-before);
}

// Exercise the real Candidates dispatch with an explicit SDK caller RVA.
// Observe the two nested windows from inside the synthetic engine scan.
namespace joined {
enum Case { Accepted, WrongCaller, WrongCountry, WrongStage, Recursive, Outside };
Case scenario;
alignas(16) unsigned char stage[kSectionCount+sizeof(unsigned)], otherStage[sizeof stage];
alignas(16) unsigned char rows[2][kComponentCount+sizeof(unsigned)], foreign[sizeof state];
const U sections[]={U(rows[0]),U(rows[1])};
uint64_t token, answer;
unsigned weights;

U scan(U,U section,U scope,U design,U owner,U,U,U,U,U) {
    ++enumerations;
    CHECK(section==sections[0] && scope==U(&researchKey) && owner==expectedCountry);
    CHECK(!FitGeneration() && !InCreate() && armedFit!=currentFit);
    CHECK(bool(memo.active)==bool(currentFit));
    if (memo.active) CHECK(memo.active->scope==scope && memo.active->stage==design);
    auto* w=market_rule::cur;
    CHECK(bool(w)==(currentFit && allowMarket && !phase::gui));
    if (w) CHECK(w->owner==nation && w->lease==token && w->lease!=0 && !w->poisoned);
    CHECK(availableDetour(item,owner,0)==response);
    uint64_t out=0;
    const auto ptr=invoke<Weight>(item,U(&out),scope,0,weightReturn,[&] {
        ++weights;
        out=answer;
        return U(&out);
    });
    CHECK(ptr==U(&out));
    return out;
}
void slot(uint64_t value,bool live,bool hit,U caller=scanRet,U design=U(stage),U owner=nation) {
    const auto before=calls, visits=enumerations, evals=weights;
    const auto zero=builds.Sum(ZeroFitCandidates);
    const auto passes=market_rule::Count::Sum(market_rule::Upgrade);
    answer=value;
    response=!response;
    expectedCountry=owner;
    const auto result=routeCandidates(caller,0,sections[0],U(&researchKey),design,owner,0,0,0,0,0);
    expectedCountry=nation;
    CHECK(result==value && calls==before+1 && enumerations==visits+1 && weights==evals+!hit);
    CHECK(currentFit==(live?token:0) && !FitGeneration() && !memo.active && !market_rule::cur);
    CHECK(builds.Sum(ZeroFitCandidates)==zero+(!live && Fitting()));
    CHECK(market_rule::Count::Sum(market_rule::Upgrade)==passes+(live && allowMarket && !phase::gui));
}
uint8_t upgrade(U owner,U design,uint8_t dry,U extra) {
    CHECK(owner==nation && design==U(stage) && !extra && !FitGeneration());
    if (scenario==Outside) {
        CHECK(!research && !Fitting() && !currentFit);
        slot(61,false,false);
        slot(62,false,false);
        return 1;
    }
    CHECK(research && fitDepth==1 && currentFit && currentFit!=token && country==nation);
    token=currentFit;
    const auto value=dry?11u:22u;
    slot(value,true,false);
    if (scenario==Accepted) {
        slot(value,true,true);
        // An append in another section must invalidate the component answer.
        if (!dry) {
            const unsigned n=1;
            memcpy(rows[1]+kComponentCount,&n,sizeof n);
            slot(33,true,false);
            phase::gui=1;
            slot(33,true,true); // GUI vetoes market reuse, not the component table.
            phase::gui=0;
            allowMarket=false;
            slot(33,true,true);
            allowMarket=true;
        }
    } else {
        // Even an ordinary slot is a wrong caller during research. These
        // failures must invalidate the fit before a market window can open.
        if (scenario==Recursive)
            invoke<Create>(nation,0,0,0,0,[] { CHECK(!currentFit); return U{1}; });
        slot(44,false,false,scenario==WrongCaller?market_rule::ordinary:scanRet,
             scenario==WrongStage?U(otherStage):U(stage),scenario==WrongCountry?U(foreign):nation);
        slot(45,false,false); // Returning to valid inputs cannot revive the old key.
    }
    return 1;
}
void exercise() {
    resetTable();
    buildMode=2;
    ai::active=true;
    response=true;
    // First prove AI verification is live. Keep its table and stale armed
    // token around while reusing the exact component and country below.
    invoke<Create>(nation,0,0,0,0,[] {
        CHECK(currentFit && FitGeneration()==currentFit && armedFit!=currentFit);
        CHECK(query(candidatesDetour)==1 && query(candidatesDetour)==1);
        CHECK(armedFit==currentFit && calls==2 && builds.Sum(Tested)==1);
        return U{1};
    });
    CHECK(buildTable && builds.Sum(Lookups)==2 && !buildFailed);
    ai::active=false;
    const U data=U(sections);
    const unsigned count=2;
    memcpy(stage+kSections,&data,sizeof data);
    memcpy(stage+kSectionCount,&count,sizeof count);
    researchKey.type[0]=kResearchSelf;
    researchKey.type[1]=kResearchFrom;
    researchKey.local[1]=U(stage);
    researchKey.id[0]=get<uint32_t>(nation,sdk::rt::CCountry_id);
    origUpgrade=upgrade;
    trampoline[Candidates]=U(scan);
    market_rule::image=image;
    market_rule::ready=true;
    market_rule::SetMode(1);
    auto runPass=[](Case which,uint8_t dry) {
        scenario=which;
        CHECK(runUpgrade(nation,U(stage),dry,0,dry?checkRet:applyRet)==1);
        CHECK(!currentFit && !country && !Fitting() && !research && !memo.active && !market_rule::cur);
    };
    runPass(Accepted,1);
    runPass(Accepted,0);
    runPass(WrongCaller,1);
    runPass(WrongCountry,1);
    runPass(WrongStage,1);
    runPass(Recursive,1);
    ai::active=true; // AI rejects the research lease; a bare upgrade site cannot open any table.
    runPass(Outside,1);
    CHECK(market_rule::Count::Sum(market_rule::Upgrade)==market_rule::Count::Sum(market_rule::RefitPass));
    CHECK(!market_rule::Count::Sum(market_rule::First) && !market_rule::Count::Sum(market_rule::OutsidePass));
    CHECK(builds.Sum(Lookups)==2 && !builds.Sum(BuildStride+Lookups) &&
          !builds.Sum(2*BuildStride+Lookups) && !builds.Sum(3*BuildStride+Lookups));
    CHECK(!buildFailed && buildMode==2);
    std::printf("joined: upgrade_windows=%llu refit_windows=%llu ai_checked=%llu zero_fit_candidates=%llu\n",
                market_rule::Count::Sum(market_rule::Upgrade),market_rule::Count::Sum(market_rule::RefitPass),
                builds.Sum(Tested),builds.Sum(ZeroFitCandidates));
    resetTable();
    std::free(memo.buckets);
    memo={};
}
} // namespace joined

int run() {
    const size_t size=size_t(sdk::glob::CRandom_counter)+sdk::glob::AutoWeight_profiler+1;
    image=U(VirtualAlloc(nullptr,size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if (!image) return 2;
    installed=true;
    weightReturn=1;
    trampoline[Candidates]=U(enumerate);
    trampoline[Available]=U(nativeBuild);

    // The installed dispatch has an early bypass. Also call the real inner
    // entry directly so its safety cannot depend on the outer check.
    nestedPair("candidatesDetour",candidatesDetour,1);
    nestedPair("candidatesDetour",candidatesDetour,2);
    CHECK(builds.Sum(ZeroFitCandidates)==2);
    nestedPair("fitCandidates",fitCandidates,1);
    nestedPair("fitCandidates",fitCandidates,2);

    resetTable();
    buildFailed=false;
    buildMode=1;
    for (unsigned k=0;k<2;++k) {
        response=k==0;
        CHECK(fitBuild(item,nation,0,1)==response);
        CHECK(!buildTable && calls==k+1);
    }
    resetTable();
    invoke<Create>(nation,0,0,0,0,[] {
        const auto token=currentFit;
        response=true;
        CHECK(query(candidatesDetour)==1 && calls==1);
        { const Fit<Populate> inner;
          CHECK(currentFit==token && query(candidatesDetour)==1 && calls==1); }
        CHECK(currentFit==token && calls==1);
        return U{1};
    });
    invoke<Populate>(nation,0,0,0,0,[] {
        response=false;
        CHECK(!query(candidatesDetour) && calls==2);
        { const Fit<Populate> inner; CHECK(!currentFit); }
        response=true;
        CHECK(query(candidatesDetour)==1 && calls==3);
        return U{1};
    });

    // Reentry while evaluating a miss must not publish the captured key.
    resetTable();
    invoke<Create>(nation,0,0,0,0,[] {
        const availability::Key key{item,nation,currentFit,0};
        invalidate=true;
        CHECK(query(candidatesDetour)==1 && calls==1);
        invalidate=false;
        bool hit=false;
        CHECK(!currentFit && buildTable);
        if (buildTable) buildTable[availability::index(item)].probe(key,hit);
        CHECK(!hit);
        return U{1};
    });
    resetTable();
    ai::active=false;
    invoke<Create>(nation,0,0,0,0,[] {
        CHECK(query(candidatesDetour)==1 && query(candidatesDetour)==1);
        CHECK(!buildTable && calls==2);
        return U{1};
    });
    joined::exercise();
    VirtualFree(reinterpret_cast<void*>(image),0,MEM_RELEASE);
    std::printf("available_test: %u checks, %u failed\n",tests,errors);
    return errors?1:0;
}
} // namespace
} // namespace perf::autodesign

int main() { return perf::autodesign::run(); }
