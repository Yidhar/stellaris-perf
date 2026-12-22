#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include "stellaris_sdk.hpp"

namespace perf::gateway::border {
// A mirror for the *country* instantiation, not a generic A* node. All fields
// read by the native materializer are checked against the exported layout.
struct Node {
    void* system;
    Node* prev;
    int64_t cost;
    uint32_t method;
};
static_assert(sizeof(Node) == sdk::rt::AStarNode_stride);
static_assert(offsetof(Node,system) == sdk::rt::AStarNode_system);
static_assert(offsetof(Node,prev) == sdk::rt::AStarNode_prev);
static_assert(offsetof(Node,cost) == sdk::rt::AStarNode_cost);
static_assert(offsetof(Node,method) == sdk::rt::AStarNode_method);

struct Prefix {
    static constexpr unsigned capacity = 4096; // memory budget; larger maps use native searches
    Node nodes[capacity];
    unsigned count;
    void *source, *owner, *cache, *lock;
    void clear() noexcept { count = 0; }
    bool matches(void* a, void* country, void* table, void* guard) const noexcept {
        return count && source == a && owner == country && cache == table && lock == guard;
    }
    // The engine closes a vertex before the sole goal comparison and never
    // relaxes a closed vertex. Never keep an open or tentative predecessor.
    bool take(const void* arr, const uint8_t* state, unsigned n, const void* goal,
              unsigned src, unsigned dst, void* a, void* b, void* country, void* table, void* guard) noexcept {
        clear();
        if (!arr || !state || n > capacity || src >= n || dst >= n || a == b ||
            static_cast<const uint8_t*>(arr)+dst*sizeof(Node) != goal) return false;
        std::memcpy(nodes,arr,n*sizeof(Node));
        for (unsigned i=0;i<n;++i) {
            Node& v = nodes[i];
            if (state[i*sdk::rt::AStarState_stride] != sdk::rt::AStarState_closed) {
                v = {};
                continue;
            }
            if (!v.system) return false;
            if (!v.prev) {
                if (i!=src) return false;
            } else {
                const uintptr_t offset = reinterpret_cast<uintptr_t>(v.prev)-reinterpret_cast<uintptr_t>(arr);
                if (offset>=n*sizeof(Node) || offset%sizeof(Node)) return false;
                const auto j = offset/sizeof(Node);
                if (state[j*sdk::rt::AStarState_stride]!=sdk::rt::AStarState_closed) return false;
                v.prev=&nodes[j];
            }
        }
        if (nodes[src].system!=a || nodes[src].prev || nodes[dst].system!=b) return false;
        source=a; owner=country; cache=table; lock=guard;
        count=n;
        return true;
    }
    Node* lookup(unsigned dst, void* target) noexcept {
        if (dst>=count || nodes[dst].system!=target || !target) return nullptr;
        // Even if a future input violates the acyclic predecessor invariant,
        // do not send a truncated or circular path to the native writer.
        const Node* v=&nodes[dst];
        for (unsigned i=0;i<count && v->system;++i) {
            if (!v->prev) return v->system==source ? &nodes[dst] : nullptr;
            v=v->prev;
        }
        return nullptr;
    }
};

struct Write {
    uint64_t key, cost;
    uint16_t hops;
    bool operator==(const Write&) const = default;
};
constexpr uint64_t pairKey(uint32_t a,uint32_t b) {
    return (uint64_t((std::min)(a,b))<<32) | (std::max)(a,b);
}
// BuildResult appends vertices from goal to source, then enumerates
// all contiguous subpaths, from the source end toward the goal.
template<class Steps>
Write writeOf(const Steps& steps, size_t i, size_t j) {
    return {pairKey(steps[i].system,steps[j].system),
            uint64_t(steps[j].cost)-uint64_t(steps[i].cost),uint16_t(i-j)};
}
template<class Steps>
bool sameWrites(const Steps& a,const Steps& b) {
    if (a.size()!=b.size()) return false;
    for (size_t i=a.size();i-->1;)
        for (size_t j=i;j-->0;)
            if (writeOf(a,i,j)!=writeOf(b,i,j)) return false;
    return true;
}
}  // namespace perf::gateway::border
