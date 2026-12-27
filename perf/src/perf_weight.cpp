#include "perf_weight.hpp"
#include "perf_autodesign.hpp"
#include "perf_count.hpp"
#include "perf_hooks.hpp"
#include "stellaris_sdk.hpp"
#include "perf_ai.hpp"
#include "perf_tweaks.hpp"
#include "MinHook.h"

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace perf::weight {
namespace {

// CMeanTimeToHappen::GetRawFactor(this, CFixedPoint* out, const CEventScope* scope) -> out, from the SDK: the base
// factor is written into *out and every modifier of the list scales it.
constexpr uintptr_t kRvaGetRawFactor = sdk::fn::CMeanTimeToHappen_GetRawFactor;

using Fn = void* (*)(void*, void*, const void*);
Fn g_orig = nullptr;
bool g_installed = false;
std::atomic<bool> g_on{ false };
std::atomic<int> g_design_mode{ 0 };
uintptr_t g_base = 0;

struct DesignWeightTag {};
enum DesignCounter { DCalls, DHits, DMisses, DBypass, DTotal };
ThreadCounts<DesignWeightTag, DTotal> g_design_counts;
struct VerifyTag {};
enum VerifyCounter { Checked, ValueDiff, RngDiff, VerifyStride };
ThreadCounts<VerifyTag, 5 * VerifyStride> g_verify; // phase, AI Create/refit, non-AI Create/refit

// The hash is a prefilter only. A hit must match the weight and all four
// complete scope slots within the same AI phase or fitting, never both.
struct Entry {
    uint64_t hash;
    uint64_t value;
    uint64_t gen;  // [0,2^32) AI phases, bit 63 set for per-thread fittings
};
struct Identity {
    const void* weight;
    ScopeKey key;

    bool Matches(const void* w, const ScopeKey& k) const {
        return weight == w && !memcmp(key.type, k.type, sizeof k.type) &&
               !memcmp(key.id, k.id, sizeof k.id) && !memcmp(key.local, k.local, sizeof k.local);
    }
};
struct Set {
    Entry way[4];
    Identity identity[4];
};
static_assert(sizeof(ScopeKey) == 4 * (2 * sizeof(uint64_t) + sizeof(uint32_t)));
constexpr size_t kSets = 2048;  // 896 KiB per participating thread
static_assert(sizeof(Set) == 448);
thread_local Set* t_sets = nullptr;

struct WeightTag {};
perf::ThreadCounts<WeightTag,4> g_count;

inline uint64_t Mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xFF51AFD7ED558CCDull;
}

uint64_t Hash(const void* weight, const ScopeKey& k) {
    uint64_t h = (uint64_t)weight;
    for (int i = 0; i < 4; ++i) {
        h = Mix(h, k.type[i]);
        h = Mix(h, k.id[i]);
        h = Mix(h, k.local[i]);
    }
    return h ^ (h >> 33);
}

uint32_t RandomCounter() {
    uint32_t x = 0;
    __try { memcpy(&x, (const void*)(g_base + sdk::glob::CRandom_counter), sizeof x); }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
    return x;
}

void* Detour(void* weight, void* out, const void* scope) {
    const bool in_ai = ai::InCountryUpdate();
    const uint64_t fit = autodesign::FitGeneration();
    if (!fit && autodesign::Fitting()) return g_orig(weight, out, scope); // recursive / unavailable
    const bool in_design = fit != 0;
    const int design_mode = g_design_mode.load(std::memory_order_relaxed);
    if (in_design ? design_mode == 0 : (!in_ai || !g_on.load(std::memory_order_relaxed)))
        return g_orig(weight, out, scope);

    if (in_ai) g_count.Add(0); else g_design_counts.Add(DCalls);
    ScopeKey key;
    // A phase outlives local objects (notably growth stages). Never look up or
    // insert such a key outside a validated Create or standalone Populate.
    if (!BuildScopeKey(scope, &key) ||
        (!in_design && (key.local[0] || key.local[1] || key.local[2] || key.local[3]))) {
        if (in_ai) g_count.Add(1); else g_design_counts.Add(DBypass);
        return g_orig(weight, out, scope);
    }
    if (!t_sets) t_sets = (Set*)RegisterTable(kSets * sizeof(Set));
    if (!t_sets) return g_orig(weight, out, scope);
    // Fittings take precedence even on AI workers. Tagged TLS generations
    // cannot alias an AI phase or the previous fitting of the same design.
    const uint64_t gen = in_design ? fit : ai::PhaseGeneration();
    if (!gen) return g_orig(weight, out, scope);
    const uint64_t hash = Hash(weight, key);
    Set& set = t_sets[(hash >> 7) & (kSets - 1)];
    Entry* victim = &set.way[hash & 3];
    for (Entry& e : set.way) {
        if (e.gen != gen) {
            victim = &e;
        } else if (e.hash == hash && set.identity[&e - set.way].Matches(weight, key)) {
            if (in_ai) g_count.Add(2); else g_design_counts.Add(DHits);
            if (design_mode == 2 || checkingComponents) {
                const int group = !in_design ? 0 : (in_ai ? 1 : 3) + !autodesign::InCreate();
                const int base = group * VerifyStride;
                const uint64_t predicted = e.value; // the engine may re-enter this hook
                const uint32_t before = RandomCounter();
                void* r = g_orig(weight, out, scope);
                const uint32_t after = RandomCounter();
                g_verify.Add(base + Checked);
                if (*(const uint64_t*)out != predicted) g_verify.Add(base + ValueDiff);
                if (before != after) g_verify.Add(base + RngDiff);
                return r;
            }
            *(uint64_t*)out = e.value;
            return out;
        }
    }
    if (in_ai) g_count.Add(3); else g_design_counts.Add(DMisses);
    void* r = g_orig(weight, out, scope);
    set.identity[victim - set.way] = {weight, key};
    victim->hash = hash;
    victim->gen = gen;
    victim->value = *(const uint64_t*)out;
    return r;
}

}  // namespace

bool Install(uintptr_t base) {
    g_base = base;
    const LPVOID target = (LPVOID)(base + kRvaGetRawFactor);
    if (MH_CreateHook(target, (LPVOID)&Detour, (LPVOID*)&g_orig) != MH_OK || perf::EnableHook(target) != MH_OK) {
        Log("weight: could not hook CMeanTimeToHappen::GetRawFactor; ai_weight_cache unavailable");
        return false;
    }
    g_installed = true;
    Log("weight: hooked CMeanTimeToHappen::GetRawFactor (ai_weight_cache)");
    return true;
}

void SetEnabled(bool on) {
    if (!g_installed) return;
    if (g_on.exchange(on) != on) Log("ai_weight_cache=%d", on ? 1 : 0);
}

void SetDesignMode(int mode) {
    if (!g_installed) return;
    if (mode < 0 || mode > 2) mode = 0;
    if (g_design_mode.exchange(mode) != mode) Log("design_batch=%d", mode);
}

int DesignMode() { return g_design_mode.load(std::memory_order_relaxed); }

bool Installed() { return g_installed; }
bool Enabled() { return g_on.load(std::memory_order_relaxed); }

std::string Stats() {
    if (!g_installed) return "ai_weight_cache=unavailable";
    const uint64_t calls = g_count.Sum(0), bypass = g_count.Sum(1), hits = g_count.Sum(2), misses = g_count.Sum(3);
    char buf[512];
    const uint64_t dcalls = g_design_counts.Sum(DCalls), dhits = g_design_counts.Sum(DHits);
    snprintf(buf, sizeof buf, "ai_weight_cache=%s(calls=%llu hits=%llu misses=%llu bypass=%llu hit_rate=%.1f%%) design_batch=%d(calls=%llu hits=%llu misses=%llu bypass=%llu hit_rate=%.1f%%)", g_on.load() ? "on" : "off",
             (unsigned long long)calls, (unsigned long long)hits, (unsigned long long)misses, (unsigned long long)bypass,
             calls ? 100.0 * (double)hits / (double)calls : 0.0, g_design_mode.load(),
             (unsigned long long)dcalls, (unsigned long long)dhits,
             (unsigned long long)g_design_counts.Sum(DMisses), (unsigned long long)g_design_counts.Sum(DBypass),
             dcalls ? 100.0 * (double)dhits / (double)dcalls : 0.0);
    std::string result(buf);
    if (g_design_mode.load() == 2) {
        const char* names[] = {"ai_phase", "ai_create", "ai_refit", "non_ai_create", "non_ai_refit"};
        for (int i = 0; i < 5; ++i) {
            const int base = i * VerifyStride;
            snprintf(buf, sizeof buf, " %s(checked=%llu value_diff=%llu rng_diff=%llu)", names[i],
                     g_verify.Sum(base + Checked), g_verify.Sum(base + ValueDiff), g_verify.Sum(base + RngDiff));
            result += buf;
        }
    }
    return result;
}

}  // namespace perf::weight
