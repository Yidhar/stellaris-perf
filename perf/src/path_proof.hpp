#pragma once
#include <cstdint>

// Reverse closure uses only incoming candidates. A true edge rejection is
// a one-sided exclusion, never evidence that some other edge is usable.
namespace perf::path_proof {
enum Result : unsigned { Closed, Source, Network, NodeBudget, EdgeBudget, Unknown };
// A missing entry is never permission to reject, or to run a cold script.
template<class Test>
bool mayLink(unsigned a,unsigned b,unsigned count,Test both,bool& unknown) {
    if (a>=count || b>=count) { unknown=true;return true; }
    return both();
}
struct Proof {
    static constexpr unsigned maxNodes=256,maxEdges=1024;
    unsigned count{},visited{},edges{};
    uint16_t nodes[maxNodes]{};
    template<class Graph,class Target,class Lane>
    Result prove(const Graph& g,unsigned from,unsigned to,Target target,Lane lane) noexcept {
        count=visited=edges=0;
        if (from>=g.n || to>=g.n || from==to) return Unknown;
        uint64_t seen[(Graph::limit+63)/64]{};
        seen[to/64]|=uint64_t(1)<<(to%64);
        nodes[count++]=uint16_t(to);
        while (visited<count) {
            const unsigned v=nodes[visited++];
            // This exact destination gate lies on *every* incoming edge,
            // including bypasses. Do not invent a TLS ordinal for a bypass.
            const int gate=target(v);
            if (gate==2) continue;
            if (gate!=0) return Unknown;
            const auto& dest=g.nodes[v];
            if (dest.bypass) return Network;
            for (unsigned p=dest.head;p;p=g.edges[p].next) {
                if (edges>=maxEdges) return EdgeBudget;
                ++edges;
                const auto& e=g.edges[p];
                const unsigned u=e.from;
                if (u>=g.n) return Unknown;
                const auto bit=uint64_t(1)<<(u%64);
                if (seen[u/64]&bit) continue;
                const int code=lane(u,v,e.ordinal);
                if (code==1 || code==2) continue;
                if (code!=0) return Unknown;
                if (u==from) return Source;
                if (count>=maxNodes) return NodeBudget;
                seen[u/64]|=bit;
                nodes[count++]=uint16_t(u);
            }
        }
        return Closed;
    }
};
} // namespace perf::path_proof
