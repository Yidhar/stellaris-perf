#include "perf_pool.hpp"

#include <algorithm>

namespace perf {
namespace {
Pool g_pool;
}

// Half of the logical processors at most, and never more than twelve: the game's own workers are asleep while the main
// thread draws, but the driver's threads are not.
Pool& Threads() {
    if (g_pool.Workers() == 1) {
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        g_pool.Start(std::clamp((int)info.dwNumberOfProcessors / 2, 1, 12) - 1);
    }
    return g_pool;
}
void StopThreads() { g_pool.Stop(); }
}  // namespace perf
