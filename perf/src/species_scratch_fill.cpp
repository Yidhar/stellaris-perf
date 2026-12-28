// Scope-dependent species iterator: leave the actual reserve CALL, all
// observers, callbacks and result in place. Only coalesce private stores.
#include "perf_state.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace perf::species_scratch_fill {
namespace {
using Eval = uint32_t (*)(void*, void*);
using U = uint64_t;
using Count = std::atomic<U>;
using Byte = unsigned char;
constexpr auto header = sdk::rt::SpeciesScratch_header;
constexpr auto lengthAt = sdk::rt::SpeciesScratch_count;
constexpr auto dataAt = sdk::rt::SpeciesScratch_data;
constexpr auto capacityAt = sdk::rt::SpeciesScratch_capacity;
static_assert(lengthAt == sdk::rt::CPdxArray_count && dataAt == sdk::rt::CPdxArray_data);
static_assert(capacityAt + sizeof(int) == lengthAt && lengthAt + sizeof(int) == header);
uintptr_t image;
Eval original;
std::atomic<int> setting{};
std::atomic<bool> installed{};
Count fast{};
void* points[4]{};
Count checked{}, contentDiff{}, returns{}, returnDiff{}, rngDiff{}, fastRng{}, nativeRng{};
Count skipped{}, nested{}, callbacks{}, positive{}, prefix{}, tail{};

template<class T> T read(const Byte* p, ptrdiff_t offset) {
    T x;
    memcpy(&x, p + offset, sizeof x);
    return x;
}
struct Random {
    uint32_t seed, draws, system;
    bool operator==(const Random&) const = default;
};
Random snapshot() {
    auto at=[](uintptr_t key){ return *reinterpret_cast<volatile const uint32_t*>(image + key); };
    return {at(sdk::glob::CRandom_seed), at(sdk::glob::CRandom_counter), at(sdk::glob::CSystem_RandomCount)};
}
struct Verify {
    Byte expected[header];
    std::unique_ptr<Byte[]> copy;
    Byte* row;
    Byte* storage;
    int capacity;
    Random before, after;
    bool compared = false;
    bool any = false;
};
struct Context {
    unsigned depth;
    int arm;
    Verify* verify;
};
thread_local Context local{};
struct Depth {
    Depth() { ++local.depth; }
    ~Depth() { --local.depth; }
};

bool valid(Byte* p, Byte* data, int old, int n, int cap) {
    if (!p || !data || old < 0 || n <= old || n > cap ||
        read<uintptr_t>(p, 0) != image + sdk::glob::SpeciesScratch_vptr) return false;
    const uintptr_t a = uintptr_t(p), b = uintptr_t(data);
    const auto bytes = size_t(cap) * sizeof(uint32_t);
    return b % alignof(uint32_t) == 0 && b <= UINTPTR_MAX - bytes &&
           a <= UINTPTR_MAX - header && (a + header <= b || b + bytes <= a);
}
void fill(Byte* p, Byte* data, int old, int n) {
    memset(data + size_t(old) * sizeof(uint32_t), 0, size_t(n - old) * sizeof(uint32_t));
    memcpy(p + lengthAt, &n, sizeof n);
}
void compareRng(Verify& v, Random end) {
    const bool fast = v.before != v.after;
    const bool native = v.after != end;
    if (fast) ++fastRng;
    if (native) ++nativeRng;
    if (fast || native) ++rngDiff; // raw movement, not causal attribution
}
void shadow(Verify& v, Byte* p, Byte* data, int old, int n, int cap) {
    const auto bytes = size_t(cap) * sizeof(uint32_t);
    // Bound diagnostic scratch, not the native reserve. OOM is a miss.
    if (bytes > (size_t(16) << 20)) { ++skipped; return; }
    v.copy.reset(new(std::nothrow) Byte[bytes]);
    if (!v.copy) { ++skipped; return; }
    v.row = p;
    v.storage = data;
    v.capacity = cap;
    memcpy(v.expected, p, header);
    memcpy(v.copy.get(), data, bytes);
    if (old) ++prefix;
    if (n < cap) ++tail;
    v.before = snapshot();
    fill(v.expected, v.copy.get(), old, n);
    v.after = snapshot();
}

extern "C" {
    void SpeciesScratchGrowSite();
    void* SpeciesScratchGrowResume;
    void SpeciesScratchAfterReserve(Byte* p, int n) {
        // First instruction after the unmodified reserve. Its caller
        // immediately rechecks the count even on a fallback.
        if (local.depth != 1 || !p) return;
        if (!local.arm) return;
        const int old = read<int>(p, lengthAt);
        const int cap = read<int>(p, capacityAt);
        auto* data = read<Byte*>(p, dataAt);
        if (!valid(p, data, old, n, cap)) {
            if (local.arm == 2) ++skipped;
            return;
        }
        if (local.arm == 1) { fill(p, data, old, n); fast.fetch_add(1, std::memory_order_relaxed); }
        else if (local.arm == 2) shadow(*local.verify, p, data, old, n, cap);
    }
    void SpeciesScratchZeroSite();
    void* SpeciesScratchZeroResume;
    void SpeciesScratchChildSite();
    void* SpeciesScratchChildResume;
    void SpeciesScratchObserveZero(Byte* p) {
        if (local.depth != 1 || local.arm != 2) return;
        auto& v = *local.verify;
        if (!v.copy) return;
        const auto end = snapshot();
        if (p != v.row || memcmp(p, v.expected, header) ||
            memcmp(v.storage, v.copy.get(), size_t(v.capacity) * sizeof(uint32_t))) ++contentDiff;
        compareRng(v, end);
        ++checked;
        v.compared = true;
    }
    uint8_t SpeciesScratchObserveChild(uint8_t result) {
        // Only observe AL, not the virtual function or the validity test.
        if (local.depth == 1 && local.arm == 2 && local.verify->compared) {
            ++callbacks;
            local.verify->any |= result != 0;
        }
        return result;
    }
}

uint32_t verify(void* trigger, void* scope) {
    Verify v;
    local.verify = &v;
    const uint32_t result = original(trigger, scope);
    local.verify = nullptr;
    if (v.compared) {
        ++returns;
        if (result != uint32_t(v.any)) ++returnDiff;
        if (result) ++positive;
    } else if (v.copy) ++skipped;
    return result;
}

uint32_t evaluate(void* trigger, void* scope) {
    Depth guard;
    if (local.depth != 1) {
        if (local.arm == 2) ++nested;
        return original(trigger, scope);
    }
    const int mode = setting.load(std::memory_order_relaxed);
    // The optimization and its proof window are deliberately identical:
    // no workers and no work before the tick thread is known.
    local.arm = mode && OnTickThread() ? mode : 0;
    if (local.arm == 2) return verify(trigger, scope);
    return original(trigger, scope);
}
bool intact(uintptr_t start, ptrdiff_t bytes, ptrdiff_t expected) {
    const auto* p = reinterpret_cast<const Byte*>(image + start);
    uint32_t h = 2166136261u;
    for (ptrdiff_t i=0; i<bytes; ++i) h = (h ^ p[i]) * 16777619u;
    return h == uint32_t(expected);
}
} // namespace

void Install(uintptr_t base) {
    image = base;
    if (!intact(sdk::fn::SpeciesScratch_Eval, sdk::rt::SpeciesScratch_Eval_bytes, sdk::rt::SpeciesScratch_Eval_fingerprint) ||
        !intact(sdk::fn::SpeciesScratch_Borrow, sdk::rt::SpeciesScratch_Borrow_bytes, sdk::rt::SpeciesScratch_Borrow_fingerprint) ||
        !intact(sdk::fn::SpeciesScratch_Return, sdk::rt::SpeciesScratch_Return_bytes, sdk::rt::SpeciesScratch_Return_fingerprint) ||
        !intact(sdk::fn::SpeciesScratch_Reserve, sdk::rt::SpeciesScratch_Reserve_bytes, sdk::rt::SpeciesScratch_Reserve_fingerprint) ||
        !intact(sdk::fn::SpeciesScratch_Enumerate, sdk::rt::SpeciesScratch_Enumerate_bytes, sdk::rt::SpeciesScratch_Enumerate_fingerprint)) {
        ::perf::state::Note(::perf::state::Id::Species, ::perf::state::Level::Locked, "signature");
        Log("species_scratch_fill unavailable: TLS scratch fingerprint changed");
        return;
    }
    struct Hook { uintptr_t site; void* detour; void** resume; };
    const Hook sites[] = {
        {sdk::fn::SpeciesScratch_Eval, (void*)evaluate, (void**)&original},
        {sdk::site::SpeciesScratch_GrowCall + sdk::rt::SpeciesScratch_callBytes, (void*)SpeciesScratchGrowSite, &SpeciesScratchGrowResume},
        {sdk::site::SpeciesScratch_FillCall - sdk::rt::SpeciesScratch_joinBytes, (void*)SpeciesScratchZeroSite, &SpeciesScratchZeroResume},
        {sdk::site::SpeciesScratch_ChildCall + sdk::rt::SpeciesScratch_childBytes, (void*)SpeciesScratchChildSite, &SpeciesScratchChildResume},
    };
    for (unsigned i=0; i<4; ++i) {
        points[i] = (void*)(image + sites[i].site);
        if (MH_CreateHook(points[i], sites[i].detour, sites[i].resume) != MH_OK) {
            ::perf::state::Note(::perf::state::Id::Species, ::perf::state::Level::Locked, "hook");
            Log("species_scratch_fill: cannot create site %u; off", i);
            return;
        }
    }
    installed.store(true);
}

// Called by the tick owner before the simulation dispatches any work.
// A mode change never cuts an outstanding iterator in two.
void Apply(int mode) {
    if (!installed) return;
    if (mode < 0 || mode > 2) mode = 0;
    int old = setting.load();
    if (old == mode) return;
    setting.store(0);
    bool ok = true;
    for (unsigned i = 0; i < 4; ++i) {
        const bool on = i < 2 ? mode != 0 : mode == 2;
        ok &= (on ? MH_QueueEnableHook(points[i]) : MH_QueueDisableHook(points[i])) == MH_OK;
    }
    if (!ok || MH_ApplyQueued() != MH_OK) {
        for (auto* p : points) MH_QueueDisableHook(p);
        MH_ApplyQueued();
        installed.store(false);
        ::perf::state::Note(::perf::state::Id::Species, ::perf::state::Level::Locked, "transition");
        Log("species_scratch_fill: transition failed; off");
        return;
    }
    setting.store(mode);
}

std::string Stats(double) {
    char text[640];
    snprintf(text, sizeof text,
        "species_scratch_fill=%d(ready=%d checked=%llu content_diff=%llu returns=%llu return_diff=%llu rng_diff=%llu "
        "rng_fast=%llu rng_engine=%llu skipped=%llu nested=%llu callbacks=%llu positive=%llu prefix=%llu tail=%llu fast=%llu)",
        setting.load(), int(installed.load()), checked.load(), contentDiff.load(), returns.load(), returnDiff.load(),
        rngDiff.load(), fastRng.load(), nativeRng.load(), skipped.load(), nested.load(), callbacks.load(),
        positive.load(), prefix.load(), tail.load(), fast.load());
    return text;
}
void Shutdown() { setting.store(0); }
} // namespace perf::species_scratch_fill
