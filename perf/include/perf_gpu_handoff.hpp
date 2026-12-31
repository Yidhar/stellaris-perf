#pragma once
#include <atomic>

namespace perf::galaxy {
// The same native presentation thread transfers ownership in both directions.
// This is not the public Recording flag: the lease also spans startup, the
// join, and restoration of the engine's last recorded state.
class ContextGate {
    std::atomic<bool> held{false};
public:
    template<class Park> bool Take(unsigned owner, unsigned me, Park park) noexcept {
        if ((owner && owner != me) || held.exchange(true)) return false;
        park();
        return true;
    }
    bool Available() const noexcept { return !held.load(std::memory_order_acquire); }
    void Return() noexcept { held.store(false, std::memory_order_release); }
};
} // namespace perf::galaxy
