#pragma once
// Implementation included by perf_tweaks.cpp only. Borrow the live component
// pointer span for the duration of a synchronous, read-only action lookup.
#include "perf_state.hpp"
#include "perf_tweaks.hpp"
#include "perf_hooks.hpp"
#include "perf_phase.hpp"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace perf::ship_override_span {
namespace {
using Test = uint8_t (*)(uintptr_t, uint32_t);
Test original, native;
uintptr_t image;
std::atomic<unsigned> wanted{};
std::atomic<bool> failed{};
std::atomic<uint64_t> checked{}, different{}, randomChanges{};
bool ready, live;
thread_local unsigned mode;
thread_local bool context;

template<class T> T read(uintptr_t p, ptrdiff_t off) {
    T v;
    std::memcpy(&v, reinterpret_cast<const void*>(p + off), sizeof(v));
    return v;
}
bool edge(uintptr_t site, uintptr_t dest) {
    return read<uint8_t>(image, site) == 0xe8 &&
        site + 1 + sizeof(int32_t) + read<int32_t>(image + site, 1) == dest;
}

namespace override_span_detail {
using Addr = uintptr_t;
using Getter = Addr (*)(Addr);
static Addr expectedTable, expectedGetter;

template<class T> __forceinline T get(Addr base, size_t disp) noexcept {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(base + disp), sizeof(value));
    return value;
}

inline bool code(Addr start, size_t bytes, uint32_t expected) noexcept {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < bytes; ++i)
        h = (h ^ get<uint8_t>(start, i)) * 16777619u;
    return h == expected;
}

// Offsets are the data-pointer fields, not the start of CPdxArray.
struct View { Addr data; int32_t size; };

__forceinline bool view(Addr p, size_t offset, View& v) noexcept {
    constexpr auto countDelta = sdk::rt::CPdxArray_count - sdk::rt::CPdxArray_data;
    v.size = get<int32_t>(p, offset + countDelta);
    v.data = get<Addr>(p, offset);
    // Sanity guard, not a gameplay bound: larger lists take the original path.
    return static_cast<uint32_t>(v.size) <= (1u << 20)
        && (!v.size || (v.data && !(v.data & (alignof(Addr)-1))));
}

enum Match { Invalid = -1, Missing, Found };
__forceinline Match scan(Addr owner, size_t actions, uint32_t id) noexcept {
    View list;
    if (!view(owner, actions, list)) return Invalid;
    for (int32_t i = 0; i < list.size; ++i) {
        const auto action = get<Addr>(list.data, static_cast<size_t>(i)*sizeof(Addr));
        if (action && get<uint32_t>(action, sdk::rt::ShipOverride_actionID) == id)
            return Found;
    }
    return Missing;
}

inline bool readOnly(Addr ship, uint32_t action, uint8_t& answer) noexcept {
    if (!expectedGetter || !ship || action != sdk::rt::ShipOverride_leaderAction)
        return false;
    const auto impl = ship + sdk::ent::CShip::ship_design_implementation;
    const auto table = get<Addr>(impl, 0);
    if (table != expectedTable ||
        get<Addr>(table, sdk::vt::ShipOverride_getDesign * sizeof(Addr)) != expectedGetter)
        return false;
    // Exactly the audited virtual leaf: resolve the full reference or NullObject.
    // No writes, no callbacks. Never call a different implementation on fallback.
    const auto design = reinterpret_cast<Getter>(expectedGetter)(impl);
    View stages;
    if (!design || !view(design, sdk::rt::CShipDesign_stages, stages) || !stages.size)
        return false;
    const auto index = get<int32_t>(impl, sdk::rt::ShipOverride_stageIndex);
    const auto active = (index >= 0 && index < stages.size) ? index : 0;
    const auto stage = stages.data + static_cast<size_t>(active)*sdk::rt::ShipOverride_stageStride;
    const auto hull = get<Addr>(stage, sdk::rt::CShipGrowthStage_ship_size);
    if (!hull) return false;
    Match hit = scan(hull, sdk::rt::ShipOverride_sizeActions, action);
    if (hit == Invalid) return false;
    if (hit == Missing) {
        View components;
        if (!view(impl, sdk::rt::ShipOverride_components, components)) return false;
        // Borrow only during this call. The original copies the pointer array,
        // then runs this same read-only loop. Preserve order and first match.
        for (int32_t i = 0; i < components.size; ++i) {
            const auto item = get<Addr>(components.data, static_cast<size_t>(i)*sizeof(Addr));
            if (!item) return false;
            hit = scan(item, sdk::rt::ShipOverride_templateActions, action);
            if (hit == Invalid) return false;
            if (hit == Found) break;
        }
    }
    answer = static_cast<uint8_t>(hit == Found);
    return true;
}
} // namespace override_span_detail

inline bool prepare(uintptr_t base) noexcept {
    namespace ds = override_span_detail;
    ds::expectedGetter = 0;
    if (!base) return false;
    const auto vt = base + sdk::vt::CShipDesignImplementation;
    const auto getter = base + sdk::fn::ShipOverride_GetDesign;
    if (ds::get<uintptr_t>(vt, sdk::vt::ShipOverride_getDesign*sizeof(uintptr_t)) != getter ||
        !ds::code(getter, sdk::rt::ShipOverride_Getter_bytes, sdk::rt::ShipOverride_Getter_fingerprint) ||
        !ds::code(base + sdk::fn::CShip_HasScriptedOverride,
                  sdk::rt::ShipOverride_Ship_bytes, sdk::rt::ShipOverride_Ship_fingerprint) ||
        !ds::code(base + sdk::fn::CFleet_HasScriptedOverride,
                  sdk::rt::ShipOverride_Fleet_bytes, sdk::rt::ShipOverride_Fleet_fingerprint) ||
        !ds::code(base + sdk::fn::CFleet_CalcLeaderClassAbilityRequired,
                  sdk::rt::ShipOverride_Leader_bytes, sdk::rt::ShipOverride_Leader_fingerprint))
        return false;
    ds::expectedTable = vt;
    ds::expectedGetter = getter;
    return true;
}

inline bool solve(uintptr_t ship, uint32_t action, uint8_t& answer) noexcept {
    __try {
        return override_span_detail::readOnly(ship, action, answer);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
                EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

uint8_t scoped(uintptr_t fleet, uint32_t action, bool permitted) {
    const bool outer = context;
    context = permitted;
    __try { return original(fleet, action); }
    __finally { context = outer; }
}

uint8_t has(uintptr_t fleet, uint32_t action) {
    if (context) return scoped(fleet, action, false);
    if (!mode || phase::override_stage != phase::kDaily || action != sdk::rt::ShipOverride_leaderAction ||
        uintptr_t(_ReturnAddress()) != image + sdk::site::ShipOverride_FromLeader + sdk::rt::Micro_callLength ||
        phase::GuiDepth())
        return original(fleet, action);
    return scoped(fleet, action, true);
}

uint8_t hasComponent(uintptr_t ship, uint32_t action) {
    if (!mode || !context || phase::GuiDepth() || phase::override_stage != phase::kDaily ||
        uintptr_t(_ReturnAddress()) != image + sdk::site::ShipOverride_FromFleet + sdk::rt::Micro_callLength ||
        failed.load(std::memory_order_relaxed))
        return native(ship, action);
    uint8_t answer = 0;
    if (!solve(ship, action, answer)) return native(ship, action);
    if (mode == 1) return answer;
    const auto start = read<uint32_t>(image, sdk::glob::CRandom_counter);
    const auto r = native(ship, action);
    const bool changed = start != read<uint32_t>(image, sdk::glob::CRandom_counter);
    ++checked;
    if (r != answer) ++different;
    if (changed) ++randomChanges;
    if ((changed || r != answer) && !failed.exchange(true)) {
        ::perf::state::Note(::perf::state::Id::Override, ::perf::state::Level::Locked, "value_or_rng");
        Log("ship_override_span: mismatch; using original");
    }
    return r;
}

void* fleetHook() { return reinterpret_cast<void*>(image + sdk::fn::CFleet_HasScriptedOverride); }
void* shipHook() { return reinterpret_cast<void*>(image + sdk::fn::CShip_HasScriptedOverride); }
}  // namespace

void Install(uintptr_t base) {
    image = base;
    ready = prepare(base) &&
        edge(sdk::site::ShipOverride_FromLeader, sdk::fn::CFleet_HasScriptedOverride) &&
        edge(sdk::site::ShipOverride_FromFleet, sdk::fn::CShip_HasScriptedOverride) &&
        MH_CreateHook(fleetHook(), (void*)has, (void**)&original) == MH_OK &&
        MH_CreateHook(shipHook(), (void*)hasComponent, (void**)&native) == MH_OK;
    state::Check(state::Id::Override, ready);
    Log("ship_override_span: %s", ready ? "validated" : "native: hook, edge or SDK mismatch");
}

void Apply(int v) {
    unsigned m = (v == 1 || v == 2) ? unsigned(v) : 0;
    if (wanted.exchange(m) != m) Log("ship_override_span=%u", m);
}

// Only at the tick boundary. A partial transition can never enable the
// replacement: the mode of the tick's own thread is published last.
void Begin() {
    if (!ready) return;
    unsigned next = failed.load(std::memory_order_relaxed) ? 0 : wanted.load(std::memory_order_relaxed);
    if (live != (next != 0)) {
        const auto queue = next ? MH_QueueEnableHook : MH_QueueDisableHook;
        if (queue(fleetHook()) != MH_OK || queue(shipHook()) != MH_OK || MH_ApplyQueued() != MH_OK) {
            ready = false;
            ::perf::state::Note(::perf::state::Id::Override, ::perf::state::Level::Locked, "transition");
            Log("ship_override_span: transition failed; using original");
            return;
        }
        live = next != 0;
    }
    mode = next;
}
void End() { mode = 0; }
void Report() {
    Log("ship_override_span: checked=%llu diff=%llu rng=%llu disabled=%d",
        checked.load(), different.load(), randomChanges.load(), int(failed.load() || !ready));
}
}  // namespace perf::ship_override_span
