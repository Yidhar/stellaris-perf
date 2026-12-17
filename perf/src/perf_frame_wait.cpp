#include "perf_frame_wait.hpp"
#include "perf_phase.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <windows.h>
#include <intrin.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

namespace perf::frame_wait {
namespace {

// Single producer, only the tick thread. Do not take a lock, log or allocate inside the frame.
struct Record {
    uint64_t begin, end, a, b, c, d, e, f;
    char kind;
};
constexpr uint32_t kCapacity = 65536;
std::unique_ptr<Record[]> g_ring;
std::atomic<uint32_t> g_read{0}, g_written{0}, g_lost{0};
uintptr_t g_base;
uint32_t g_image_size;
FILE* g_file;
uint64_t g_us;
bool g_drawing;
uint32_t g_site, g_parent, g_grandparent;
int g_phase;
LARGE_INTEGER g_frame_qpc;

void Emit(char kind, uint64_t start, uint64_t end, uint64_t a, uint64_t b = 0, uint64_t c = 0,
          uint64_t d = 0, uint64_t e = 0, uint64_t f = 0) {
    const uint32_t w = g_written.load(std::memory_order_relaxed);
    if (w - g_read.load(std::memory_order_acquire) >= kCapacity) {
        g_lost.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_ring[w % kCapacity] = {start, end, a, b, c, d, e, f, kind};
    g_written.store(w + 1, std::memory_order_release);
}

uint32_t Rva(const void* address) {
    const auto off = reinterpret_cast<uintptr_t>(address) - g_base;
    return off < g_image_size ? static_cast<uint32_t>(off) : 0;
}

// A burst is repeated *consecutive* visits to one refresh test. Exclude chunk callbacks,
// even those which did not draw. A burst stops at a draw, a blocking join, another site,
// a day boundary or a gap above 50 us. Only loop sites confirmed by the offline
// disassembly are idle candidates. The two tighter cutoffs help quantify sensitivity
// to preemption. This estimates poll time, not the duration of the parallel-for.
struct Burst {
    uint64_t first, last, short_sum, mid_sum;
    uint32_t site, calls;
};
Burst g_burst{};

void FinishBurst() {
    const Burst& b = g_burst;
    if (b.calls >= 2) Emit('P', b.first, b.last, b.site, b.calls, b.short_sum, b.mid_sum);
    g_burst.calls = 0;
}

using WaitFn = void (*)(void*);
WaitFn g_wait;
void* g_target;
bool g_hooked;

void Wait(void* handle) {
    if (!enabled.load(std::memory_order_relaxed) || !OnTickThread() || g_drawing)
        return g_wait(handle);
    // A non-rendering wait. Skip empty and already complete handles. Never spin here ourselves.
    const auto* task = *reinterpret_cast<const uint8_t* const*>(static_cast<const uint8_t*>(handle) + sdk::rt::CPdxTaskHandle_task);
    if (!task) return g_wait(handle);
    const unsigned state = *reinterpret_cast<const volatile uint8_t*>(task + sdk::rt::CPdxTask_state);
    if (state - unsigned(sdk::rt::CPdxTask_first_terminal) <= 1) return g_wait(handle);
    FinishBurst();
    const uint64_t start = __rdtsc();
    g_wait(handle);
    Emit('J', start, __rdtsc(), Rva(_ReturnAddress()), state, phase::CurrentPhase() + 1);
}

}  // namespace

void Install(uintptr_t base) {
    g_base = base;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    g_image_size = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew)->OptionalHeader.SizeOfImage;
    auto* p = reinterpret_cast<uint8_t*>(base + sdk::fn::CPdxTask_Wait);
    if (memcmp(p, "\x40\x53\x48\x83\xec\x20\x48\x8b\x59", 9) || p[9] != sdk::rt::CPdxTaskHandle_task ||
        memcmp(p + 10, "\x48\x85\xdb\x74", 4) || memcmp(p + 15, "\x0f\xb6\x43", 3) ||
        p[18] != sdk::rt::CPdxTask_state || p[19] != 0x3c || p[20] != sdk::rt::CPdxTask_first_terminal ||
        MH_CreateHook(p, (void*)&Wait, (void**)&g_wait) != MH_OK) {
        Log("frame_wait_profile unavailable: task wait entry or hook mismatch");
        return;
    }
    g_target = p;
}

void Apply(bool on, double ms_per_cycle) {
    if (!g_target || on == enabled.load()) return;
    if (!on) {
        enabled.store(false);
        if (g_hooked && MH_DisableHook(g_target) == MH_OK) g_hooked = false;
        Publish();
        return;
    }
    if (!g_file) {
        const auto dir = LogDirectory();
        if (dir.empty() || ms_per_cycle <= 0) return;
        g_file = _wfopen((dir + L"\\stellaris_perf_waits.csv").c_str(), L"w");
        if (!g_file) {
            Log("frame_wait_profile: cannot open waits CSV");
            return;
        }
        g_ring.reset(new Record[kCapacity]);
        g_us = static_cast<uint64_t>(0.001 / ms_per_cycle + 0.5);
        fprintf(g_file, "kind,begin,end,a,b,c,d,e,f\n");
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        fprintf(g_file, "H,0,0,%llu,%llu,%llu,%llu,%llu,0\n", (unsigned long long)(1000.0 / ms_per_cycle),
                (unsigned long long)sdk::site::UpdateAIParallel_Poll + 5,
                (unsigned long long)sdk::site::CShipUpdateParallelFunc_Poll + 5,
                (unsigned long long)sdk::site::ParallelFor_ChunkPoll + 5, (unsigned long long)freq.QuadPart);
    }
    if (!g_hooked && MH_EnableHook(g_target) != MH_OK) {
        Log("frame_wait_profile: could not enable task wait timer");
        return;
    }
    g_hooked = true;
    enabled.store(true, std::memory_order_release);
    Log("frame_wait_profile: recording frame sites, poll bursts and joins");
}

void Poll(const void* ret) {
    if (!OnTickThread() || g_drawing) return;
    const uint32_t site = Rva(ret);
    Burst& b = g_burst;
    if (!site || site == sdk::site::ParallelFor_ChunkPoll + 5) {
        if (b.calls) FinishBurst();
        return;
    }
    const uint64_t now = __rdtsc();
    const uint64_t gap = now - b.last;
    if (b.calls && site == b.site && gap <= 50 * g_us) {
        if (gap <= 2 * g_us) b.short_sum += gap;
        if (gap <= 10 * g_us) b.mid_sum += gap;
        b.last = now;
        ++b.calls;
    } else {
        FinishBurst();
        b = {now, now, 0, 0, site, 1};
    }
}

uint64_t OpenFrame(const void* ret) {
    if (!OnTickThread() || g_drawing) return 0;
    FinishBurst();
    g_drawing = true;
    g_site = Rva(ret);
    g_phase = phase::CurrentPhase(1);
    // A shared after-chunk helper serves many different loops. The immediate return
    // address alone would label a frame in a ship task as a generic wait.
    g_parent = g_grandparent = 0;
    void* stack[8];
    const auto n = CaptureStackBackTrace(0, 8, stack, nullptr);
    for (unsigned i = 0; i + 1 < n; ++i) {
        if (stack[i] != ret) continue;
        g_parent = Rva(stack[i + 1]);
        if (i + 2 < n) g_grandparent = Rva(stack[i + 2]);
        break;
    }
    QueryPerformanceCounter(&g_frame_qpc);
    return __rdtsc();
}

void CloseFrame(uint64_t start) {
    const uint64_t end = __rdtsc();
    LARGE_INTEGER stop;
    QueryPerformanceCounter(&stop);
    Emit('F', start, end, g_site, g_parent, g_grandparent, g_phase + 1, g_frame_qpc.QuadPart, stop.QuadPart);
    g_drawing = false;
}

void Day(uint64_t start, uint64_t end, uint32_t day, int ticks) {
    FinishBurst();
    Emit('D', start, end, day, ticks);
}

// Called only after the original join. Existing per-country samples include the main
// thread too; retain both timelines, not a sum divided by the processor count.
void Countries(uint64_t start, uint64_t end, int n, const uint64_t* begins, const uint64_t* costs, const uint32_t* tids) {
    if (!OnTickThread() || g_drawing) return;
    const DWORD main = GetCurrentThreadId();
    FinishBurst();
    Emit('A', start, end, main, n);
    for (int i = 0; i < n; ++i) {
        if (tids[i]) Emit('C', begins[i], begins[i] + costs[i], tids[i], i);
    }
}

void Publish() {
    if (!g_file) return;
    const uint32_t stop = g_written.load(std::memory_order_acquire);
    uint32_t r = g_read.load(std::memory_order_relaxed);
    for (; r != stop; ++r) {
        const auto& v = g_ring[r % kCapacity];
        fprintf(g_file, "%c,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n", v.kind, v.begin, v.end, v.a, v.b, v.c, v.d, v.e, v.f);
    }
    g_read.store(r, std::memory_order_release);
    fflush(g_file);
}

void Shutdown() {
    enabled.store(false);
    if (!g_file) return;
    Publish();
    Log("frame_wait_profile: dropped=%u", g_lost.load());
    fclose(g_file);
    g_file = nullptr;
}

}  // namespace perf::frame_wait
