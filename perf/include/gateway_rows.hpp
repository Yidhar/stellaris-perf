#pragma once
#include <cstdint>
#include <cstring>
#include <algorithm>

namespace perf::gateway::rows {
using Id=uint32_t;
struct Clique {
    // The correctness proof never relies on a hash or on the number of gates.
    // This bound is a TLS scratch budget, not an upper bound on the game's galaxy.
    static constexpr unsigned limit=4096;
    Id ids[limit];
    unsigned size;
    bool seed(Id self,const Id* row,unsigned n) noexcept {
        size=0;
        if (!n || n>=limit || !row) return false;
        unsigned j=0;
        for (unsigned i=0;i<n;++i) {
            if (row[i]==self || (i && row[i-1]>=row[i])) return false;
            if (j==i && self<row[i]) ids[j++]=self;
            ids[j++]=row[i];
        }
        if (j==n) ids[j++]=self;
        size=j;
        return true;
    }
    bool matches(unsigned at,const Id* row,unsigned n) const noexcept {
        if (!row || !size || at>=size || n!=size-1) return false;
        // Each active row is the same ordered array minus exactly its own ID.
        return (!at || !memcmp(ids,row,at*sizeof(Id))) &&
               (n==at || !memcmp(ids+at+1,row+at,(n-at)*sizeof(Id)));
    }
    bool member(Id id) const noexcept {
        return std::binary_search(ids,ids+size,id);
    }
};
struct Best {
    int64_t distance;
    unsigned hops;
    bool ready;
    bool dominates(int64_t g,unsigned h) const noexcept {
        return ready && (g>distance || (g==distance && h>=hops));
    }
};
}  // namespace perf::gateway::rows
