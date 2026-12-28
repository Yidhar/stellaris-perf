#pragma once
#include "stellaris_sdk.hpp"
// Adapter to the engine synchronous task list. No external thread pool or outstanding tickets.
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace perf::default_tasks {
using U=std::uintptr_t;
using Fn=void (*)(void*, unsigned) noexcept;
struct Stats {
    unsigned nThreads{},mainJobs{},done{},actualLanes{},tid[32]{},jobs[32]{};
    unsigned code{},driver{},workers{},tickets{};
    bool dispatched{};
    // code: 0 ok; 1 arguments; 2 executable/ABI; 3 pool not online;
    // 4 nested or concurrent; 5 incomplete (already joined); 6 unreadable pool.
};
namespace impl {
struct Fingerprint {unsigned rva,size,hash;};
constexpr Fingerprint fp[] = {
    {sdk::fn::AutoDefault_ListOwner,sdk::rt::AutoDefault_ListOwner_bytes,sdk::rt::AutoDefault_ListOwner_hash},
    {sdk::fn::AutoDefault_Dispatch,sdk::rt::AutoDefault_Dispatch_bytes,sdk::rt::AutoDefault_Dispatch_hash},
    {sdk::fn::AutoDefault_Queue,sdk::rt::AutoDefault_Queue_bytes,sdk::rt::AutoDefault_Queue_hash},
    {sdk::fn::AutoDefault_Schedule,sdk::rt::AutoDefault_Schedule_bytes,sdk::rt::AutoDefault_Schedule_hash},
    {sdk::fn::AutoDefault_BuildTaskA,sdk::rt::AutoDefault_BuildTaskA_bytes,sdk::rt::AutoDefault_BuildTaskA_hash},
    {sdk::fn::AutoDefault_BuildTaskB,sdk::rt::AutoDefault_BuildTaskB_bytes,sdk::rt::AutoDefault_BuildTaskB_hash},
    {sdk::fn::AutoDefault_Ticket,sdk::rt::AutoDefault_Ticket_bytes,sdk::rt::AutoDefault_Ticket_hash},
    {sdk::fn::AutoDefault_Assist,sdk::rt::AutoDefault_Assist_bytes,sdk::rt::AutoDefault_Assist_hash},
    {sdk::fn::AutoDefault_Try,sdk::rt::AutoDefault_Try_bytes,sdk::rt::AutoDefault_Try_hash},
    {sdk::fn::CPdxTask_Wait,sdk::rt::CPdxTask_Wait_bytes,sdk::rt::CPdxTask_Wait_fingerprint},
    {sdk::fn::AutoDefault_Release,sdk::rt::AutoDefault_Release_bytes,sdk::rt::AutoDefault_Release_hash},
    {sdk::fn::AutoDefault_Drop,sdk::rt::AutoDefault_Drop_bytes,sdk::rt::AutoDefault_Drop_hash},
};
constexpr U scheduler=sdk::rt::CombatTargets_scheduler, enabled=sdk::glob::AutoDefault_enabled, workerCount=sdk::rt::CombatTargets_workers;
constexpr U entry=sdk::fn::AutoDefault_Dispatch, taskCall=sdk::fn::AutoDefault_Ticket, taskSlot=sdk::vt::AutoDefault_taskTable+sizeof(U)*sdk::vt::AutoDefault_Execute;
template<class T> inline T read(U p) noexcept {
    T v;std::memcpy(&v,reinterpret_cast<const void*>(p),sizeof(v));return v;
}
inline bool preflight(U base) noexcept {
    if(!base || read<unsigned short>(base)!=0x5a4d)return false;
    const auto nt=base+read<unsigned>(base+0x3c);
    if(read<unsigned>(nt)!=0x4550 || read<unsigned short>(nt+4)!=0x8664 ||
       read<unsigned>(nt+8)!=sdk::kExeTimestamp || read<unsigned>(nt+0x50)!=sdk::rt::AutoDefault_imageSize ||
       read<U>(base+taskSlot)!=base+taskCall)return false;
    for(const auto& f:fp) {
        unsigned hash=2166136261u;
        const auto* code=reinterpret_cast<const unsigned char*>(base+f.rva);
        for(unsigned j=0;j<f.size;j++)hash=(hash^code[j])*16777619u;
        if(hash!=f.hash)return false;
    }
    return true;
}
inline U online(U base, Stats& out) noexcept {
    out.code=3;
    __try {
        if(!read<unsigned char>(base+enabled))return 0;
        const auto s=read<U>(base+scheduler);
        if(!s)return 0;
        out.workers=read<unsigned>(s+workerCount);
        if(out.workers>256){out.code=2;return 0;}
        if(!out.workers)return 0;
        out.code=0;
        return s;
    } __except(EXCEPTION_EXECUTE_HANDLER){out.code=6;return 0;}
}
struct Descriptor {U scheduler;int priority,first,stop,tasks,chunk,job;};
struct State;
struct Item;
using Ticket=void (*)(Item*) noexcept;
struct Item {
    const Ticket* slots;
    State* state;
    unsigned char padding[sdk::rt::AutoDefault_enabledField-2*sizeof(void*)];
    unsigned char use;
};
struct List {U unused;Item** items;};
using Dispatch=void(*)(const Descriptor*,List**,U,U);
static_assert(sizeof(void*)==8 && sizeof(Descriptor)==sdk::rt::AutoDefault_descriptorSize &&
              offsetof(Descriptor,priority)==sdk::rt::AutoDefault_descriptorPriority &&
              offsetof(Descriptor,first)==sdk::rt::AutoDefault_descriptorFirst &&
              offsetof(Descriptor,stop)==sdk::rt::AutoDefault_descriptorEnd &&
              offsetof(Descriptor,tasks)==sdk::rt::CPdxParallelForDescriptor_tasks &&
              offsetof(Descriptor,chunk)==sdk::rt::CPdxParallelForDescriptor_chunk &&
              offsetof(Descriptor,job)==sdk::rt::AutoDefault_descriptorJob &&
              offsetof(List,items)==sdk::rt::AutoDefault_items &&
              offsetof(Item,use)==sdk::rt::AutoDefault_enabledField);
struct Thread {
    std::atomic<unsigned> id{};
    unsigned count{};
    unsigned char padding[56]{};
};
struct State {
    Fn fn{};
    void* user{};
    unsigned n{},driver{};
    bool reverse{};
    std::atomic<unsigned> next{1},tickets{},publish{};
    Thread owners[32]{};
    // Workers and main never share an owner slot. Reserve ordinal 0 for
    // the driver instead of blocking workers at a start barrier.
    void drain() noexcept {
        const unsigned me=GetCurrentThreadId();
        unsigned who=0;
        if(me!=driver){
            for(who=1;who!=32;++who){
                unsigned old=0;
                if(owners[who].id.compare_exchange_strong(old,me,std::memory_order_relaxed)||old==me)break;
            }
            if(who==32)return;
        }
        Thread& th=owners[who];
        while(true){
            const unsigned ordinal=(who==0 && !th.count)?0:next.fetch_add(1,std::memory_order_relaxed);
            if(ordinal>=n)break;
            fn(user,reverse?(n-1-ordinal):ordinal);
            ++th.count;
        }
    }
};
inline void execute(Item* item) noexcept {
    auto* s=item->state;
    if(!s->publish.load(std::memory_order_acquire))return;
    s->drain();
    s->tickets.fetch_add(1,std::memory_order_acq_rel);
}
inline std::atomic_flag busy=ATOMIC_FLAG_INIT;
inline U acquire(U base, Stats& out) noexcept {
    const U pool=online(base,out);
    if(!pool)return 0;
    if(busy.test_and_set(std::memory_order_acquire)){out.code=4;return 0;}
    return pool;
}
// Each item is a lane ticket, not a game object. RCX points at Item.
// Native loops read the enabled flag and the execute slot.
inline bool dispatch(Dispatch native,U sched,unsigned n,unsigned lanes,bool rev,void* user,Fn fn,Stats& out) noexcept {
    State s{};
    s.fn=fn;s.user=user;s.n=n;s.driver=out.driver;s.reverse=rev;
    s.owners[0].id.store(s.driver,std::memory_order_relaxed);
    static_assert(sdk::vt::AutoDefault_Execute==2);
    static constexpr Ticket slots[]={nullptr,nullptr,execute};
    Item work{};work.slots=slots;work.state=&s;work.use=1;
    Item* items[32]{};
    for(unsigned i=0;i<lanes;++i)items[i]=&work;
    List l{0,items};List* p=&l;
    const Descriptor d{sched,sdk::rt::AutoDefault_priority,0,int(lanes),int(lanes),1,sdk::rt::AutoDefault_job};
    out.actualLanes=lanes;
    s.publish.store(1,std::memory_order_release);
    // Steal, try, wait on every task, then release.
    // No SEH that could exit this native call prematurely. All per-job failures
    // must be handled by fn, without yielding or throwing across the scheduler.
    out.dispatched=true;
    native(&d,&p,sched,0);
    out.tickets=s.tickets.load(std::memory_order_acquire);
    // A small batch can have all of its visible tickets taken before the
    // main thread starts stealing. In that case only its reserved job remains.
    if(out.tickets==lanes && !s.owners[0].count)s.drain();
    out.mainJobs=s.owners[0].count;
    for(auto& th:s.owners)if(th.count){
        auto i=out.nThreads++;
        out.tid[i]=th.id.load(std::memory_order_relaxed);
        out.jobs[i]=th.count;
        out.done+=th.count;
    }
    if(out.tickets!=lanes || out.done!=n || !out.mainJobs){out.code=5;return false;}
    return true;
}
} // namespace impl
inline bool ready(U base) noexcept {
    __try {return impl::preflight(base);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline bool run(U base,unsigned n,unsigned lanes,bool reverse,void* user,Fn fn,Stats& out) noexcept {
    out={};out.driver=GetCurrentThreadId();
    if(!fn||!n||n>(1u<<20)||!lanes||lanes>32){out.code=1;return false;}
    if(!ready(base)){out.code=2;return false;}
    const auto pool=impl::acquire(base,out);
    if(!pool)return false;
    if(lanes>out.workers+1)lanes=out.workers+1;
    if(lanes>n)lanes=n;
    const bool ok=impl::dispatch(reinterpret_cast<impl::Dispatch>(base+impl::entry),pool,n,lanes,reverse,user,fn,out);
    impl::busy.clear(std::memory_order_release);
    return ok;
}
} // namespace perf::default_tasks
