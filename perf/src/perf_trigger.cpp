#include "perf_state.hpp"
#include "perf_opinion_prefix.hpp"
#include "perf_trigger.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace perf::trigger {
static uint8_t OpinionClause(const void* definition, void* scope);
}

// The only reusable fact is that the prefix actually visited
// had no inputs other than the current actor and forced a false result.
namespace perf::opinion78 {
using U=uintptr_t;
using I=uint32_t;
using B=uint8_t;
using Scan=void(*)(U,U,U);
static U image;
static Scan original;
using Clause = uint8_t (*)(const void*, void*);
static Clause originalClause;
static std::atomic<bool> failed{};
static std::atomic<unsigned> wanted{};
static std::atomic<uint64_t> checked{},wrong{},randomChanges{};
static bool ready,attached;
static thread_local unsigned mode;
static void* scanTarget() { return (void*)(image + sdk::fn::Opinion78_Scan); }
static void* clauseTarget() { return (void*)(image + sdk::fn::Opinion78_Clause); }
template<class T> __forceinline T read(U p,ptrdiff_t off=0) {
    T v; memcpy(&v,(const void*)(p+off),sizeof(v));return v;
}
static bool code(U a,U n,I h) {
    I v=2166136261u;
    for(U i=0;i<n;i++)v=(v^read<B>(image+a,i))*16777619u;
    return v==h;
}
enum : unsigned {Type=1,Personality=2,Nomad=4,Ethics=8};
// No duplicate evaluation: trace the nodes touched by the regular trigger
// interpreter. An unsupported leaf/evaluator poisons the whole proof.
struct Proof {
    unsigned fields=0; bool bad=false;
    __forceinline void observe(U vt,unsigned kind,unsigned flags,uint64_t mask,int bodySlot){
        if(bad)return;
        if((flags&2)||(!(flags&1)&&!(mask&sdk::rt::Opinion78_countryTag))){bad=true;return;}
        if(kind!=0)return; // Structural operations in Run are strictly local.
        const U handler=read<U>(vt,bodySlot*sizeof(U))-image;
        const auto k=vt-image;
        if(k==sdk::rt::Market_CIsCountryTypeTrigger_vtable && handler==sdk::fn::CIsCountryTypeTrigger_ActualEvaluate)fields|=Type;
        else if(k==sdk::rt::Opinion78_PersonalityVtable && handler==sdk::fn::Opinion78_Personality)fields|=Personality;
        else if(k==sdk::rt::Opinion78_NomadVtable && handler==sdk::fn::Opinion78_Nomad)fields|=Nomad;
        else if(k==sdk::rt::Opinion78_EthicVtable && handler==sdk::fn::Opinion78_Ethic)fields|=Ethics;
        else bad=true;
    }
};
struct Slot { U tree; unsigned fields; };
struct Snapshot{U type,personality;I nomad,n;U ethics[16];};
struct Window {
    U actor;
    I id;
    unsigned count,pos;
    bool allow,valid,inClause;
    Snapshot s;
    Slot slots[512]; // uninitialized beyond count, valid only during this Scan
};
static __forceinline bool actorLive(const Window& w){
    auto db=read<U>(image,sdk::glob::TPdxRef_CCountry_pDatabase);
    auto i=w.id&sdk::rt::TPdxRef_index_mask;
    if(!db||i>=read<I>(db,sdk::rt::TPdxRefDatabase_capacity))return false;
    const U list=read<U>(db,sdk::rt::TPdxRefDatabase_slots);
    return list&&read<U>(list,i*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object)==w.actor &&
        read<I>(w.actor,sdk::rt::CCountry_id)==w.id &&
        read<U>(w.actor,sdk::rt::Opinion78_validSub)==image+sdk::rt::Opinion78_countryVtable;
}
static bool freeze(Window& w){
    if(!w.actor||!actorLive(w))return false;
    auto& s=w.s;
    s.type=read<U>(w.actor,sdk::rt::Market_country_type);
    s.personality=read<U>(w.actor,sdk::rt::AutoDefault_personality);
    s.nomad=read<I>(w.actor,sdk::rt::Opinion78_flags)&sdk::rt::Opinion78_nomadMask;
    s.n=read<I>(w.actor,sdk::rt::Opinion78_ethicCount);
    if(!s.type||s.n>_countof(s.ethics))return false;
    if(s.n){
        U data=read<U>(w.actor,sdk::rt::Opinion78_ethics);
        if(!data)return false;
        memcpy(s.ethics,(const void*)data,sizeof(U)*s.n);
    }
    return true;
}
static bool snapshot(Window& w){
    __try{return freeze(w);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
static __forceinline bool unchanged(const Window& w,U s,unsigned bits){
    if(read<U>(s)!=image+sdk::rt::Opinion78_scopeVtable ||
       read<U>(s,sdk::rt::CEventScope_type)!=sdk::rt::Opinion78_countryTag ||
       read<I>(s,sdk::rt::CEventScope_id)!=w.id ||read<U>(s,sdk::rt::CEventScope_local)||!actorLive(w))return false;
    if((bits&Type)&&read<U>(w.actor,sdk::rt::Market_country_type)!=w.s.type)return false;
    if((bits&Personality)&&read<U>(w.actor,sdk::rt::AutoDefault_personality)!=w.s.personality)return false;
    if((bits&Nomad)&&(read<I>(w.actor,sdk::rt::Opinion78_flags)&sdk::rt::Opinion78_nomadMask)!=w.s.nomad)return false;
    if(bits&Ethics){
        if(read<I>(w.actor,sdk::rt::Opinion78_ethicCount)!=w.s.n)return false;
        if(w.s.n){
            const U data=read<U>(w.actor,sdk::rt::Opinion78_ethics);
            if(!data||memcmp(w.s.ethics,(const void*)data,sizeof(U)*w.s.n))return false;
        }
    }
    return true;
}
static void fault(bool different,bool draws){
    ++checked;
    if(different)++wrong;
    if(draws)++randomChanges;
    if((different||draws)&&!failed.exchange(true)){
        state::Note(state::Id::OpinionPrefix,state::Level::Locked,draws ? "rng_mismatch" : "answer_or_proof_mismatch");
        Log("opinion_prefix: comparison failed, disabling (answer or proof=%d, random=%d)",int(different),int(draws));
    }
}
// The call site below is the ordered list, not the separate special modifier.
// Position is only a hint. Only a live, identical AND root can match a slot.
template<class Next> __forceinline I evaluate(Window* w,U tree,U scope,Next run) {
    if(w->pos>=_countof(w->slots))return run(nullptr);
    const unsigned at=w->pos++;
    const bool fresh=at>=w->count;
    Slot& slot=w->slots[at];
    // Check live map state on every hit, not only on the learning pass.
    if(read<B>(tree,sdk::rt::CTrigger_owns_map) || read<U>(tree,sdk::rt::CTrigger_map)){
        if(fresh){++w->count;slot={};}
        return run(nullptr);
    }
    if(!fresh){
        if(!slot.fields ||slot.tree!=tree||!unchanged(*w,scope,slot.fields)){
            return run(nullptr);
        }
        if(mode==1)return 0;
    }else{
        ++w->count;
        slot={tree,0};
        if(!unchanged(*w,scope,Type|Personality|Nomad|Ethics))return run(nullptr);
    }
    Proof proof;
    const I before=read<I>(image,sdk::glob::CRandom_counter);
    w->inClause=true;
    const I result=run(&proof);
    w->inClause=false;
    const bool draws=before!=read<I>(image,sdk::glob::CRandom_counter);
    const bool pass=!result&&!proof.bad&&proof.fields&&!draws &&
        unchanged(*w,scope,proof.fields)&&read<U>(tree)==image+sdk::rt::CAndTrigger_vtable&&!failed.load(std::memory_order_relaxed);
    if(fresh){
        if(pass){slot.fields=proof.fields;}
    }else{
        const bool bad=!pass||proof.fields!=slot.fields;
        fault(bad,draws);
        if(bad||draws)w->valid=false;
    }
    return result;
}
int directed(Window* w,U ret,Opinion next,const void* actor,const void* other,void* reason){
    const bool prev=w->allow;
    if(prev||w->inClause||!other||U(actor)!=w->actor||reason||
       (ret!=image+sdk::site::Opinion78_Direct+sdk::rt::Micro_callLength &&
        ret!=image+sdk::site::Opinion78_Cache+sdk::rt::Micro_callLength)){
        w->allow=false;
        __try{return next(actor,other,reason);}
        __finally{w->allow=prev;}
    }
    w->pos=0;
    w->allow= !failed.load(std::memory_order_relaxed);
    __try{return next(actor,other,reason);}
    __finally{
        w->allow=false;
    }
}
static __declspec(noinline) void session(U policy,U actor,U ai){
    Window frame;
    frame.actor=actor;
    frame.id=read<I>(actor,sdk::rt::CCountry_id);
    frame.count=frame.pos=0;
    frame.allow=frame.inClause=false;
    frame.valid=false;
    if(mode)frame.valid=snapshot(frame);
    window=&frame;
    __try{original(policy,actor,ai);}
    __finally{
        window=nullptr;
    }
}
static void scan(U policy,U actor,U ai){
    if(window){
        window->valid=false;
        original(policy,actor,ai);
        return;
    }
    if(!mode||!actor||U(_ReturnAddress())!=image+sdk::site::Opinion78_ScanCall+sdk::rt::Opinion78_virtualLength ||
       failed.load(std::memory_order_relaxed)||!OnTickThread())
        return original(policy,actor,ai);
    return session(policy,actor,ai);
}
static bool signatures(){
    return code(sdk::fn::Opinion78_Scan,sdk::rt::Opinion78_Scan_bytes,sdk::rt::Opinion78_Scan_fingerprint)&&code(sdk::fn::Opinion78_Priority,sdk::rt::Opinion78_Priority_bytes,sdk::rt::Opinion78_Priority_fingerprint)
        &&code(sdk::fn::Opinion78_Clause,sdk::rt::Opinion78_Clause_bytes,sdk::rt::Opinion78_Clause_fingerprint)&&code(sdk::fn::CCountry_CalcOurOpinionOfOtherNoScopeCopy,sdk::rt::Opinion78_Loop_bytes,sdk::rt::Opinion78_Loop_fingerprint)
        &&code(sdk::fn::CCountry_CalcOurOpinionOfOther,sdk::rt::Opinion78_Outer_bytes,sdk::rt::Opinion78_Outer_fingerprint)&&code(sdk::fn::Opinion78_Relation,sdk::rt::Opinion78_Relation_bytes,sdk::rt::Opinion78_Relation_fingerprint)
        &&code(sdk::fn::Opinion78_ScopeValid,sdk::rt::Opinion78_ScopeValid_bytes,sdk::rt::Opinion78_ScopeValid_fingerprint)&&code(sdk::fn::Opinion78_GetCountry,sdk::rt::Opinion78_GetCountry_bytes,sdk::rt::Opinion78_GetCountry_fingerprint)
        &&code(sdk::fn::Opinion78_Nomad,sdk::rt::Opinion78_Nomad_bytes,sdk::rt::Opinion78_Nomad_fingerprint)&&code(sdk::fn::Opinion78_Ethic,sdk::rt::Opinion78_Ethic_bytes,sdk::rt::Opinion78_Ethic_fingerprint)
        &&code(sdk::fn::CIsCountryTypeTrigger_ActualEvaluate,sdk::rt::Opinion78_Type_bytes,sdk::rt::Opinion78_Type_fingerprint)&&code(sdk::fn::Opinion78_Personality,sdk::rt::Opinion78_Personality_bytes,sdk::rt::Opinion78_Personality_fingerprint)
        &&code(sdk::fn::AutoDefault_True,sdk::rt::AutoDefault_True_bytes,sdk::rt::AutoDefault_True_hash)
        &&code(sdk::rt::Opinion78_runThunk,sdk::rt::Opinion78_Thunk_bytes,sdk::rt::Opinion78_Thunk_fingerprint)
        &&read<U>(image+sdk::rt::CAndTrigger_vtable,sdk::rt::Opinion78_runSlotBytes)==image+sdk::rt::Opinion78_runThunk
        &&read<U>(image+sdk::rt::CAndTrigger_vtable,sdk::vt::CTrigger_Evaluate*sizeof(U))==image+sdk::fn::CTrigger_Evaluate
        &&read<U>(image+sdk::rt::Opinion78_scopeVtable,sdk::vt::CEventScope_IsValid*sizeof(U))==image+sdk::fn::Opinion78_ScopeValid
        &&read<U>(image+sdk::rt::Opinion78_countryVtable,sdk::rt::Opinion78_validSlotBytes)==image+sdk::fn::AutoDefault_True;
}
void Install(U base){
    image=base;
    if(!signatures()||!trigger::Installed()||
       MH_CreateHook(scanTarget(),(void*)scan,(void**)&original)!=MH_OK||
       MH_CreateHook(clauseTarget(),(void*)trigger::OpinionClause,(void**)&originalClause)!=MH_OK){
        // A failed trigger installer already owns the shared Trigger slot.
        if(trigger::Installed()) state::Note(state::Id::OpinionPrefix,state::Level::Locked,"hook_or_layout");
        Log("opinion_prefix: code, class table or hook mismatch; staying native");
        return;
    }
    ready=true;
    Log("opinion_prefix validated");
}
void Apply(int v){
    unsigned n=v==1||v==2?unsigned(v):0;
    if(wanted.exchange(n)!=n)Log("opinion_prefix=%u",n);
}
void Begin(){
    if(!ready||window)return;
    const unsigned next=failed.load(std::memory_order_relaxed)?0:wanted.load(std::memory_order_relaxed);
    const bool arm=next!=0;
    if(arm!=attached){
        // Both targets change only at the existing idle-worker tick boundary.
        auto enqueue=arm?MH_QueueEnableHook:MH_QueueDisableHook;
        auto rc=enqueue(scanTarget());
        if(rc==MH_OK)rc=enqueue(clauseTarget());
        if(rc==MH_OK)rc=MH_ApplyQueued();
        if(rc!=MH_OK){
            mode=0;
            if(!failed.exchange(true))
                state::Note(state::Id::OpinionPrefix,state::Level::Locked,"switch_failed");
            MH_QueueDisableHook(scanTarget());
            MH_QueueDisableHook(clauseTarget());
            MH_ApplyQueued();
            attached=false;
            Log("opinion_prefix: switch failed %d; using original clauses",int(rc));
            return;
        }
        attached=arm;
    }
    mode=next;
}
// Verification may be running in a startup-only session with no DLL unload.
static std::string VerifyStats(){
    if(wanted.load(std::memory_order_relaxed)!=2)return {};
    return " | opinion_prefix=2(checked="+std::to_string(checked.load())+
           " wrong="+std::to_string(wrong.load())+" rng="+std::to_string(randomChanges.load())+
           " failed="+std::to_string(int(failed.load()||!ready))+")";
}
void Finish(){
    Log("opinion_prefix checked=%llu wrong=%llu rng=%llu failed=%u",checked.load(),wrong.load(),randomChanges.load(),unsigned(failed.load()||!ready));
}
} // namespace perf::opinion78

namespace perf::trigger {
namespace {

// CTrigger::Evaluate(trigger, scope): eax = the byte ActualEvaluate returned, or 0 when the scope does not fit.
using EvalFn = uint32_t (*)(void* trigger, void* scope);
// ActualEvaluate(trigger, scope): al.
using BodyFn = uint8_t (*)(void* trigger, void* scope);
// CEventScope::IsValid(scope): al.
using ValidFn = uint8_t (*)(void* scope);

constexpr int kSlotEvaluate = sdk::vt::CTrigger_Evaluate;
constexpr int kSlotBody = sdk::vt::CTrigger_ActualEvaluate;
constexpr int kSlotMask = sdk::vt::CTrigger_GetSupportedScopes;
constexpr int kSlotAnyScope = sdk::vt::CTrigger_AnyScope;
constexpr int kSlotScopeOk = sdk::vt::CTrigger_IsScopeOk;
constexpr int kSlotValid = sdk::vt::CEventScope_IsValid;
constexpr ptrdiff_t kKids = sdk::rt::CTrigger_children + sdk::rt::CPdxArray_data;
constexpr ptrdiff_t kKidCount = sdk::rt::CTrigger_children + sdk::rt::CPdxArray_count;

enum Kind : uint8_t { kLeaf, kAnd, kOr, kNor, kNand, kScripted, kBool /* a frame only: the scripted trigger's yes / no */ };
enum : uint8_t {
    kNoCheck = 1,  // IsScopeOk is true whatever the scope: no supported-scope mask, or the class accepts any scope
    kOwnEval = 2,  // the class has its own Evaluate (CContextTrigger): only CTrigger::Evaluate called on it directly lands here
};

// One trigger class: its vtable, what its ActualEvaluate is, its scope mask. Open addressing, filled once at install.
struct Entry {
    uint32_t vt;  // RVA of the vtable, 0 = free
    uint8_t kind;
    uint8_t flags;
    uint16_t pad;
    uint64_t mask;
};
constexpr uint32_t kSlots = 4096;
Entry g_table[kSlots];

uintptr_t g_base = 0;
EvalFn g_orig = nullptr;
const uint8_t* g_profiler = nullptr;   // the script profiler's switch: non-zero = every Evaluate is timed by name
const void* g_context_return = nullptr;  // where CContextTrigger::Evaluate's call of CTrigger::Evaluate returns to
bool g_installed = false;
// Publish the requested mode and the profile flag together. No profile
// branch or counter stores in the normal evaluator's node loop.
constexpr int kDetail = 4;
std::atomic<int> g_mode{ 0 };

enum Count { kRoots, kLeaves, kStructural, kContext, kValidAsked, kPrimed, kInvalid, kWrongScope, kUnknown, kTooltip, kDeep, kCounts };
std::atomic<uint64_t> g_counts[kCounts];
std::atomic<uint64_t> g_verify_checks{ 0 }, g_verify_mismatches{ 0 };
// verify: the two evaluations take turns at going first, and only the first one of a tree is timed (the second finds
// the tree and the game objects in the cache), so the two sums are over like trees in like conditions
std::atomic<uint64_t> g_first_cycles[2], g_first_trees[2];  // [0] the loop, [1] the engine

struct State {
    uint32_t c[kCounts];
    int depth;    // verify: inside the loop's run of a tree
    int vanilla;  // verify: inside the engine's run of a tree; every nested Evaluate is the engine's
    uint32_t turn;
    uint64_t first_cycles[2];
    uint32_t first_trees[2];
};
thread_local State t_state;

inline uint32_t HashOf(uint32_t vt) { return (vt * 0x9E3779B1u) >> 20; }

inline const Entry* Lookup(const void* vtable) {
    const uint64_t d = (uintptr_t)vtable - g_base;
    if (d >> 32) return nullptr;
    const uint32_t vt = (uint32_t)d;
    for (uint32_t h = HashOf(vt);; h = (h + 1) & (kSlots - 1)) {
        const Entry& e = g_table[h];
        if (e.vt == vt) return &e;
        if (!e.vt) return nullptr;
    }
}

struct Frame {
    void* const* kids;
    int32_t n;
    int32_t i;
    uint8_t kind;
    uint8_t expected;
};
constexpr int kDepth = 32;

template <class T>
inline T At(const void* p, ptrdiff_t off) {
    T v;
    memcpy(&v, (const char*)p + off, sizeof v);
    return v;
}

// One tree. `primed`: the caller is CContextTrigger::Evaluate, which found this scope valid right before the call.
// The empty pack keeps the ordinary evaluator's three-argument ABI.
template <bool Detail, class... Observer>
__declspec(noinline) uint32_t Run(void* root, void* scope, bool primed, Observer*... observer) {
    constexpr bool Trace = sizeof...(Observer) != 0;
    [[maybe_unused]] opinion78::Proof* proof = nullptr;
    if constexpr (Trace) proof = (observer, ...);
    Frame st[kDepth];
    int sp = 0;
    [[maybe_unused]] uint32_t n[kCounts];
    if constexpr (Detail) memset(n, 0, sizeof n);
    // The scope's IsValid, asked once per tree and scope identity (type, id, local object).
    int valid = -1;
    uint64_t v_type = 0, v_local = 0;
    uint32_t v_id = 0;
    if (primed) {
        valid = 1;
        v_type = At<uint64_t>(scope, sdk::rt::CEventScope_type);
        v_id = At<uint32_t>(scope, sdk::rt::CEventScope_id);
        v_local = At<uint64_t>(scope, sdk::rt::CEventScope_local);
        if constexpr (Detail) n[kPrimed] = 1;
    }
    void* node = root;
    bool at_root = true;
    uint8_t r = 0;
    for (;;) {
        // ---- evaluate `node` into r, or open a frame and go on with its first child
        {
            void** const vt = *(void***)node;
            const Entry* const e = Lookup(vt);
            if constexpr(Trace) {
                if (!e || (e->flags & kOwnEval)) proof->bad=true;
                else proof->observe(uintptr_t(vt),e->kind,e->flags,e->mask,kSlotBody);
            }
            if (!e) {  // a class the table does not know: the engine's Evaluate
                if constexpr (Detail) ++n[kUnknown];
                r = (uint8_t)(at_root ? g_orig(node, scope) : ((EvalFn)vt[kSlotEvaluate])(node, scope));
                goto unwind;
            }
            if ((e->flags & kOwnEval) && !at_root) {  // a scope change: the class's own Evaluate, which starts a new tree
                if constexpr (Detail) ++n[kContext];
                r = (uint8_t)((EvalFn)vt[kSlotEvaluate])(node, scope);
                goto unwind;
            }
            if (!(e->flags & kNoCheck)) {
                const uint64_t type = At<uint64_t>(scope, sdk::rt::CEventScope_type);
                const uint32_t id = At<uint32_t>(scope, sdk::rt::CEventScope_id);
                const uint64_t local = At<uint64_t>(scope, sdk::rt::CEventScope_local);
                if (valid < 0 || type != v_type || id != v_id || local != v_local) {
                    valid = ((ValidFn)(*(void***)scope)[kSlotValid])(scope) != 0;
                    v_type = type, v_id = id, v_local = local;
                    if constexpr (Detail) ++n[kValidAsked];
                }
                if (!valid) {  // IsScopeOk is false without a word for an invalid scope, whatever its type
                    if constexpr (Trace) proof->bad=true;
                    if constexpr (Detail) ++n[kInvalid];
                    r = 0;
                    goto unwind;
                }
                if (!(type & e->mask)) {  // a valid scope of the wrong type: the engine's error path decides
                    if constexpr (Trace) proof->bad=true;
                    if constexpr (Detail) ++n[kWrongScope];
                    r = (uint8_t)g_orig(node, scope);
                    goto unwind;
                }
            }
            switch (e->kind) {
                case kLeaf:
                    if constexpr (Detail) ++n[kLeaves];
                    r = ((BodyFn)vt[kSlotBody])(node, scope);
                    goto unwind;
                case kScripted: {
                    void* const inner = At<void*>(node, sdk::rt::CScriptedTrigger_inner);
                    if (!inner) {
                        if constexpr(Trace) proof->bad=true;
                        r = 0;
                        goto unwind;
                    }
                    const uint8_t mode = At<uint8_t>(node, sdk::rt::CScriptedTrigger_mode);
                    if (mode == 0 || (mode == 1 && sp == kDepth)) {
                        if constexpr(Trace) proof->bad=true;  // a value compare, or no frame left: the engine's body
                        if constexpr (Detail) ++n[mode == 0 ? kLeaves : kDeep];
                        r = ((BodyFn)vt[kSlotBody])(node, scope);
                        goto unwind;
                    }
                    if constexpr (Detail) ++n[kStructural];
                    if (mode == 1) {  // the inner trigger's answer against the expected yes / no
                        Frame& f = st[sp++];
                        f.kind = kBool;
                        f.expected = At<uint8_t>(node, sdk::rt::CScriptedTrigger_expected);
                    }
                    node = inner;  // any other mode: the inner trigger's answer as it is
                    at_root = false;
                    continue;
                }
                default: {  // AND, OR, NOR, NAND
                    if (e->kind == kAnd && (At<uint8_t>(node, sdk::rt::CTrigger_owns_map) || At<void*>(node, sdk::rt::CTrigger_map))) {
                        if constexpr (Trace) proof->bad=true;
                        if constexpr (Detail) ++n[kTooltip];  // evaluated for a tooltip: the engine's body hands the user-data map to the children
                        r = ((BodyFn)vt[kSlotBody])(node, scope);
                        goto unwind;
                    }
                    const int32_t count = At<int32_t>(node, kKidCount);
                    if (count <= 0) {
                        r = (e->kind == kAnd || e->kind == kNor) ? 1 : 0;
                        goto unwind;
                    }
                    if (sp == kDepth) {
                        if constexpr (Trace) proof->bad=true;
                        if constexpr (Detail) ++n[kDeep];
                        r = ((BodyFn)vt[kSlotBody])(node, scope);
                        goto unwind;
                    }
                    if constexpr (Detail) ++n[kStructural];
                    Frame& f = st[sp++];
                    f.kids = At<void* const*>(node, kKids);
                    f.n = count;
                    f.i = 0;
                    f.kind = e->kind;
                    node = f.kids[0];
                    // the next child is a separate allocation: ask for it while this one is evaluated
                    if (count > 1) _mm_prefetch((const char*)f.kids[1], _MM_HINT_T0);
                    at_root = false;
                    continue;
                }
            }
        }
    unwind:
        // ---- r is a node's answer: give it to the open frames, the engine's comparisons each
        for (;;) {
            if (sp == 0) goto done;
            Frame& f = st[sp - 1];
            bool more = false;
            switch (f.kind) {
                case kAnd:  // all true
                    if (r == 0) r = 0;
                    else if (++f.i < f.n) more = true;
                    else r = 1;
                    break;
                case kOr:  // one true
                    if (r != 0) r = 1;
                    else if (++f.i < f.n) more = true;
                    else r = 0;
                    break;
                case kNor:  // none true (the engine compares with 1)
                    if (r == 1) r = 0;
                    else if (++f.i < f.n) more = true;
                    else r = 1;
                    break;
                case kNand:  // one false
                    if (r == 0) r = 1;
                    else if (++f.i < f.n) more = true;
                    else r = 0;
                    break;
                default:  // kBool
                    r = f.expected == r;
                    break;
            }
            if (more) {
                node = f.kids[f.i];
                if (f.i + 1 < f.n) _mm_prefetch((const char*)f.kids[f.i + 1], _MM_HINT_T0);
                break;
            }
            --sp;
        }
    }
done:
    if constexpr (Detail) {
        State& t = t_state;
        for (int k = 1; k < kCounts; ++k) t.c[k] += n[k];
        if (++t.c[kRoots] >= 2048) {
            for (int k = 0; k < kCounts; ++k) {
                g_counts[k].fetch_add(t.c[k], std::memory_order_relaxed);
                t.c[k] = 0;
            }
        }
    }
    return r;
}

struct Raise {
    int& v;
    explicit Raise(int& x) : v(x) { ++v; }
    ~Raise() { --v; }
};

template <bool Detail>
__declspec(noinline) uint32_t Verify(void* trigger, void* scope, bool primed) {
    State& t = t_state;
    if (t.vanilla) return g_orig(trigger, scope);
    if (t.depth) return Run<Detail>(trigger, scope, primed);  // inside a tree under comparison
    uint8_t fast = 0;
    uint32_t engine = 0;
    const int first = (int)(++t.turn & 1);  // 0: the loop goes first, 1: the engine
    const uint64_t t0 = __rdtsc();
    uint64_t t1 = t0;
    for (int pass = 0; pass < 2; ++pass) {
        if ((pass ^ first) == 0) {
            Raise r(t.depth);
            fast = (uint8_t)Run<Detail>(trigger, scope, primed);
        } else {
            Raise r(t.vanilla);
            engine = g_orig(trigger, scope);
        }
        if (pass == 0) t1 = __rdtsc();
    }
    t.first_cycles[first] += t1 - t0;
    if (++t.first_trees[first] >= 1024) {
        for (int k = 0; k < 2; ++k) {
            g_first_cycles[k].fetch_add(t.first_cycles[k], std::memory_order_relaxed);
            g_first_trees[k].fetch_add(t.first_trees[k], std::memory_order_relaxed);
            t.first_cycles[k] = t.first_trees[k] = 0;
        }
    }
    g_verify_checks.fetch_add(1, std::memory_order_relaxed);
    if (fast != (uint8_t)engine) {
        const uint64_t k = g_verify_mismatches.fetch_add(1, std::memory_order_relaxed);
        if (k < 20) {
            const Entry* e = Lookup(*(void**)trigger);
            Log("trigger_eval: MISMATCH loop=%u engine=%u, class vtable 0x%llX kind %d flags %d", (unsigned)fast, (unsigned)(uint8_t)engine,
                (unsigned long long)((uintptr_t) * (void**)trigger - g_base), e ? e->kind : -1, e ? e->flags : -1);
        }
    }
    return engine;
}

uint32_t Detour(void* trigger, void* scope) {
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 0 || *g_profiler) return g_orig(trigger, scope);
    const bool primed = _ReturnAddress() == g_context_return;
    if (mode == 1) return Run<false>(trigger, scope, primed);
    if (mode == 2) return Verify<false>(trigger, scope, primed);
    if (mode == (1 | kDetail)) return Run<true>(trigger, scope, primed);
    return Verify<true>(trigger, scope, primed);
}

// ---- the class table, read from the vtables

struct Section {
    uintptr_t lo, hi;
};

bool FindSection(uintptr_t base, const char* name, Section* out) {
    const auto* dos = (const IMAGE_DOS_HEADER*)base;
    const auto* nt = (const IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
        char n[9] = {};
        memcpy(n, s->Name, 8);
        if (!strcmp(n, name)) {
            out->lo = base + s->VirtualAddress;
            out->hi = out->lo + s->Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

// The supported-scope getter of a class: a stub returning a constant. `xor eax, eax; ret`, `mov eax, imm32; ret` or
// `mov rax, imm64; ret`.
bool DecodeMask(const uint8_t* p, uint64_t* mask) {
    if ((p[0] == 0x33 || p[0] == 0x31) && p[1] == 0xC0 && p[2] == 0xC3) {
        *mask = 0;
        return true;
    }
    if (p[0] == 0xB8 && p[5] == 0xC3) {
        uint32_t v;
        memcpy(&v, p + 1, 4);
        *mask = v;
        return true;
    }
    if (p[0] == 0x48 && p[1] == 0xB8 && p[10] == 0xC3) {
        memcpy(mask, p + 2, 8);
        return true;
    }
    return false;
}

// The "any scope" constant of a class: `mov al, 1; ret` or `xor al, al; ret`.
int DecodeBool(const uint8_t* p) {
    if (p[0] == 0xB0 && p[1] == 0x01 && p[2] == 0xC3) return 1;
    if ((p[0] == 0x32 || p[0] == 0x30) && p[1] == 0xC0 && p[2] == 0xC3) return 0;
    return -1;
}

bool BuildTable(uintptr_t base) {
    Section rdata, text;
    if (!FindSection(base, ".rdata", &rdata) || !FindSection(base, ".text", &text)) return false;
    const uintptr_t evaluate = base + sdk::fn::CTrigger_Evaluate, scope_ok = base + sdk::fn::CTrigger_IsScopeOk;
    const uintptr_t context = base + sdk::fn::CContextTrigger_Evaluate;
    const struct {
        uintptr_t body;
        Kind kind;
    } bodies[] = { { base + sdk::fn::CAndTrigger_ActualEvaluate, kAnd },   { base + sdk::fn::COrTrigger_ActualEvaluate, kOr },
                   { base + sdk::fn::CNorTrigger_ActualEvaluate, kNor },   { base + sdk::fn::CNandTrigger_ActualEvaluate, kNand },
                   { base + sdk::fn::CScriptedTrigger_ActualEvaluate, kScripted } };
    const int last = kSlotScopeOk > kSlotMask ? kSlotScopeOk : kSlotMask;
    int by_kind[kBool] = {}, classes = 0, skipped = 0, strict = 0, own = 0;
    const auto in_text = [&](uintptr_t p) { return p >= text.lo && p + 16 <= text.hi; };
    const uintptr_t* const q = (const uintptr_t*)((rdata.lo + 7) & ~(uintptr_t)7);
    const size_t count = (rdata.hi - (uintptr_t)q) / 8;
    for (size_t i = 0; i + last < count; ++i) {
        if (q[i + kSlotScopeOk] != scope_ok) continue;
        const bool own_eval = q[i + kSlotEvaluate] != evaluate;
        const uintptr_t body = q[i + kSlotBody], mask_fn = q[i + kSlotMask], any_fn = q[i + kSlotAnyScope];
        if ((own_eval && q[i + kSlotEvaluate] != context) || !in_text(body) || !in_text(mask_fn) || !in_text(any_fn)) {
            ++skipped;
            continue;
        }
        uint64_t mask = 0;
        const bool has_mask = DecodeMask((const uint8_t*)mask_fn, &mask);
        const int any = DecodeBool((const uint8_t*)any_fn);
        // an abstract class (pure slots) or a getter that computes: left to the engine
        if (any < 0 || (any == 0 && !has_mask)) {
            ++skipped;
            continue;
        }
        Entry e = {};
        e.vt = (uint32_t)((uintptr_t)&q[i] - base);
        e.kind = kLeaf;
        for (const auto& b : bodies)
            if (b.body == body) e.kind = b.kind;
        e.flags = (uint8_t)((any == 1 || mask == 0 ? kNoCheck : 0) | (own_eval ? kOwnEval : 0));
        e.mask = mask;
        if (++classes > (int)kSlots / 2) return false;
        uint32_t h = HashOf(e.vt);
        while (g_table[h].vt) h = (h + 1) & (kSlots - 1);
        g_table[h] = e;
        ++by_kind[e.kind];
        strict += !(e.flags & kNoCheck);
        own += own_eval;
    }
    Log("trigger: %d trigger classes (%d leaf, %d AND, %d OR, %d NOT, %d NAND, %d scripted; %d with a scope check, %d with their own Evaluate), "
        "%d left to the engine",
        classes, by_kind[kLeaf], by_kind[kAnd], by_kind[kOr], by_kind[kNor], by_kind[kNand], by_kind[kScripted], strict, own, skipped);
    // every structural body must be some class's, or the located functions are not what they are taken for
    return classes >= 500 && by_kind[kAnd] >= 2 && by_kind[kOr] >= 1 && by_kind[kNor] >= 1 && by_kind[kNand] >= 1 && by_kind[kScripted] >= 1 &&
           by_kind[kLeaf] >= 400;
}

}  // namespace

// Opinion-only call: definition in RCX, scope in RDX, AL consumed. With
// profiling off the verified wrapper only forwards its tree to Evaluate.
// The AND forwarding thunk is a tail call; this is never a primed scope.
static uint8_t OpinionClause(const void* definition, void* scope) {
    using namespace opinion78;
    Window* const w = window;
    if (!w || !w->allow || !w->valid || w->inClause ||
        uintptr_t(_ReturnAddress()) != g_base + sdk::site::Opinion78_ClauseCall + sdk::rt::Micro_callLength ||
        g_mode.load(std::memory_order_relaxed) != 1 || *g_profiler || !scope || !definition)
        return originalClause(definition, scope);
    void* const tree = At<void*>(definition, sdk::rt::Opinion78_trigger);
    if (!tree || At<uintptr_t>(tree, 0) != g_base + sdk::rt::CAndTrigger_vtable)
        return originalClause(definition, scope);
    return static_cast<uint8_t>(evaluate(w, uintptr_t(tree), uintptr_t(scope), [&](Proof* proof) {
        return proof ? Run<false>(tree, scope, false, proof) : Run<false>(tree, scope, false);
    }));
}

bool Install(uintptr_t base) {
    g_base = base;
    g_profiler = (const uint8_t*)(base + sdk::glob::g_ScriptProfiler);
    g_context_return = (const void*)(base + sdk::site::CContextTrigger_Evaluate_Base + 5);
    bool table = false;
    __try {
        table = BuildTable(base);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        table = false;
    }
    if (!table) {
        Log("trigger: the trigger classes could not be read from the vtables; trigger_eval unavailable");
        return false;
    }
    const LPVOID target = (LPVOID)(base + sdk::fn::CTrigger_Evaluate);
    if (MH_CreateHook(target, (LPVOID)&Detour, (LPVOID*)&g_orig) != MH_OK || perf::EnableHook(target) != MH_OK) {
        Log("trigger: could not hook CTrigger::Evaluate; trigger_eval unavailable");
        return false;
    }
    g_installed = true;
    Log("trigger: hooked CTrigger::Evaluate (trigger_eval)");
    return true;
}

void SetMode(int mode, bool profile) {
    if (!g_installed) return;
    if (mode < 0 || mode > 2) mode = 0;
    const int flags = mode && profile ? mode | kDetail : mode;
    if (g_mode.exchange(flags) != flags) Log("trigger_eval=%d detail=%d", mode, int((flags & kDetail) != 0));
}

bool Installed() { return g_installed; }

std::string Stats(double ms_per_cycle) {
    if (!g_installed) return "trigger_eval=unavailable" + opinion78::VerifyStats();
    const int flags = g_mode.load();
    const int mode = flags & ~kDetail;
    char buf[768];
    int len;
    if (flags & kDetail) {
        uint64_t c[kCounts];
        for (int k = 0; k < kCounts; ++k) c[k] = g_counts[k].load(std::memory_order_relaxed);
        len = snprintf(buf, sizeof buf,
                           "trigger_eval=%d(trees=%llu leaves=%llu structural=%llu scope_changes=%llu valid_asked=%llu valid_given=%llu "
                           "invalid=%llu wrong_scope=%llu unknown=%llu tooltip=%llu deep=%llu",
                           mode, (unsigned long long)c[kRoots], (unsigned long long)c[kLeaves], (unsigned long long)c[kStructural],
                           (unsigned long long)c[kContext], (unsigned long long)c[kValidAsked], (unsigned long long)c[kPrimed],
                           (unsigned long long)c[kInvalid], (unsigned long long)c[kWrongScope], (unsigned long long)c[kUnknown],
                           (unsigned long long)c[kTooltip], (unsigned long long)c[kDeep]);
    } else {
        len = snprintf(buf, sizeof buf, "trigger_eval=%d(detail=off", mode);
    }
    if (mode == 2 || g_verify_checks.load())
        len += snprintf(buf + len, sizeof buf - len, " verified=%llu mismatches=%llu first_run_us loop=%.4f engine=%.4f (%llu / %llu trees)",
                        (unsigned long long)g_verify_checks.load(), (unsigned long long)g_verify_mismatches.load(),
                        g_first_trees[0].load() ? (double)g_first_cycles[0].load() * ms_per_cycle * 1000.0 / (double)g_first_trees[0].load() : 0.0,
                        g_first_trees[1].load() ? (double)g_first_cycles[1].load() * ms_per_cycle * 1000.0 / (double)g_first_trees[1].load() : 0.0,
                        (unsigned long long)g_first_trees[0].load(), (unsigned long long)g_first_trees[1].load());
    snprintf(buf + len, sizeof buf - len, ")");
    return std::string(buf) + opinion78::VerifyStats();
}

}  // namespace perf::trigger
