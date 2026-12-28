#include "perf_state.hpp"
#include "perf_frame_walks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace perf::walks {

// One bounded address trace in visit order. At i we hint the previous pass's
// i+lead, then overwrite i. The trace is *not* a source of objects: not even
// a validity check reads through a predicted address. See perf_walk_hints.asm.
struct alignas(64) Stream {
    const void* owner;
    uintptr_t* cursor;
    uintptr_t* end;
    uintptr_t* stop;
    size_t lead_bytes;
    ptrdiff_t field;
    uint32_t audit;
    uint32_t same;
    uintptr_t* previous_end;
};
static_assert(offsetof(Stream, owner) == 0 && offsetof(Stream, cursor) == 8 && offsetof(Stream, end) == 16 &&
              offsetof(Stream, stop) == 24 && offsetof(Stream, lead_bytes) == 32 && offsetof(Stream, field) == 40 &&
              offsetof(Stream, audit) == 48 && offsetof(Stream, same) == 52 && offsetof(Stream, previous_end) == 56);

extern "C" {
Stream TreeStream{};
void* TreeResume;
void FrameTreeHint();
}

namespace {
constexpr size_t kLimit = 65536; // the suffix of a larger walk simply gets no hints
constexpr size_t kLead = 24;
void* g_target = nullptr;
std::atomic<int> g_mode{0};
uintptr_t g_tape[kLimit]; // tick thread only
size_t g_previous = 0;
std::atomic<uint64_t> g_frames{0}, g_cycles{0}, g_visits{0}, g_hints{0}, g_full{0}, g_checked{0}, g_changed{0};

bool Matches(const uint8_t* p, const uint8_t* call) {
    // mov rax,[rbx]; mov rcx,rbx; call [rax+visible]; cmp [rbx+child],0
    int32_t child;
    memcpy(&child, p + 12, sizeof child);
    return call == p + 6 && !memcmp(p, "\x48\x8b\x03\x48\x8b\xcb\xff\x50", 8) &&
           p[8] == sdk::vt::CGraphicalObject_visible * sizeof(void*) &&
           !memcmp(p + 9, "\x48\x83\xbb", 3) && child == sdk::rt::CGraphicalObject_first_child && p[16] == 0;
}
}  // namespace

void Install(uintptr_t base) {
    auto* p = reinterpret_cast<uint8_t*>(base + sdk::glob::CGuiGraphics_VisitNode);
    const auto* call = reinterpret_cast<const uint8_t*>(base + sdk::site::CGuiGraphics_Render2dTree_Visible);
    if (!Matches(p, call) || MH_CreateHook(p, (void*)&FrameTreeHint, &TreeResume) != MH_OK) {
        ::perf::state::Note(::perf::state::Id::Tree, ::perf::state::Level::Locked, "hook_or_walk");
        Log("frame_tree_prefetch unavailable: walk bytes changed or hook could not be prepared");
        return;
    }
    g_target = p;
    Log("frame_tree_prefetch: verified visibility call and loop, initially off");
}

void Apply(int mode) {
    if (!g_target) return;
    if (mode != 1 && mode != 2) mode = 0;
    if ((g_mode.load() != 0) != (mode != 0)) {
        // Off means the uninstrumented loop, not a branch on every node.
        const auto rc = mode ? MH_EnableHook(g_target) : MH_DisableHook(g_target);
        if (rc != MH_OK) {
            ::perf::state::Note(::perf::state::Id::Tree, ::perf::state::Level::Locked, "mode_switch");
            Log("frame_tree_prefetch: mode switch failed (%d)", (int)rc);
            return;
        }
    }
    state::Clear(state::Id::Tree);
    g_mode.store(mode);
}

uint64_t Begin() {
    const int mode = g_mode.load(std::memory_order_relaxed);
    Stream& s = TreeStream;
    if (!mode || !OnTickThread() || s.owner) return 0;
    s.cursor = g_tape;
    s.end = g_tape + kLimit;
    s.stop = g_tape + (g_previous > kLead ? g_previous - kLead : 0);
    s.lead_bytes = kLead * sizeof(uintptr_t);
    s.field = sdk::rt::CGraphicalObject_first_child;
    s.audit = mode == 2;
    s.same = 0;
    s.previous_end = g_tape + g_previous;
    s.owner = NtCurrentTeb();
    return __rdtsc();
}

void End(uint64_t start) {
    Stream& s = TreeStream;
    s.owner = nullptr;
    const uint64_t elapsed = __rdtsc() - start;
    const size_t n = s.cursor - g_tape;
    if (s.audit) {
        const size_t compared = std::min(n, g_previous);
        g_checked += compared;
        g_changed += compared - s.same;
    }
    g_previous = n;
    if (!n) return;
    g_frames++;
    g_cycles += elapsed; // enclosing inserted frame; phase_profile times the tree separately
    g_visits += n;
    g_hints += std::min(n, static_cast<size_t>(s.stop - g_tape));
    if (n == kLimit) g_full++;
}

std::string Stats(double ms_per_cycle) {
    char buf[256];
    snprintf(buf, sizeof buf, "frame_tree_prefetch=%d(frames=%llu frame_ms=%.2f visits=%llu hints=%llu full=%llu checked=%llu changed=%llu) | ",
             g_target ? g_mode.load() : -1, g_frames.load(), g_cycles.load() * ms_per_cycle, g_visits.load(),
             g_hints.load(), g_full.load(), g_checked.load(), g_changed.load());
    return buf;
}

}  // namespace perf::walks
