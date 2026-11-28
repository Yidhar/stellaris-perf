#pragma once
// Enabling hooks in one go. Each MH_EnableHook suspends every thread of the game, reads their contexts and resumes them;
// while the game starts (dozens of busy threads) that is about 0.3 s per hook, so enabling the plugin's forty hooks one by
// one took 9 to 17 s, during the game's own start. perf::Install sets t_hook_batch on its thread: the modules' install
// code then only queues its hooks, and Install applies them all with one MH_ApplyQueued (one suspension) at its end.
// Anywhere else (another thread, or after Install: the runtime switches) the hook is enabled at once, as before.
#include "MinHook.h"

namespace perf {

inline thread_local bool t_hook_batch = false;
inline thread_local int t_hook_queued = 0;

inline MH_STATUS EnableHook(void* target) {
    if (t_hook_batch) {
        const MH_STATUS s = MH_QueueEnableHook(target);
        if (s == MH_OK) ++t_hook_queued;
        return s;
    }
    return MH_EnableHook(target);
}

}  // namespace perf
