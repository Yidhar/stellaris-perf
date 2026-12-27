#pragma once
#include <cstdint>
namespace perf::availability {

// Same component -> same bucket as the per-fitting weight table. There is
// no stable dense component number. Build checks run outside Candidates
// too, and changing the weight scope must not invalidate an owner key.
inline constexpr unsigned buckets=8192;
inline unsigned index(uintptr_t component) {
    return unsigned(((component >> 4)*UINT64_C(11400714819323198485))>>51);
}
struct Key {
    uintptr_t component, country;
    uint64_t generation;
    uint32_t owner;
};
struct Entry {
    uintptr_t component, country;
    uint64_t generation;
    uint32_t owner;
    bool answer;
    bool matches(const Key& k) const {
        return generation==k.generation && component==k.component &&
               country==k.country && owner==k.owner;
    }
    void store(const Key& k,bool value) {
        *this={k.component,k.country,k.generation,k.owner,value};
    }
};
struct Bucket {
    Entry way[2];
    Entry* probe(const Key& k,bool& hit) {
        if(way[0].matches(k)){hit=true;return &way[0];}
        if(way[1].matches(k)){hit=true;return &way[1];}
        hit=false;
        // Evict only on a real miss, never use a bucket number as identity.
        return &way[way[0].generation==k.generation ? 1:0];
    }
};
static_assert(sizeof(Bucket)==64);
} // namespace perf::availability
