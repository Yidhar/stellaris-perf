#include "perf_state.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <atomic>
#include <cstdio>

namespace perf::modifier_scan_simd {
extern "C" {
    std::atomic<int> ModifierScanMode{0};
    void *ModifierScanHit0, *ModifierScanHit1, *ModifierScanMiss0, *ModifierScanMiss1;
    void *ModifierScanBack0, *ModifierScanBack1, *ModifierScanTop0, *ModifierScanTop1;
    void ModifierScanNext0(), ModifierScanNext1(), ModifierScanFirst0(), ModifierScanFirst1();
    int ModifierScanScalar0(const int*, int, int), ModifierScanScalar1(const int*, int, int);
    int ModifierScanCandidate0(const int*, int, int), ModifierScanCandidate1(const int*, int, int);
}
static_assert(sizeof(ModifierScanMode) == 4 && std::atomic<int>::is_always_lock_free);

namespace {
uintptr_t base = 0;
std::atomic<bool> ready{false};
constexpr auto relaxed = std::memory_order_relaxed;
using Lookup = int (*)(const int*, int, int);
constexpr Lookup scalar[] = {ModifierScanScalar0, ModifierScanScalar1}, candidate[] = {ModifierScanCandidate0, ModifierScanCandidate1};
void* At(uintptr_t rva) { return reinterpret_cast<void*>(base + rva); }

// No instrumentation at either production site in mode 1. In mode 2, each
// thread has its own counters; the settings thread may read at any time.
using Counter = std::atomic<uint64_t>;
enum Field { First, Second, Head, Short, Vector, Hits, IndexDiff, ValueDiff, RngDiff, Fields };
struct alignas(128) Counters { Counter count[Fields]{}; };
Counters slots[256];
std::atomic<unsigned> assigned{0};
Counter overflow{0};
void Inc(Counter& v) { v.store(v.load(relaxed) + 1, relaxed); } // single writer

int64_t Value(uintptr_t table, int i) {
    const auto values = *reinterpret_cast<const volatile uintptr_t*>(table + sdk::rt::ModifierIdLookup_values);
    return *reinterpret_cast<const volatile int64_t*>(values + uintptr_t(i) * sdk::rt::ModifierIdLookup_stride);
}

void Verify(int side, const int* ids, int n, int id, uintptr_t table) {
    thread_local const unsigned slot = assigned.fetch_add(1, relaxed);
    if (slot >= sizeof slots / sizeof *slots) { overflow.fetch_add(1, relaxed); return; }
    auto& counts = slots[slot].count;
    const auto rng = static_cast<const volatile uint32_t*>(At(sdk::glob::CRandom_counter));
    const uint32_t before = *rng;
    const int predicted = candidate[side](ids, n, id);
    const uint32_t after = *rng;
    const int expected = scalar[side](ids, n, id);
    Inc(counts[side ? Second : First]);
    Inc(counts[expected == 0 ? Head : n < 32 ? Short : Vector]);
    if (before != after) Inc(counts[RngDiff]);
    if (expected != predicted) { Inc(counts[IndexDiff]); return; } // never dereference an unverified index
    if (expected >= 0) {
        Inc(counts[Hits]);
        const auto a = Value(table, predicted);
        const auto b = Value(table, expected);
        if (a != b) Inc(counts[ValueDiff]);
    }
    // The engine then executes its original scan unconditionally. No
    // duplicate mapping call, no replacement of the output or its writer.
}

void Observe(int side, const int* ids, int n, int id, uintptr_t table) {
    if (ModifierScanMode.load(relaxed) == 2) Verify(side, ids, n, id, table);
}

struct Hook { uintptr_t rva; void* entry; void** displaced; bool fast; };
const Hook hooks[] = {
    {sdk::glob::ModifierIdLookup_PrimaryNext, (void*)ModifierScanNext0, &ModifierScanBack0, true},
    {sdk::glob::ModifierIdLookup_RemappedNext, (void*)ModifierScanNext1, &ModifierScanBack1, true},
    {sdk::glob::ModifierIdLookup_PrimaryFirst, (void*)ModifierScanFirst0, &ModifierScanTop0, false},
    {sdk::glob::ModifierIdLookup_RemappedFirst, (void*)ModifierScanFirst1, &ModifierScanTop1, false},
};

bool Same() {
    const auto p = static_cast<const uint8_t*>(At(sdk::fn::ModifierIdLookup_PairedValue));
    uint32_t hash = 2166136261u;
    for (ptrdiff_t i = 0; i < sdk::rt::ModifierIdLookup_PairedValue_bytes; ++i) hash = (hash ^ p[i]) * 16777619u;
    return hash == uint32_t(sdk::rt::ModifierIdLookup_PairedValue_fingerprint);
}

bool Test() {
    // Every position, duplicates, every tail length, misaligned vector
    // loads, all misses, and the two different incoming register pairs.
    int data[104];
    for (int off = 0; off < 4; ++off) for (int n = 1; n <= 100; ++n) {
        int* ids = data + off;
        for (int i = 0; i < n; ++i) ids[i] = -(i % 79);
        for (int key = -n; key <= 0; ++key) {
            const int expected = -key < n && -key < 79 ? -key : -1;
            for (int side = 0; side < 2; ++side)
                if (scalar[side](ids, n, key) != expected || candidate[side](ids, n, key) != expected) return false;
        }
    }
    return true;
}
} // namespace

extern "C" void ModifierScanObserve0(const int* p, int n, int id, uintptr_t t) { Observe(0, p, n, id, t); }
extern "C" void ModifierScanObserve1(const int* p, int n, int id, uintptr_t t) { Observe(1, p, n, id, t); }

void Install(uintptr_t image) {
    base = image;
    if (!Same() || !Test()) { ::perf::state::Note(::perf::state::Id::Modifier, ::perf::state::Level::Locked, "signature_or_selftest"); Log("modifier_scan_simd: fingerprint or two-loop self-test failed; off"); return; }
    ModifierScanHit0 = At(sdk::glob::ModifierIdLookup_PrimaryHit);
    ModifierScanHit1 = At(sdk::glob::ModifierIdLookup_RemappedHit);
    ModifierScanMiss0 = At(sdk::glob::ModifierIdLookup_PrimaryMiss);
    ModifierScanMiss1 = At(sdk::glob::ModifierIdLookup_RemappedMiss);
    for (auto& h : hooks) {
        const auto status = MH_CreateHook(At(h.rva), h.entry, h.displaced);
        if (status != MH_OK) { ::perf::state::Note(::perf::state::Id::Modifier, ::perf::state::Level::Locked, "hook"); Log("modifier_scan_simd: hook creation failed (%d); all disabled", int(status)); return; }
    }
    ready = true;
    Log("modifier_scan_simd: fingerprint, 41200 shadow comparisons and four trampolines ready");
}

void Apply(int mode) {
    if (!ready) return;
    if (mode < 0 || mode > 2) mode = 0;
    const int old = ModifierScanMode.load();
    if (mode == old) return;
    // Only one pair is active. Disable the fast path before transitioning;
    // even a partially failed switch leaves every site on its trampoline.
    ModifierScanMode.store(0);
    bool ok = true;
    for (auto& h : hooks) {
        const bool on = h.fast ? mode == 1 : mode == 2;
        ok = (on ? MH_QueueEnableHook(At(h.rva)) : MH_QueueDisableHook(At(h.rva))) == MH_OK && ok;
    }
    if (!ok || MH_ApplyQueued() != MH_OK) {
        for (auto& h : hooks) MH_QueueDisableHook(At(h.rva));
        MH_ApplyQueued();
        ready = false;
        ::perf::state::Note(::perf::state::Id::Modifier, ::perf::state::Level::Locked, "transition");
        Log("modifier_scan_simd: hook transition failed; disabled");
        return;
    }
    ModifierScanMode.store(mode);
}

std::string Stats(double) {
    uint64_t totals[Fields]{};
    for (auto& s : slots) for (int i = 0; i < Fields; ++i) totals[i] += s.count[i].load(relaxed);
    char buf[512];
    snprintf(buf, sizeof buf, "modifier_scan_simd=%d(checked=%llu first=%llu second=%llu head=%llu short=%llu vector=%llu hits=%llu"
             " index_diff=%llu value_diff=%llu rng_diff=%llu overflow=%llu)",
             ready ? ModifierScanMode.load() : -1, totals[First] + totals[Second], totals[First], totals[Second], totals[Head],
             totals[Short], totals[Vector], totals[Hits], totals[IndexDiff], totals[ValueDiff], totals[RngDiff],
             overflow.load(relaxed));
    return buf;
}

void Shutdown() { ModifierScanMode.store(0); }
} // namespace perf::modifier_scan_simd
