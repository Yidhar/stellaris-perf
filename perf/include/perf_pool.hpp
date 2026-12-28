#pragma once
#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <vector>
#pragma comment(lib, "synchronization.lib")

// A few threads of the plugin's own for loops over independent elements. Run() is called by one thread (the game's main
// thread), takes part itself and returns when every chunk is done: nothing of a job outlives the call.
// There is one pool for the whole plugin (Threads()). Its users all run on the game's main thread, one after the other within
// a frame, so they never compete for the cores; the threads sleep in between.
namespace perf {
class Pool {
public:
    using Fn = void (*)(void*, int from, int to, int worker);

    void Start(int threads) {   // besides the caller
        if (!threads_.empty()) return;
        // Keep handle publication non-throwing after CreateThread succeeds.
        if (threads > 0) threads_.reserve(threads);
        stop_ = false;
        for (int i = 0; i < threads; ++i) {
            auto* a = new Arg{this, i + 1};
            HANDLE h = CreateThread(nullptr, 256 << 10, &Main, a, 0, nullptr);
            if (!h) { delete a; break; }
            SetThreadDescription(h, L"stellaris_perf display");
            threads_.push_back(h);
        }
    }
    void Stop() {
        stop_ = true;
        signal_.fetch_add(1);
        WakeByAddressAll(&signal_);
        for (HANDLE h : threads_) WaitForSingleObject(h, INFINITE), CloseHandle(h);
        threads_.clear();
    }
    int Workers() const { return (int)threads_.size() + 1; }

    // false: a chunk raised an exception (a bad pointer); the others were still done
    bool Run(int n, int chunk, Fn fn, void* arg) {
        if (n <= 0) return true;
        const int chunks = (n + chunk - 1) / chunk;
        fn_ = fn, arg_ = arg, n_ = n, chunk_ = chunk;
        fault_.store(false, std::memory_order_relaxed);
        done_.store(0, std::memory_order_relaxed);
        generation_ = (generation_ + 1) & 0xffff;
        next_.store((uint64_t)generation_ << 48 | (uint64_t)chunks << 24, std::memory_order_release);
        if (chunks > 1 && !threads_.empty()) {
            signal_.fetch_add(1, std::memory_order_release);
            if (chunks > (int)threads_.size()) WakeByAddressAll(&signal_);
            else for (int i = 1; i < chunks; ++i) WakeByAddressSingle(&signal_);
        }
        Work(0);
        while (done_.load(std::memory_order_acquire) != chunks) _mm_pause();
        return !fault_.load(std::memory_order_relaxed);
    }
    template <typename F>
    bool For(int n, int chunk, F&& f) {
        return Run(n, chunk, [](void* p, int a, int b, int w) { (*(std::remove_reference_t<F>*)p)(a, b, w); }, &f);
    }

private:
    struct Arg { Pool* pool; int index; };
    static DWORD WINAPI Main(void* p) {
        const Arg a = *(Arg*)p;
        delete (Arg*)p;
        uint32_t seen = 0;
        while (!a.pool->stop_) {
            uint32_t now = a.pool->signal_.load(std::memory_order_acquire);
            if (now == seen) {
                WaitOnAddress(&a.pool->signal_, &seen, sizeof seen, INFINITE);
                continue;
            }
            seen = now;
            a.pool->Work(a.index);
        }
        return 0;
    }
    // A place in next_ is claimed first and the job read afterwards: a claim below the number of chunks, which is part of
    // the same word, means that Run() is still waiting for it.
    void Work(int worker) {
        for (;;) {
            const uint64_t v = next_.load(std::memory_order_acquire);
            if ((v & 0xffffff) >= (v >> 24 & 0xffffff)) return;
            uint64_t expected = v;
            if (!next_.compare_exchange_weak(expected, v + 1, std::memory_order_acq_rel)) continue;
            const int c = (int)(v & 0xffffff), from = c * chunk_;
            Guarded(from, from + chunk_ < n_ ? from + chunk_ : n_, worker);
            done_.fetch_add(1, std::memory_order_release);
        }
    }
    void Guarded(int from, int to, int worker) {
        __try {
            fn_(arg_, from, to, worker);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            fault_.store(true, std::memory_order_relaxed);
        }
    }

    std::vector<HANDLE> threads_;
    volatile bool stop_ = false;
    std::atomic<uint32_t> signal_{0};
    unsigned generation_ = 0;
    alignas(64) std::atomic<uint64_t> next_{0};
    alignas(64) std::atomic<int> done_{0};
    std::atomic<bool> fault_{false};
    Fn fn_ = nullptr;
    void* arg_ = nullptr;
    int n_ = 0, chunk_ = 1;
};

Pool& Threads();      // started by the first call
void StopThreads();   // when nobody uses them any more
}  // namespace perf
