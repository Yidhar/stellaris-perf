#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace perf::scene {

// One game thread (Present(TEST)) and one scene thread (Draw). Keep the
// actual mutex across each call, including Present1. Only a *blocking*
// request reserves the next turn; a failed poll must not stall a picture.
class Picture {
    std::mutex mutex_;
    std::condition_variable resume_;
    std::atomic<bool> wanted_{false};
#ifdef PERF_TEST_FAULTS
    std::atomic<bool> legacy_{false};
public:
    void Legacy(bool old) { legacy_ = old; }
#endif

public:
    bool try_lock() { return mutex_.try_lock(); }
    void lock() {
#ifdef PERF_TEST_FAULTS
        if (legacy_) return mutex_.lock();
#endif
        wanted_ = true;  // before joining the race for the unfair mutex
        mutex_.lock();
    }
    void unlock() {
        // Only the game thread sets or clears wanted_. Clear under the
        // mutex so Draw cannot miss the wake, including a hook's Loose.
        const bool wake = wanted_;
        if (wake) wanted_ = false;
        mutex_.unlock();
        if (wake) resume_.notify_one();
    }

    class Draw {
        std::unique_lock<std::mutex> hold_;
    public:
        explicit Draw(Picture& p) : hold_(p.mutex_) {
            // If we beat the waiter to the mutex, give it straight back.
            p.resume_.wait(hold_, [&] { return !p.wanted_; });
        }
    };
};

}  // namespace perf::scene
