#include "gateway_index.hpp"
#include "border_prefix.hpp"
#include "gateway_rows.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <random>
#include <thread>
#include <atomic>
#include <numeric>
#include <vector>

int main() {
    perf::gateway::Ranks m{};
    std::mt19937 rnd(12345);
    unsigned proved = 0, negative = 0, native = 0;
    std::vector<uint32_t> v; v.reserve(m.capacity * 2);
    for (unsigned test = 0; test < 2500; ++test) {
        m.reset();
        v.clear();
        const unsigned n = test < 30 ? test : rnd() % 4200;
        const unsigned high = (rnd() & 255u) << 24;
        for (unsigned i=0;i<n;++i)
            v.push_back((test % 2 ? high : (rnd() & 3u) << 24) | (rnd()%6000));
        std::sort(v.begin(), v.end());
        for (unsigned j = 0; j < 400; ++j) {
            // Keep both backing address and length, but change membership.
            if (j == 200 && n) {
                v[n / 2] ^= 0x1000000u;
                std::sort(v.begin(),v.end());
            }
            uint32_t key = j < 2 ? (j ? UINT32_MAX : 0) :
                n && j%2 ? v[rnd()%n] : high | (rnd()%6000);
            const int a=m.test(v.data(),n,key);
            if (a == -1) { ++native; continue; }
            if ((a != 0)!=std::binary_search(v.begin(),v.end(),key)) return 1;
            ++proved;
            if (!a) ++negative;
        }
    }
    if (!negative || !native || proved < 350000) return 2;
    // Same requests in different schedules, including in-place permission
    // changes, modulo collisions across generations, and fresh search windows.
    std::vector<std::vector<uint32_t>> rows(128);
    for (auto& row : rows) {
        for (unsigned i = 0; i < 1536; ++i)
            if (rnd() % 3) row.push_back(i + ((rnd() % 4) << 24));
        std::sort(row.begin(), row.end());
    }
    std::atomic<int> errors{};
    std::vector<std::thread> workers;
    for (unsigned worker = 0; worker < 8; ++worker) {
        workers.emplace_back([&, worker]() {
            perf::gateway::Ranks index{};
            std::vector<uint32_t> perm(rows.size());
            std::iota(perm.begin(), perm.end(), 0u);
            std::shuffle(perm.begin(), perm.end(), std::mt19937(17u + worker));
            for (auto j : perm) {
                const auto& row = rows[j];
                index.reset();
                for (unsigned i = 0; i < 6144; ++i) {
                    const auto key = i % 1536 + ((i / 1536) << 24);
                    const auto r = index.test(row.data(), static_cast<unsigned>(row.size()), key);
                    const bool expected = std::binary_search(row.begin(), row.end(), key);
                    if (r != -1 && (r != 0) != expected) ++errors;
                }
            }
        });
    }
    for (auto& w : workers) w.join();
    if (errors.load()) return 3;
    puts("gateway rank checks passed");
    printf("proved=%u negative=%u fallback=%u\n",proved,negative,native);
    using namespace perf::gateway::border;
    // The engine chose the right branch in a diamond. The left vertex is
    // tentative (not usable); equal distance does not make it a substitute.
    Prefix saved{};
    int vertex[5]{};
    Node nodes[]={{vertex,nullptr,0,0},{vertex+1,nullptr,8,0},{vertex+2,nullptr,8,1},{vertex+3,nullptr,16,0}};
    nodes[1].prev=nodes[2].prev=nodes;
    nodes[3].prev=nodes+2;
    uint8_t marks[4*sdk::rt::AStarState_stride]{};
    for (int j:{0,2,3}) marks[j*sdk::rt::AStarState_stride]=sdk::rt::AStarState_closed;
    auto take=[&]() {return saved.take(nodes,marks,4,nodes+3,0,3,vertex,vertex+3,vertex,vertex+2,vertex+3);};
    if (!take() || saved.lookup(1,vertex+1) || saved.lookup(4,vertex+4) || saved.lookup(2,vertex+1) ||
        !saved.matches(vertex,vertex,vertex+2,vertex+3) || saved.matches(vertex,vertex+1,vertex+2,vertex+3)) return 4;
    nodes[2].cost=91;
    auto* hit=saved.lookup(3,vertex+3);
    if (!hit || hit->prev==nodes+2 || hit->prev->cost!=8 || hit->prev->method!=1 ||
        hit->prev->prev->system!=vertex || hit->prev->prev->prev) return 5;
    nodes[3].prev=nodes+1;
    if (take() || saved.lookup(3,vertex+3)) return 6;
    nodes[3].prev=nodes+3;
    if (!take() || saved.lookup(3,vertex+3)) return 7;
    saved.clear();
    if (saved.lookup(0,vertex) || saved.take(nodes,marks,Prefix::capacity+1,nodes,0,1,vertex,vertex+1,{}, {}, {})) return 8;
    struct Item { uint32_t system; int64_t cost; };
    std::vector<Item> first{{0x11000014u,16},{0x13000001u,8},{1,0}},second=first;
    if (!sameWrites(first,second) || writeOf(first,2,0)!=Write{0x111000014ULL,16,2}) return 9;
    second[1].system=1;
    if (sameWrites(first,second)) return 10;
    second=first; second[1].cost=6;
    if (sameWrites(first,second)) return 11;
    puts("border prefix, tie, lifetime and cache writes passed");
    using perf::gateway::rows::Best;
    using perf::gateway::rows::Clique;
    Clique group{};
    const uint32_t malformed[]={9,8,7};
    if (group.seed(3,malformed,3) || group.seed(1,nullptr,1)) return 12;
    const uint32_t self[]={4,9,17},dup[]={1,2,2};
    if (group.seed(9,self,3) || group.seed(4,dup,3)) return 13;
    for (unsigned n : {2u,3u,59u,746u}) {
        std::vector<uint32_t> gates(n);
        for (unsigned j=0;j<n;++j) gates[j]=((j%4)<<24)|(17*j+13);
        std::sort(gates.begin(),gates.end());
        for (unsigned i : {0u,n/2,n-1}) {
            auto seed=gates;
            seed.erase(seed.begin()+i);
            if (!group.seed(gates[i],seed.data(),n-1)) return 14;
            for (unsigned j=0;j<n;++j) {
                auto row=gates;
                row.erase(row.begin()+j);
                if (!group.member(gates[j]) || !group.matches(j,row.data(),n-1)) return 15;
                row[(j+1)%(n-1)]^=0x1000000u;
                if (group.matches(j,row.data(),n-1)) return 16;
            }
        }
    }
    Best best{100,4,true};
    if (best.dominates(100,3) || best.dominates(99,6) || !best.dominates(100,4) ||
        !best.dominates(110,1) || Best{}.dominates(100,0)) return 17;
    // If a row is dominated, no strictly better (cost,hops) label is possible,
    // including for the same cost but fewer prior hops after a previous update.
    for (unsigned t=0;t<100000;++t) {
        best={int64_t(rnd()%100),unsigned(rnd()%32),true};
        int64_t d=rnd()%100, w=1+rnd()%100;
        unsigned h=rnd()%32;
        if (best.dominates(d,h) && (d+w<best.distance+w ||
            (d+w==best.distance+w && h+1<best.hops+1))) return 18;
    }
    puts("gateway clique certificates and dominance checks passed");
    return 0;
}
