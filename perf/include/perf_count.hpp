#pragma once
// Statistics of hot paths. Each thread adds to a block of its own, so counting is one plain add: no lock prefix, no cache
// line shared between threads. A reader (the plugin's worker thread, every few seconds) sums the blocks. Sums are never
// reset; a reader that wants a difference keeps the previous one.
#include <atomic>
#include <cstdint>
#include <new>

namespace perf {

template <class Tag, int N>
class ThreadCounts {
    struct alignas(64) Block {
        std::atomic<uint64_t> v[N]{};
        Block* next = nullptr;
    };
    static inline constinit std::atomic<Block*> head_{nullptr};
    static inline constinit thread_local Block* mine_ = nullptr;

    __declspec(noinline) static Block* Register() noexcept {
        Block* b = new (std::nothrow) Block;
        if (!b) return nullptr;
        b->next = head_.load(std::memory_order_relaxed);
        while (!head_.compare_exchange_weak(b->next, b, std::memory_order_release, std::memory_order_relaxed)) {
        }
        return mine_ = b;
    }

public:
    // One writer per block: load + store, not a locked read-modify-write.
    static uint64_t Add(int i, uint64_t d = 1) noexcept {
        Block* b = mine_;
        if (!b && !(b = Register())) return 0;
        const uint64_t old=b->v[i].load(std::memory_order_relaxed);
        b->v[i].store(old+d, std::memory_order_relaxed);
        return old;
    }
    static uint64_t Sum(int i) noexcept {
        uint64_t s = 0;
        for (Block* b = head_.load(std::memory_order_acquire); b; b = b->next) s += b->v[i].load(std::memory_order_relaxed);
        return s;
    }
};

// Scalar compatibility wrapper for modules whose published Stats() API still
// expects fetch_add/load. Writers stay on a per-thread block; only the reader
// performs the cross-thread sum.
template<class Tag, int Index, int N = 32>
struct ThreadCounter {
    static inline ThreadCounts<Tag,N> counts{};
    uint64_t fetch_add(uint64_t d, std::memory_order = std::memory_order_relaxed) noexcept {
        return counts.Add(Index,d);
    }
    uint64_t load(std::memory_order = std::memory_order_relaxed) const noexcept { return counts.Sum(Index); }
};

}  // namespace perf
