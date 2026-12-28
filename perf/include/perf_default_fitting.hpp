#pragma once
#include "stellaris_sdk.hpp"
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace perf::default_fitting {
using I=uint32_t;
inline std::atomic<I> requested{};
inline std::atomic<bool> failed{};
inline std::atomic<I> workers[64]{};

inline void NoteWorker() {
    static thread_local bool known;
    if (known || !requested.load(std::memory_order_relaxed)) return;
    I id=GetCurrentThreadId();
    for (auto& v:workers) {
        I empty=0;
        if (v.compare_exchange_strong(empty,id) || empty==id) { known=true; return; }
    }
}

// This is an additional veto, not the synchronization primitive. Only dispatch
// at the engine's serial day-update site. The native pool joins every ticket.
inline bool Idle() {
    struct Sample { HANDLE thread; ULONG64 start; };
    Sample list[64];
    unsigned n=0;
    for (auto& v:workers) {
        const I id=v.load();
        if (!id || id==GetCurrentThreadId()) continue;
        HANDLE h=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,id);
        if (!h) continue;
        ULONG64 start;
        if (GetProcessIdOfThread(h)!=GetCurrentProcessId() || !QueryThreadCycleTime(h,&start)) {
            CloseHandle(h); continue;
        }
        list[n++]={h,start};
    }
    if (!n) return false;
    Sleep(1);
    bool ok=true;
    for (I k=0;k<n;++k) {
        ULONG64 current;
        if (!QueryThreadCycleTime(list[k].thread,&current) || current!=list[k].start) ok=false;
        CloseHandle(list[k].thread);
    }
    return ok;
}

// Pure prediction. Only the unmodified serial caller advances the live stream.
inline I Predict(I seed,I cursor) noexcept {
    constexpr I shift=I(sdk::rt::AutoDefault_mixShift);
    I x=seed-cursor*I(sdk::rt::AutoDefault_mix0);
    x=(x^(x>>shift))+I(sdk::rt::AutoDefault_mix1);
    x=(x^(x<<shift))*I(sdk::rt::AutoDefault_mix2);
    x=(x^(x>>shift))*I(sdk::rt::AutoDefault_mix3);
    return (x^(x>>shift))&I(sdk::rt::AutoDefault_mixMask);
}

struct Key {
    I index, actor, owner, flag;
    bool operator==(const Key&) const=default;
};
struct Prediction { Key key; I draws; bool boundary{}; };
constexpr I maxItems=512, retries=3, minWave=6;
inline I End(const Prediction* v,I size,I start) noexcept {
    I end=start+1;
    while (end<size && v[start].key.actor==v[end].key.actor &&
           v[start].key.owner==v[end].key.owner) ++end;
    return end;
}
inline bool Retry(I& used) noexcept {
    if (used==retries) return false;
    ++used;
    return true;
}
} // namespace perf::default_fitting
