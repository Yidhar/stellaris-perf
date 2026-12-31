#ifndef PERF_TEST_FAULTS
#define PERF_TEST_FAULTS
#endif
#include "perf_picture.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <semaphore>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using perf::scene::Picture;
using Clock = std::chrono::steady_clock;

static void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "picture: %s\n", what);
        std::abort();
    }
}

// Sleep under the lock like Present1. No spinning, no system timer changes.
struct Hold {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    ~Hold() { if (timer) CloseHandle(timer); }
    void operator()(int us) {
        LARGE_INTEGER due{};
        due.QuadPart = -10LL * us;
        Check(timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) &&
              WaitForSingleObject(timer, 5000) == WAIT_OBJECT_0, "hold timer");
    }
};

static double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

// Model a hook re-entering Tell, then waiting for a partial replay through
// Loose. A failed nonblocking poll must not prevent the *next* replay.
struct Hook {
    Picture& picture;
    bool mine = false;
    struct Loose {
        Hook& r;
        const bool had;
        explicit Loose(Hook& r) : r(r), had(r.mine) { if (had) r.mine = false, r.picture.unlock(); }
        ~Loose() { if (had) r.picture.lock(), r.mine = true; }
    };
    template<class F> void Tell(F test) {
        if (mine) return test();
        picture.lock();
        mine = true;
        test();
        mine = false;
        picture.unlock();
    }
};

static void Reenter(Picture& p) {
    Hook main{p};
    main.Tell([&] {
        main.Tell([&] {
            std::binary_semaphore drawing(0), next(0);
            std::thread worker([&] {
                {
                    Picture::Draw g(p);
                    drawing.release();
                    next.acquire();
                }
                Picture::Draw g(p);
                drawing.release();
            });
            Hook::Loose loose(main);
            Check(!main.mine && drawing.try_acquire_for(std::chrono::seconds(2)), "Loose did not yield");
            Check(!p.try_lock(), "poll overlapped partial replay");
            next.release();
            Check(drawing.try_acquire_for(std::chrono::seconds(2)), "poll stranded the worker");
            worker.join();
        });
        Check(main.mine, "nested Tell lost the outer lock");
    });
    Check(!main.mine && p.try_lock(), "outer Tell did not unlock");
    p.unlock();
    std::puts("nested Tell / Loose / failed poll: ok");
}

// Race a continuously drawing worker. Bound the *old* lock's starvation by
// cutting off the stream after 'limit' pictures. A capped wait is a lower bound.
static void Race(Picture& p, bool old, int us, int hz, int n, int limit) {
    p.Legacy(old);
    Hold hold;
    std::vector<double> waits;
    double total = 0, maxExtra = 0, maxFirst = 0;
    int overtaken = 0, capped = 0, late = 0;
    for (int j = 0; j < n; ++j) {
        std::binary_semaphore drawing(0), requested(0);
        std::atomic<bool> done{false}, busy{false};
        Clock::time_point firstEnd;
        int draws = 0;
        std::thread worker([&] {
            for (int i = 0; i < limit && !done; ++i) {
                Picture::Draw g(p);
                if (done) break;
                Check(!busy.exchange(true), "overlap in Draw");
                ++draws;
                if (!i) {
                    drawing.release();
                    requested.acquire();
                }
                hold(us);
                busy = false;
                if (!i) firstEnd = Clock::now();
            }
        });
        drawing.acquire();
        Check(!p.try_lock(), "Tell(false) must not draw during Present1");
        const auto from = Clock::now();
        requested.release();
        p.lock();
        const auto to = Clock::now();
        Check(!busy.exchange(true), "overlap in Present(TEST)");
        done = true;
        busy = false;
        p.unlock();
        worker.join();

        waits.push_back(Ms(to - from));
        total += waits.back();
        maxFirst = std::max(maxFirst, Ms(firstEnd - from));
        maxExtra = std::max(maxExtra, Ms(to - firstEnd));
        overtaken += draws > 1;
        capped += draws == limit;
        late += Ms(to - firstEnd) > 1000. / hz;
    }
    std::sort(waits.begin(), waits.end());
    std::printf("%s hold_us=%d hz=%d n=%d cap=%d capped=%d overtaken=%d over_budget=%d "
                "ms: mean=%.3f p95=%.3f max=%.3f max_first=%.3f max_extra=%.3f\n",
                old ? "legacy" : "new", us, hz, n, limit, capped, overtaken, late,
                total / n, waits[n - 1 - n / 20], waits.back(), maxFirst, maxExtra);
    Check(old || !late, "wait exceeded current picture plus one refresh");
}

int main(int argc, char** argv) {
    const int us = argc > 1 ? std::atoi(argv[1]) : 2000;
    const int hz = argc > 2 ? std::atoi(argv[2]) : 60;
    const int n = argc > 3 ? std::atoi(argv[3]) : 12;
    const int cap = argc > 4 ? std::atoi(argv[4]) : 32;
    Check(argc <= 5 && us > 0 && us <= 1000000 && hz > 0 && n > 0 && cap > 1,
          "usage: picture_test [hold_us [refresh_hz [samples [max_pictures]]]]");
    Picture p;
    if (argc > 1) Race(p, true, us, hz, n, cap);
    Race(p, false, us, hz, n, cap);
    Reenter(p);
}
