#include "gateway_index.hpp"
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
    return 0;
}
