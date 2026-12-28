// Private to perf_micro.cpp. A joined combat-target batch can use the caller
// and the scheduler's existing worker relay. Never suppress the first two
// signals, an explicit broadcast, or a signal belonging to another producer.
namespace wake {
using Builder = P (*)(P,P);
using Publisher = P (*)(P,P,P,U,P,U);
using Signal = void (*)(P,U);
Builder build;
Publisher publish;
Signal signal;
std::atomic<bool> requested{}, failed{};
bool ready;
std::atomic<N> totalBatches{}, totalSaved{};
struct Batch {
    P queue;
    U tasks, issued, saved;
    bool allow;
};
thread_local Batch* posting = nullptr;
thread_local bool inside = false;
thread_local U batches = 0, saved = 0;
constexpr unsigned limit = 2;
constexpr unsigned testedWorkers = 15;

bool matches(P pc,P target) {
    const P p=base+pc;
    return load<B>(p)==sdk::rt::CombatTargets_call_opcode &&
        pc+sdk::rt::CombatTargets_call_size+load<int32_t>(p,sdk::rt::CombatTargets_call_disp)==target;
}

void Notify(P q,U mode) {
    // Fast reject even on a worker: the scheduler calls this same function
    // from all its unrelated loops, including shutdown and the worker relay.
    const P pc=P(_ReturnAddress())-base-sdk::rt::CombatTargets_call_size;
    if(pc!=sdk::site::CombatTargets_NotifyOne && pc!=sdk::site::CombatTargets_NotifyAll)
        return signal(q,mode);
    Batch* const b=posting;
    if(!b)return signal(q,mode);
    if(pc!=sdk::site::CombatTargets_NotifyOne || mode!=sdk::rt::CombatTargets_mode_one ||
       (b->queue && b->queue!=q) || load<U>(q,sdk::rt::CombatTargets_pool_count)!=testedWorkers) {
        b->allow=false;
        return signal(q,mode);
    }
    b->queue=q;
    ++b->issued;
    const bool trim=b->allow && b->issued>limit && b->issued<=b->tasks/2;
    if(trim) ++b->saved;
    else signal(q,mode);
}

P Publish(P scheduler,P closure,P unused,U n,P handles,U pool) {
    Batch b{};
    Batch* const prior=posting;
    const bool candidate=inside && !prior && n>=6 && n<=16 && pool==sdk::rt::CombatTargets_pool &&
        P(_ReturnAddress())==base+sdk::site::CombatTargets_Publish+sdk::rt::CombatTargets_call_size;
    b.tasks=n;
    b.allow=candidate && !failed.load(std::memory_order_relaxed);
    posting=candidate ? &b : nullptr;
    P result=publish(scheduler,closure,unused,n,handles,pool);
    posting=prior;
    if(b.saved) {
        ++batches;
        saved+=b.saved;
        if(b.issued!=n/2){
            failed.store(true,std::memory_order_release);
            state::Note(state::Id::TargetWake, state::Level::Locked, "issued_count");
        }
    }
    return result;
}

P Build(P out,P manager) {
    const bool prior=inside;
    inside=ctx.entered && !prior && requested.load(std::memory_order_relaxed) &&
        P(_ReturnAddress())==base+sdk::site::CombatTargets_Micro+sdk::rt::CombatTargets_call_size;
    if(inside) {
        const P idler=load<P>(base+sdk::glob::g_CurrentInGameIdler);
        inside=idler && load<U>(idler,sdk::rt::CInGameIdler_speed)==5 &&
            !load<B>(idler,sdk::rt::CInGameIdler_paused);
    }
    const P result=build(out,manager);
    inside=prior;
    return result;
}
void Finish() {
    if(batches) {
        totalBatches.fetch_add(batches,std::memory_order_relaxed);
        totalSaved.fetch_add(saved,std::memory_order_relaxed);
        batches=saved=0;
    }
}
bool verify() {
    return fingerprint(sdk::fn::CombatTargets_Build,sdk::rt::CombatTargets_Build_bytes,sdk::rt::CombatTargets_Build_fingerprint) &&
        fingerprint(sdk::fn::CombatTargets_Run,sdk::rt::CombatTargets_Run_bytes,sdk::rt::CombatTargets_Run_fingerprint) &&
        fingerprint(sdk::fn::CombatTargets_AddTasks,sdk::rt::CombatTargets_AddTasks_bytes,sdk::rt::CombatTargets_AddTasks_fingerprint) &&
        fingerprint(sdk::fn::CPdxSignalQueue_Notify,sdk::rt::CPdxSignalQueue_Notify_bytes,sdk::rt::CPdxSignalQueue_Notify_fingerprint) &&
        fingerprint(sdk::fn::CPdxTask_Wait,sdk::rt::CPdxTask_Wait_bytes,sdk::rt::CPdxTask_Wait_fingerprint) &&
        matches(sdk::site::CombatTargets_Micro,sdk::fn::CombatTargets_Build) &&
        matches(sdk::site::CombatTargets_Parallel,sdk::fn::CombatTargets_Run) &&
        matches(sdk::site::CombatTargets_Publish,sdk::fn::CombatTargets_AddTasks) &&
        matches(sdk::site::CombatTargets_NotifyOne,sdk::fn::CPdxSignalQueue_Notify) &&
        matches(sdk::site::CombatTargets_NotifyAll,sdk::fn::CPdxSignalQueue_Notify) &&
        matches(sdk::site::CombatTargets_Wait,sdk::fn::CPdxTask_Wait);
}
// No late installation if the worker pool is unavailable when the plugin starts.
// This check only narrows eligibility; the live queue is checked again at each call.
bool poolReady() {
    __try {
        const P scheduler=load<P>(base+sdk::rt::CombatTargets_scheduler);
        return scheduler && load<U>(scheduler,sdk::rt::CombatTargets_workers)==testedWorkers &&
            load<U>(scheduler+sdk::rt::CombatTargets_group,sdk::rt::CombatTargets_pool_count)==testedWorkers;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void Install(bool parent) {
    if(!requested.load()) { state::Note(state::Id::TargetWake, state::Level::Locked, "not_prepared"); return; }
    if(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)<=8) { state::Note(state::Id::TargetWake, state::Level::Locked, "cpu_le_8"); return; }
    if(!parent || !verify()) {
        failed=true;
        state::Note(state::Id::TargetWake, state::Level::Locked, "dispatch_signature");
        Log("combat_target_wake: unsupported combat dispatch, staying native");
        return;
    }
    if(!poolReady()) {
        state::Note(state::Id::TargetWake, state::Level::Locked, "pool_unready_or_not_15");
        Log("combat_target_wake: normal worker pool unavailable or not 15 workers; staying native");
        return;
    }
    ready=
        hook(sdk::fn::CombatTargets_Build,Build,build) &&
        hook(sdk::fn::CombatTargets_AddTasks,Publish,publish) &&
        hook(sdk::fn::CPdxSignalQueue_Notify,Notify,signal) &&
        EnableHook((void*)(base+sdk::fn::CPdxSignalQueue_Notify))==MH_OK &&
        EnableHook((void*)(base+sdk::fn::CombatTargets_AddTasks))==MH_OK &&
        EnableHook((void*)(base+sdk::fn::CombatTargets_Build))==MH_OK;
    state::Check(state::Id::TargetWake, ready, "hook");
    if(!ready)failed=true;
    Log("combat_target_wake: dispatch, pool and join validation=%d",int(ready));
}
std::string Status() {
    return "combat_target_wake="+std::to_string(int(requested.load() && ready && !failed.load()))+
        "(batches="+std::to_string(totalBatches.load())+" omitted="+std::to_string(totalSaved.load())+
        " rejected="+std::to_string(int(failed.load()))+")";
}
} // namespace wake
