#pragma once
#include <cstdint>

// One owner, one budget per resource generation. Timestamps in monotonic ms.
// No sleeps, waits, callbacks or allocations. The caller must still classify
// permanent errors and must never replay already submitted work.
namespace perf::resource {
class Retry {
    uint64_t next_{};
    unsigned n_{};
    bool schedule(uint64_t now, unsigned a, unsigned b, unsigned c) noexcept {
        if (n_ >= 4) return false;
        if (++n_ == 4) {
            next_ = UINT64_MAX;
            return false;
        }
        auto delay = n_ == 1 ? a : n_ == 2 ? b : c;
        next_ = now > UINT64_MAX - delay ? UINT64_MAX : now + delay;
        return true;
    }
public:
    bool due(uint64_t now) const noexcept { return n_ < 4 && now >= next_; }
    bool fail(uint64_t now) noexcept { return schedule(now, 2000, 8000, 30000); }
    bool shaderFail(uint64_t now) noexcept { return schedule(now, 5000, 20000, 60000); }
    void reset() noexcept { n_ = 0; next_ = 0; }
    bool exhausted() const noexcept { return n_ >= 4; }
    unsigned failures() const noexcept { return n_; }
    uint64_t until() const noexcept { return next_; }
};
} // namespace perf::resource
