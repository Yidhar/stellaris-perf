#pragma once
#include <cstdint>

// Inverse ranks, not answers. A candidate has to prove membership against the
// current sorted array. Equal-size edits, generations and slot collisions cannot
// produce a positive hit. An unproven lookup goes back to the engine.
namespace perf::gateway {
struct Ranks {
    static constexpr unsigned capacity = 4096; // scratch budget, not a game limit
    uint16_t rank[capacity];
    const uint32_t* data;
    unsigned count;
    unsigned calls;
    bool indexed;

    void reset() noexcept {
        data = nullptr;
        count = calls = 0;
        indexed = false;
    }

    // Only touched after reset; the backing buffer has static (TLS) lifetime.
    // -1 means use the native comparator. Zero and one are proved answers.
    __forceinline int test(const uint32_t* values, unsigned n, uint32_t key) noexcept {
        if (!n) return 0;
        if (!values || n > capacity) return -1;
        if (n <= 8) {
            // Relays often share a system with a gateway. A tiny relay row
            // must not evict a large index on every other candidate. Use the
            // same unsigned lower bound as the caller, bounded to four probes.
            if (n == 1) return values[0] == key;
            const uint32_t* end = values + n;
            do {
                const unsigned half = n >> 1;
                if (values[half] < key) values += n - half;
                n = half;
            } while (n);
            return values != end && *values <= key;
        }
        if (data != values || count != n) {
            data = values;
            count = n;
            indexed = false;
            calls = 0;
        }
        if (!indexed) {
            // Do not build a whole row for sparse lookups, or when two
            // different sources alternate on a multi-bypass system.
            if (++calls != 5 || !build(values, n)) return -1;
            indexed = true;
        }
        const auto i = rank[key % capacity];
        if (i < n && values[i] == key) return 1;
        // A missing element can be proved only by a live lower-bound gap.
        if (key < values[0] || key > values[n - 1]) return 0;
        if (i && i < n && values[i - 1] < key && key < values[i]) return 0;
        return -1;
    }
private:
    __declspec(noinline) bool build(const uint32_t* values, unsigned n) noexcept {
        uint32_t last = values[0];
        const bool dense = values[n - 1] - last < capacity;
        rank[last % capacity] = 0;
        for (unsigned i = 1; i < n; ++i) {
            uint32_t k = values[i];
            if (k < last) return false;
            // Fill short gaps as well, so absent permissions are cheap to prove.
            if (dense && k - last > 1)
                for (uint32_t j = last + 1; j < k; ++j) rank[j % capacity] = static_cast<uint16_t>(i);
            rank[k % capacity] = static_cast<uint16_t>(i);
            last = k;
        }
        return true;
    }
};
}
