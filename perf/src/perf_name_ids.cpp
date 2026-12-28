#include "perf_name_ids.hpp"
#include "perf_state.hpp"
#include "perf_name_wide.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "name_id_stats.hpp"
#include <windows.h>
#include <cstring>

// The successful path of each assembly gate jumps to the exact trampoline,
// without re-declaring the private register convention in C++.
extern "C" {
void NameVariableGate();
void NameCopyGate();
void NameGlobalGate();
void NameLocalGate();
void NameTooltipGate();
void NameInsertGate();
void *NameVariableOriginal, *NameCopyOriginal, *NameGlobalOriginal, *NameLocalOriginal, *NameTooltipOriginal, *NameInsertOriginal;
void** NameNullTarget;
void NameVarGetGate();
void* NameVarGetOriginal;
void NameVarHasGate();
void* NameVarHasOriginal;
void NameVarClearGate();
void* NameVarClearOriginal;
void NameTargetGetGate();
void* NameTargetGetOriginal;
void NameTargetClearGate();
void* NameTargetClearOriginal;
void NameScopeGetGate();
void* NameScopeGetOriginal;
void NameScopeTipGetGate();
void* NameScopeTipGetOriginal;
volatile LONG NameGuardArmed;
alignas(8) volatile LONG64 NameVarDrops, NameSaveDrops, NameInsertDrops;
static_assert(sdk::rt::NameId_inserted == sizeof(void*));
}

namespace perf::name_ids {
namespace {
uintptr_t base;
bool requested = true, queued;
void* rangeOriginal;
void* readOriginal;
volatile LONG sawLiteral;

// Observe the raw key before the engine interns it. A literal spelling in an
// old file is not proof of corruption. The normal reader consumes it once.
bool literal(const void* reader) {
    __try {
        auto name = *reinterpret_cast<const char* const*>(
            static_cast<const unsigned char*>(reader) + sdk::rt::NameId_readKey);
        if (!name) return false;
        for (char c : "ERROR_FLAG_INDEX") if (*name++ != c) return false;
        return true;  // includes the terminator; never match prefixes
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void Read(void* owner, void* reader, int token) {
    if (NameGuardArmed && !sawLiteral && literal(reader) && !InterlockedExchange(&sawLiteral, 1))
        Log("name_id_guard: literal ERROR_FLAG_INDEX in save; treating as ordinary name, original names cannot be inferred");
    if (wide::Active()) return wide::Read(owner, reader);
    reinterpret_cast<decltype(&Read)>(readOriginal)(owner, reader, token);
}
alignas(8) volatile LONG64 rangeDrops;
Watermarks marks;
static_assert(sdk::rt::NameId_target + sizeof(uint16_t) == sdk::rt::NameId_stride);

// Both callers are CEventScope::Copy building new local/tooltip arrays. A
// corrupt source can predate this DLL. Copy the good runs in order, never
// replay anything into an existing array or modify the source.
void Range(void* dst, int index, const unsigned char* src, int n) {
    const auto copy = reinterpret_cast<decltype(&Range)>(rangeOriginal);
    if (!NameGuardArmed || n <= 0 || !src || index != 0) return copy(dst, index, src, n);
    constexpr size_t step = sdk::rt::NameId_stride;
    int from = 0;
    for (int i = 0; i < n; ++i) {
        uint16_t id;
        std::memcpy(&id, src + size_t(i)*step + sdk::rt::NameId_target, sizeof id);
        if (id != UINT16_MAX) continue;
        if (i > from) copy(dst, index, src + size_t(from)*step, i-from);
        index += i-from;
        from = i+1;
        InterlockedIncrement64(&rangeDrops);
    }
    if (n > from) copy(dst, index, src + size_t(from)*step, n-from);
}

struct Point {
    const char* name;
    uintptr_t address;
    size_t length;
    uint32_t fingerprint;
    void* gate;
    void** original;
};
bool matches(const Point& p) {
    uint32_t h = 2166136261u;
    const auto* bytes = reinterpret_cast<const unsigned char*>(base + p.address);
    for (size_t i = 0; i < p.length; ++i) h = (h ^ bytes[i]) * 16777619u;
    return h == p.fingerprint;
}

// The map and its reverse vector only grow. Never walk buckets while the
// loader is inserting or relocating them. Sample only scalar counts until
// both have reached the ceiling and the vector has stayed put for a poll.
template<class T> T read(uintptr_t at) {
    return *reinterpret_cast<const volatile T*>(at);
}
uintptr_t fullVector() {
    const auto list = base + sdk::glob::NameId_Strings;
    if (read<uint32_t>(base + sdk::glob::NameId_Used) != limit ||
        read<uint32_t>(list + sdk::rt::CPdxArray_count) != limit) return 0;
    return read<uintptr_t>(list + sdk::rt::CPdxArray_data);
}
bool copyName(uintptr_t s, char* out, size_t capacity, size_t* length) {
    __try {
        const auto n = read<size_t>(s + sdk::rt::NameId_length);
        const auto cap = read<size_t>(s + sdk::rt::NameId_capacity);
        if (n > cap || n > capacity) return false;
        auto text = s + sdk::rt::CString_text;
        if (cap >= sdk::rt::NameId_small) text = read<uintptr_t>(text);
        if (n) std::memcpy(out, reinterpret_cast<const void*>(text), n);
        *length = n;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void families(uintptr_t p) {
    // No engine methods or allocator, no game-thread logging from the gates.
    try {
        Families groups;
        unsigned skipped = 0;
        char buf[1024];
        for (size_t i = 0; i < limit; ++i) {
            size_t n;
            if (copyName(p + i*sdk::rt::CString_size, buf, sizeof buf, &n))
                groups.add(std::string_view(buf, n));
            else ++skipped;
        }
        if (fullVector() != p) Log("name_id_guard: reverse table changed; no family report");
        else Log("name_id_guard: top name families (# = trailing digits; skipped=%u): %s", skipped, groups.top().c_str());
    } catch (...) {
        Log("name_id_guard: name family report unavailable");
    }
}
} // namespace

void Request(bool on) { requested = on; }
void Install(uintptr_t image) {
    if (!requested) {
        Log("name_id_guard=0 (startup setting)");
        return;
    }
    base = image;
    NameNullTarget = reinterpret_cast<void**>(image + sdk::glob::NameId_NullTarget);
    Point points[] = {
        {"variable reader", sdk::fn::NameId_VarRead, sdk::rt::NameId_VarRead_bytes, sdk::rt::NameId_VarRead_fingerprint,
            (void*)Read, &readOriginal},
        {"VarGet", sdk::fn::NameId_VarGet, sdk::rt::NameId_VarGet_bytes, sdk::rt::NameId_VarGet_fingerprint,
            (void*)NameVarGetGate, &NameVarGetOriginal},
        {"VarHas", sdk::fn::NameId_VarHas, sdk::rt::NameId_VarHas_bytes, sdk::rt::NameId_VarHas_fingerprint,
            (void*)NameVarHasGate, &NameVarHasOriginal},
        {"VarClear", sdk::fn::NameId_VarClear, sdk::rt::NameId_VarClear_bytes, sdk::rt::NameId_VarClear_fingerprint,
            (void*)NameVarClearGate, &NameVarClearOriginal},
        {"TargetGet", sdk::fn::NameId_TargetGet, sdk::rt::NameId_TargetGet_bytes, sdk::rt::NameId_TargetGet_fingerprint,
            (void*)NameTargetGetGate, &NameTargetGetOriginal},
        {"TargetClear", sdk::fn::NameId_TargetClear, sdk::rt::NameId_TargetClear_bytes, sdk::rt::NameId_TargetClear_fingerprint,
            (void*)NameTargetClearGate, &NameTargetClearOriginal},
        {"ScopeGet", sdk::fn::NameId_ScopeGet, sdk::rt::NameId_ScopeGet_bytes, sdk::rt::NameId_ScopeGet_fingerprint,
            (void*)NameScopeGetGate, &NameScopeGetOriginal},
        {"ScopeTipGet", sdk::fn::NameId_ScopeTipGet, sdk::rt::NameId_ScopeTipGet_bytes, sdk::rt::NameId_ScopeTipGet_fingerprint,
            (void*)NameScopeTipGetGate, &NameScopeTipGetOriginal},
        {"variable", sdk::fn::NameId_Variable, sdk::rt::NameId_Variable_bytes, sdk::rt::NameId_Variable_fingerprint,
            (void*)NameVariableGate, &NameVariableOriginal},
        {"variable copy", sdk::fn::NameId_VariableCopy, sdk::rt::NameId_VariableCopy_bytes, sdk::rt::NameId_VariableCopy_fingerprint,
            (void*)NameCopyGate, &NameCopyOriginal},
        {"global", sdk::fn::NameId_Global, sdk::rt::NameId_Global_bytes, sdk::rt::NameId_Global_fingerprint,
            (void*)NameGlobalGate, &NameGlobalOriginal},
        {"local", sdk::fn::NameId_Local, sdk::rt::NameId_Local_bytes, sdk::rt::NameId_Local_fingerprint,
            (void*)NameLocalGate, &NameLocalOriginal},
        {"tooltip", sdk::fn::NameId_Tooltip, sdk::rt::NameId_Tooltip_bytes, sdk::rt::NameId_Tooltip_fingerprint,
            (void*)NameTooltipGate, &NameTooltipOriginal},
        {"target insert", sdk::fn::NameId_Insert, sdk::rt::NameId_Insert_bytes, sdk::rt::NameId_Insert_fingerprint,
            (void*)NameInsertGate, &NameInsertOriginal},
        {"target copy", sdk::fn::NameId_Range, sdk::rt::NameId_Range_bytes, sdk::rt::NameId_Range_fingerprint,
            (void*)Range, &rangeOriginal},
        {"name table", sdk::fn::NameId_Create, sdk::rt::NameId_Create_bytes, sdk::rt::NameId_Create_fingerprint, nullptr, nullptr}
    };
    for (const auto& p : points) {
        if (!matches(p)) {
            state::Note(state::Id::NameGuard,state::Level::Locked,"fingerprint");
            Log("name_id_guard unavailable: %s fingerprint", p.name);
            return;
        }
    }
    for (const auto& p : points) {
        if (!p.gate) continue;
        void* address = reinterpret_cast<void*>(base + p.address);
        if (MH_CreateHook(address, p.gate, p.original) != MH_OK || EnableHook(address) != MH_OK) {
            // The gates are inert until the whole queued installation succeeds.
            state::Note(state::Id::NameGuard,state::Level::Locked,"hook");
            Log("name_id_guard unavailable: %s hook", p.name);
            return;
        }
    }
    queued = true;
}
void Commit(bool applied) {
    if (!queued || !applied) return;
    InterlockedExchange(&NameGuardArmed, 1);
    Log("name_id_guard=1 (startup setting; invalid variable and event target writes rejected)");
}
void Report() {
    if (!NameGuardArmed) return;
    const auto v = InterlockedCompareExchange64(&NameVarDrops, 0, 0);
    const auto s = InterlockedCompareExchange64(&NameSaveDrops, 0, 0);
    const auto i = InterlockedCompareExchange64(&NameInsertDrops, 0, 0);
    const auto c = InterlockedCompareExchange64(&rangeDrops, 0, 0);
    static LONG64 total;
    if (v+s+i+c == total) return;
    total = v+s+i+c;
    Log("name_id_guard: rejected (cumulative) variables=%lld targets=%lld target_insert=%lld target_copy=%lld", v, s, i, c);
}
void Service() {
    if (!NameGuardArmed) return;
    const auto used = read<uint32_t>(base + sdk::glob::NameId_Used);
    marks.observe(used, [used](unsigned level) {
        Log("name_id_guard: %u%% reached, shared names %u/%u%s", level, used, limit,
            level == 100 ? "; full, unknown names can no longer be assigned" : "");
    });
    static uintptr_t observed;
    static bool reported;
    if (!reported && used == limit) {
        const auto p = fullVector();
        if (p && p == observed) {
            reported = true;
            families(p);
        }
        observed = p;
    }
    // No per-second spam on a full table. Report cumulative totals on unload.
}
} // namespace perf::name_ids
