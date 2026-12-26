// The plugin's threads (perf_pool.hpp): every element exactly once, whatever the sizes; an exception in one piece is
// reported and the others are still done; jobs in quick succession never see each other's data; stopping and starting.
#include "perf_pool.hpp"

#include <cstdio>
#include <random>
#include <vector>

int main() {
    std::mt19937 g(3);
    perf::Pool& pool = perf::Threads();
    unsigned long long jobs = 0, wrong = 0, faults = 0;
    std::vector<int> hits(20000);
    for (int run = 0; run < 60000; ++run) {
        const int n = run % 7 == 0 ? (int)(g() % hits.size()) : (int)(g() % 200), chunk = 1 + (int)(g() % (run % 3 ? 16 : 512));
        const int bad = run % 50 == 0 && n ? (int)(g() % n) : -1;
        for (int i = 0; i < n; ++i) hits[i] = 0;
        const bool ok = pool.For(n, chunk, [&](int from, int to, int worker) {
            if (worker < 0 || worker >= pool.Workers() || from >= to || to > n) RaiseException(0xE0000002, 0, 0, nullptr);
            if (from <= bad && bad < to) RaiseException(0xE0000001, 0, 0, nullptr);
            for (int i = from; i < to; ++i) hits[i] += run + 1;
        });
        ++jobs;
        wrong += ok != (bad < 0);
        faults += !ok;
        for (int i = 0; i < n; ++i) wrong += hits[i] != (bad >= 0 && i / chunk == bad / chunk ? 0 : run + 1);
        if (run % 10000 == 9999) perf::StopThreads(), perf::Threads();
    }
    perf::StopThreads();
    std::vector<int> alone(1000);
    wrong += !pool.For(1000, 10, [&](int from, int to, int) { for (int i = from; i < to; ++i) ++alone[i]; });   // the caller does it all
    for (int v : alone) wrong += v != 1;
    printf("pool: %llu jobs, %llu with an exception, %llu wrong\n", jobs, faults, wrong);
    return wrong != 0;
}
