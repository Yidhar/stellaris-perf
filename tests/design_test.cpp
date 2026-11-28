// Offline test of perf_design (no game): a stand-in for the engine's design ranking is compiled here (a design's
// upkeep of one resource: per table the value and, unless it is 0, the category's two multiplier calls; the lookup that
// ranks the designs by it), hooked the way the plugin hooks the engine's, and driven with a clock, an input state and
// a GUI context the test steps. Exit code = failed checks.
//
//   build\Release\design_test.exe
#include "perf_design.hpp"
#include "perf_input.hpp"
#include "perf_phase.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <windows.h>
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <thread>

// What perf_design.cpp takes from the rest of the plugin.
namespace perf::phase {
int g_test_gui_depth = 0;  // one value for every thread: a second thread "inside the GUI" is not the caches' owner
bool g_test_commands_outside = true;
int GuiDepth() { return g_test_gui_depth; }
bool CommandsOutsideGui() { return g_test_commands_outside; }
}  // namespace perf::phase
namespace perf {
uint64_t g_test_generation = 1;
uint64_t Generation() { return g_test_generation; }
void Log(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("  [log] ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
}  // namespace perf

// ---- the stand-in engine (external linkage and addresses taken: the calls stay calls with these signatures) --------

struct Table {  // one upkeep table of a design: its economic category and its value of the asked resource
    const void* category;
    int64_t value;
};
struct Stage {
    int count;
    Table tables[24];
};
struct Unit {  // CShipGrowthStageEconomicUnit
    int32_t country;
    const Stage* stage;
    const void* modifier;
};
static_assert(offsetof(Unit, country) == sdk::rt::CShipGrowthStageEconomicUnit_country &&
              offsetof(Unit, stage) == sdk::rt::CShipGrowthStageEconomicUnit_stage &&
              offsetof(Unit, modifier) == sdk::rt::CShipGrowthStageEconomicUnit_modifier, "the stand-in unit's layout");

std::atomic<int> g_global_calls{ 0 }, g_resource_calls{ 0 }, g_upkeep_calls{ 0 }, g_latest_calls{ 0 };
volatile int g_drift = 0;         // 1: the multipliers of a category change from call to call (never in the engine)
volatile int g_throw_global = 0;  // the next global call throws
volatile int64_t g_bias = 0;      // added to every design's value: "the game state changed"
const void* volatile g_nest = nullptr;  // a unit the next resource call evaluates in the middle of the running evaluation
int64_t g_nested_value = 0;
int64_t* FakeUpkeep(const void* unit, int64_t* out, const void* resource, int64_t mult, void* tooltip);

int64_t GlobalOf(const void* category, const void* modifier) { return (int64_t)(((uintptr_t)category * 7 + (uintptr_t)modifier * 3) % 9000) - 2000; }
int64_t ResourceOf(const void* category, const void* resource, const void* modifier) {
    return (int64_t)(((uintptr_t)category * 13 + (uintptr_t)resource * 5 + (uintptr_t)modifier) % 5000) - 1000;
}

__declspec(noinline) uint64_t FakeGlobal(void* unit, const void* category, const void* scope, const void* modifier, int64_t* sum, void* tooltip) {
    (void)unit, (void)scope, (void)tooltip;
    const int n = ++g_global_calls;
    if (g_throw_global) {
        g_throw_global = 0;
        throw 5;
    }
    *sum += GlobalOf(category, modifier) + (g_drift ? n : 0);
    return 0x1111;
}
__declspec(noinline) uint64_t FakeResource(void* unit, const void* category, const void* scope, const void* resource, const void* modifier,
                                           int64_t* sum, void* tooltip) {
    (void)unit, (void)scope, (void)tooltip;
    ++g_resource_calls;
    if (const void* nest = g_nest) {
        g_nest = nullptr;
        FakeUpkeep(nest, &g_nested_value, resource, 100000, nullptr);
    }
    *sum += ResourceOf(category, resource, modifier);
    return 0x2222;
}

int64_t Scale(int64_t value, int64_t factor) { return value * factor / 100000; }

// CalcResource<upkeep>: every table's value; unless it is 0, the category's multipliers.
__declspec(noinline) int64_t* FakeUpkeep(const void* unit_, int64_t* out, const void* resource, int64_t mult, void* tooltip) {
    const Unit* unit = (const Unit*)unit_;
    ++g_upkeep_calls;
    *out = 0;
    int64_t total = g_bias;
    int scope = 0;
    for (int i = 0; i < unit->stage->count; ++i) {
        const Table& t = unit->stage->tables[i];
        int64_t value = Scale(t.value, mult);
        if (value != 0) {
            int64_t sum = 0;
            FakeGlobal(nullptr, t.category, &scope, unit->modifier, &sum, tooltip);
            FakeResource(nullptr, t.category, &scope, resource, unit->modifier, &sum, tooltip);
            if (sum != 0) value = Scale(value, 100000 + sum);
        }
        total += value;
    }
    *out = total;
    return out;
}

int64_t Reference(const Stage& stage, const void* modifier, const void* resource, int64_t mult) {
    int64_t total = g_bias;
    for (int i = 0; i < stage.count; ++i) {
        int64_t value = Scale(stage.tables[i].value, mult);
        if (value != 0) {
            const int64_t sum = GlobalOf(stage.tables[i].category, modifier) + ResourceOf(stage.tables[i].category, resource, modifier);
            if (sum != 0) value = Scale(value, 100000 + sum);
        }
        total += value;
    }
    return total;
}

// CCountry::GetLatestShipDesign: the candidate with the highest upkeep of the resource; `name` counts ten times.
Stage g_designs[4];
volatile int g_candidates = 3;
char g_resource_tag, g_country_modifier;
__declspec(noinline) void* FakeLatest(const void* country, uint64_t* out, const void* size, int32_t owner, const void* name, bool auto_only,
                                      bool buildable_only, const void* table, bool flag) {
    (void)table;
    ++g_latest_calls;
    *out = 0xFFFFFFFFull;
    int64_t best = 0;
    for (int i = 0; i < g_candidates; ++i) {
        const Unit unit = { (int32_t)(uintptr_t)country, &g_designs[i], &g_country_modifier };
        int64_t value = 0;
        FakeUpkeep(&unit, &value, &g_resource_tag, 100000, nullptr);
        value += (int64_t)((uintptr_t)size & 0xFF) + owner * 3 + (auto_only ? 100 : 0) + (buildable_only ? 200 : 0) + (flag ? 400 : 0);
        if (name == &g_designs[i]) value *= 10;
        if ((uint32_t)*out == 0xFFFFFFFFu || value > best) {
            best = value;
            *out = (uint64_t)(uint32_t)(1000 + i) | ((uint64_t)(uint32_t)(best & 0x7FFF) << 32);
        }
    }
    return out;
}

namespace {

int g_failed = 0, g_checked = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        ++g_checked;                                                   \
        if (!(cond)) {                                                 \
            ++g_failed;                                                \
            printf("FAILED line %d: %s\n", __LINE__, #cond);          \
        }                                                              \
    } while (0)

uint8_t* Code(void* function) {
    uint8_t* code = (uint8_t*)function;
    while (code[0] == 0xE9) code += 5 + *(int32_t*)(code + 1);  // an incremental-link thunk
    return code;
}

// The return address of the direct call to `target` inside `function`.
uintptr_t ReturnOfCall(void* function, void* target) {
    uint8_t* code = Code(function);
    for (uint8_t* p = code; p < code + 0x300; ++p) {
        if (p[0] != 0xE8) continue;
        uint8_t* to = p + 5 + *(int32_t*)(p + 1);
        if (to == (uint8_t*)target || to == Code(target)) return (uintptr_t)p + 5;
    }
    return 0;
}

// ---- the clock and the input state --------------------------------------------------------------------------------

uint64_t g_now = 500000;
perf::input::Actions g_actions = { 1, 0 };
void Clock(uint64_t* now, perf::input::Actions* actions) {
    *now = g_now;
    *actions = g_actions;
}
void Press() {  // a key or button went down or up now
    ++g_actions.epoch;
    g_actions.changed_ms = g_now;
}

char g_cat_hull, g_cat_part, g_cat_other, g_modifier_a, g_modifier_b, g_resource_a, g_resource_b;

int64_t Ask(const Unit& unit, const void* resource, int64_t mult = 100000, void* tooltip = nullptr, bool* returned_out = nullptr) {
    int64_t value = -777;
    int64_t* r = FakeUpkeep(&unit, &value, resource, mult, tooltip);
    if (returned_out) *returned_out = r == &value;
    return value;
}

uint64_t Latest(const void* country, const void* size, int32_t owner, const void* name, bool a, bool b, const void* table, bool c,
                bool* returned_out = nullptr) {
    uint64_t result = 0x5555555555555555ull;
    void* r = FakeLatest(country, &result, size, owner, name, a, b, table, c);
    if (returned_out) *returned_out = r == &result;
    return result;
}

}  // namespace

int main() {
    using namespace perf;
    // a hull table, component tables (one without the resource, one with a tiny value that scales to 0), one other
    Stage ship = { 7, { { &g_cat_hull, 250000 }, { &g_cat_part, 12000 }, { &g_cat_part, 0 }, { &g_cat_part, 34567 }, { &g_cat_part, 90000 },
                        { &g_cat_other, 5000 }, { &g_cat_part, 1 } } };
    const Unit unit = { 3, &ship, &g_modifier_a };
    const int tables_with_value = 6, categories_with_value = 3;

    // 0. the stand-in on its own: every table with a value asks both multipliers
    CHECK(Ask(unit, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000));
    CHECK(g_global_calls == tables_with_value && g_resource_calls == tables_with_value);
    CHECK(Ask(unit, &g_resource_a, 30000) == Reference(ship, &g_modifier_a, &g_resource_a, 30000));  // the tiny table scales to 0
    CHECK(g_global_calls == 2 * tables_with_value - 1);

    const uintptr_t global_return = ReturnOfCall((void*)&FakeUpkeep, (void*)&FakeGlobal);
    const uintptr_t resource_return = ReturnOfCall((void*)&FakeUpkeep, (void*)&FakeResource);
    printf("stand-in evaluation at %p, its multiplier calls return to %p and %p\n", (void*)Code((void*)&FakeUpkeep), (void*)global_return,
           (void*)resource_return);
    if (!global_return || !resource_return) {
        printf("FAILED: the compiler did not emit direct calls for the stand-in's multiplier calls\n");
        return 100;
    }

    CHECK(MH_Initialize() == MH_OK);
    design::detail::SetClock(&Clock);
    CHECK(design::detail::InstallAt((void*)&FakeUpkeep, (void*)&FakeLatest, (void*)&FakeGlobal, (void*)&FakeResource, global_return,
                                    resource_return));
    CHECK(design::CacheInstalled() && design::OnceInstalled());

    // 1. both off: as without the hooks
    design::SetCacheMode(0);
    design::SetOnceMode(0);
    g_global_calls = g_resource_calls = g_upkeep_calls = 0;
    bool returned = false;
    CHECK(Ask(unit, &g_resource_a, 100000, nullptr, &returned) == Reference(ship, &g_modifier_a, &g_resource_a, 100000) && returned);
    CHECK(g_global_calls == tables_with_value && g_resource_calls == tables_with_value && design::Read().value_asked == 0);

    // 2. design_upkeep_once: a category's multipliers once per evaluation, the result the engine's
    design::SetOnceMode(1);
    g_global_calls = g_resource_calls = 0;
    CHECK(Ask(unit, &g_resource_a, 100000, nullptr, &returned) == Reference(ship, &g_modifier_a, &g_resource_a, 100000) && returned);
    CHECK(g_global_calls == categories_with_value && g_resource_calls == categories_with_value);
    design::Counters c = design::Read();
    CHECK(c.once_computed == categories_with_value && c.once_kept == tables_with_value - categories_with_value && c.value_asked == 1);
    // every evaluation starts over: another modifier, another resource, another multiplier
    const Unit unit_b = { 3, &ship, &g_modifier_b };
    CHECK(Ask(unit_b, &g_resource_a) == Reference(ship, &g_modifier_b, &g_resource_a, 100000));
    CHECK(Ask(unit, &g_resource_b) == Reference(ship, &g_modifier_a, &g_resource_b, 100000));
    CHECK(Ask(unit, &g_resource_a, 250000) == Reference(ship, &g_modifier_a, &g_resource_a, 250000));
    CHECK(g_global_calls == 4 * categories_with_value);
    // a tooltip wants every table's lines: the engine's calls, all of them
    g_global_calls = g_resource_calls = 0;
    int tooltip = 0;
    CHECK(Ask(unit, &g_resource_a, 100000, &tooltip) == Reference(ship, &g_modifier_a, &g_resource_a, 100000));
    CHECK(g_global_calls == tables_with_value && g_resource_calls == tables_with_value);
    // more categories than the table holds: the rest is computed every time, the result is still the engine's
    Stage wide = { 24, {} };
    static char cats[12];
    for (int i = 0; i < 24; ++i) wide.tables[i] = { &cats[i % 12], 1000 * (i + 1) };
    const Unit unit_wide = { 3, &wide, &g_modifier_a };
    g_global_calls = 0;
    CHECK(Ask(unit_wide, &g_resource_a) == Reference(wide, &g_modifier_a, &g_resource_a, 100000));
    CHECK(g_global_calls == 8 + 2 * 4);  // eight kept after their first table, four computed for both of theirs
    // calls from anywhere else are the engine's own, during an evaluation or not
    int64_t sum = 5;
    g_global_calls = g_resource_calls = 0;
    CHECK(FakeGlobal(nullptr, &g_cat_part, nullptr, &g_modifier_a, &sum, nullptr) == 0x1111 && g_global_calls == 1);
    CHECK(FakeResource(nullptr, &g_cat_part, nullptr, &g_resource_a, &g_modifier_a, &sum, nullptr) == 0x2222 && g_resource_calls == 1);
    CHECK(sum == 5 + GlobalOf(&g_cat_part, &g_modifier_a) + ResourceOf(&g_cat_part, &g_resource_a, &g_modifier_a));
    // an exception passes through to the caller, and the next evaluation starts clean
    g_throw_global = 1;
    int thrown = 0;
    try {
        Ask(unit, &g_resource_a);
    } catch (int e) {
        thrown = e;
    }
    CHECK(thrown == 5);
    g_global_calls = 0;
    CHECK(Ask(unit, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000) && g_global_calls == categories_with_value);
    // an evaluation inside another one on the same thread: each has its own multipliers
    g_nest = &unit_b;
    g_global_calls = 0;
    CHECK(Ask(unit, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000));
    CHECK(g_nested_value == Reference(ship, &g_modifier_b, &g_resource_a, 100000) && g_global_calls == 2 * categories_with_value);
    // several threads at once, each with its own table
    {
        std::atomic<int> wrong{ 0 };
        std::thread workers[4];
        for (int t = 0; t < 4; ++t) {
            workers[t] = std::thread([&, t] {
                const Unit mine = { 10 + t, &ship, t % 2 ? (const void*)&g_modifier_a : (const void*)&g_modifier_b };
                for (int i = 0; i < 2000; ++i) {
                    if (Ask(mine, &g_resource_a) != Reference(ship, mine.modifier, &g_resource_a, 100000)) ++wrong;
                }
            });
        }
        for (std::thread& w : workers) w.join();
        CHECK(wrong == 0);
    }

    // 3. verify: the engine computes everything; multipliers that differ within an evaluation are counted
    design::SetOnceMode(2);
    c = design::Read();
    g_global_calls = 0;
    CHECK(Ask(unit, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000) && g_global_calls == tables_with_value);
    CHECK(design::Read().once_mismatches == c.once_mismatches && design::Read().once_kept == c.once_kept + tables_with_value - categories_with_value);
    g_drift = 1;
    c = design::Read();
    Ask(unit, &g_resource_a);
    CHECK(design::Read().once_mismatches == c.once_mismatches + tables_with_value - categories_with_value);
    design::SetOnceMode(1);  // on, such an engine would get the first table's multipliers for the others (it is how the memo shows)
    g_global_calls = 0;
    Ask(unit, &g_resource_a);
    CHECK(g_global_calls == categories_with_value);
    g_drift = 0;
    design::SetOnceMode(0);

    // 4. latest_design_cache, a design's value: only inside the GUI, only for the thread that owns the caches
    design::SetCacheMode(1);
    g_upkeep_calls = 0;
    for (int i = 0; i < 3; ++i) CHECK(Ask(unit, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000));
    CHECK(g_upkeep_calls == 3 && design::Read().value_kept == 0);
    phase::g_test_gui_depth = 1;
    g_upkeep_calls = 0;
    for (int i = 0; i < 5; ++i) {
        g_now += 16;
        CHECK(Ask(unit, &g_resource_a, 100000, nullptr, &returned) == Reference(ship, &g_modifier_a, &g_resource_a, 100000) && returned);
    }
    CHECK(g_upkeep_calls == 1 && design::Read().value_kept == 4);
    // the owner, the stage, the modifier, the resource and the multiplier are the question
    Stage other = ship;
    other.tables[0].value = 111111;
    const Unit by_country = { 4, &ship, &g_modifier_a }, by_stage = { 3, &other, &g_modifier_a };
    g_upkeep_calls = 0;
    for (int i = 0; i < 2; ++i) {
        CHECK(Ask(by_country, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000));
        CHECK(Ask(by_stage, &g_resource_a) == Reference(other, &g_modifier_a, &g_resource_a, 100000));
        CHECK(Ask(unit_b, &g_resource_a) == Reference(ship, &g_modifier_b, &g_resource_a, 100000));
        CHECK(Ask(unit, &g_resource_b) == Reference(ship, &g_modifier_a, &g_resource_b, 100000));
        CHECK(Ask(unit, &g_resource_a, 30000) == Reference(ship, &g_modifier_a, &g_resource_a, 30000));
    }
    CHECK(g_upkeep_calls == 5);
    // with a tooltip: never kept
    g_upkeep_calls = 0;
    for (int i = 0; i < 2; ++i) CHECK(Ask(unit, &g_resource_a, 100000, &tooltip) == Reference(ship, &g_modifier_a, &g_resource_a, 100000));
    CHECK(g_upkeep_calls == 2);

    // 5. what ends an answer: a second of real time, the game day, a key or button 100 ms ago
    design::detail::Forget();
    g_upkeep_calls = 0;
    CHECK(Ask(unit, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000) && g_upkeep_calls == 1);
    g_bias = 40;  // the game state changed without anything the cache can see
    const int64_t before = Reference(ship, &g_modifier_a, &g_resource_a, 100000) - 40;
    g_now += 900;
    CHECK(Ask(unit, &g_resource_a) == before && g_upkeep_calls == 1);
    g_now += 100;  // a second old
    CHECK(Ask(unit, &g_resource_a) == before + 40 && g_upkeep_calls == 2);
    g_bias = 90;
    ++g_test_generation;  // another game day
    CHECK(Ask(unit, &g_resource_a) == before + 90 && g_upkeep_calls == 3);
    g_bias = 10;
    g_now += 50;
    Press();
    for (int i = 0; i < 5; ++i) {  // until the press has settled, what was shown stays
        g_now += 16;
        CHECK(Ask(unit, &g_resource_a) == before + 90);
    }
    CHECK(g_upkeep_calls == 3);
    g_now += 40;  // 120 ms after the press: asked once, then kept again
    CHECK(Ask(unit, &g_resource_a) == before + 10 && g_upkeep_calls == 4);
    for (int i = 0; i < 3; ++i) {
        g_now += 16;
        CHECK(Ask(unit, &g_resource_a) == before + 10);
    }
    CHECK(g_upkeep_calls == 4);
    // a question first asked while a press settles: answered, kept until it has settled, then asked once more
    g_now += 500;
    Press();
    g_now += 10;
    g_bias = 20;
    CHECK(Ask(by_country, &g_resource_b) == Reference(ship, &g_modifier_a, &g_resource_b, 100000) && g_upkeep_calls == 5);
    g_bias = 30;
    g_now += 30;
    CHECK(Ask(by_country, &g_resource_b) == Reference(ship, &g_modifier_a, &g_resource_b, 100000) - 10 && g_upkeep_calls == 5);
    g_now += 70;
    CHECK(Ask(by_country, &g_resource_b) == Reference(ship, &g_modifier_a, &g_resource_b, 100000) && g_upkeep_calls == 6);
    g_now += 16;
    CHECK(Ask(by_country, &g_resource_b) == Reference(ship, &g_modifier_a, &g_resource_b, 100000) && g_upkeep_calls == 6);
    g_bias = 0;
    // another thread inside the GUI context is not the caches' owner: the engine answers it
    {
        int calls = 0;
        std::thread([&] {
            const int n0 = g_upkeep_calls;
            for (int i = 0; i < 3; ++i) Ask(unit, &g_resource_a);
            calls = g_upkeep_calls - n0;
        }).join();
        CHECK(calls == 3);
    }

    // 6. latest_design_cache, the lookup: one engine call per question; the table argument is no part of it
    design::detail::Forget();
    g_designs[0] = ship;
    g_designs[1] = other;
    g_designs[2] = wide;
    g_now += 2000;
    char size_a, size_b, country_a, country_b;
    g_latest_calls = g_upkeep_calls = 0;
    const uint64_t first = Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false, &returned);
    CHECK(returned && g_latest_calls == 1 && g_upkeep_calls == 3 && (uint32_t)first >= 1000 && (uint32_t)first < 1003);
    for (int i = 0; i < 6; ++i) {
        g_now += 16;
        CHECK(Latest(&country_a, &size_a, 0, &g_designs[0], false, true, (const void*)(uintptr_t)(0x1000 + i), false, &returned) == first && returned);
    }
    CHECK(g_latest_calls == 1 && g_upkeep_calls == 3 && design::Read().latest_kept == 6);
    // every other part of the question asks the engine once; the designs' values are not evaluated again
    g_latest_calls = g_upkeep_calls = 0;
    for (int i = 0; i < 2; ++i) {
        Latest(&country_a, &size_b, 0, &g_designs[0], false, true, nullptr, false);
        Latest(&country_a, &size_a, 1, &g_designs[0], false, true, nullptr, false);
        Latest(&country_a, &size_a, 0, &g_designs[1], false, true, nullptr, false);
        Latest(&country_a, &size_a, 0, nullptr, false, true, nullptr, false);
        Latest(&country_a, &size_a, 0, &g_designs[0], true, true, nullptr, false);
        Latest(&country_a, &size_a, 0, &g_designs[0], false, false, nullptr, false);
        Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, true);
    }
    CHECK(g_latest_calls == 7 && g_upkeep_calls == 0);
    // another country: other designs' values (the stand-in's unit carries the country)
    g_latest_calls = g_upkeep_calls = 0;
    CHECK(Latest(&country_b, &size_a, 0, &g_designs[0], false, true, nullptr, false) != 0 && g_latest_calls == 1 && g_upkeep_calls == 3);
    // the same rules end it: the game day, a settled press
    g_latest_calls = 0;
    ++g_test_generation;
    Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false);
    CHECK(g_latest_calls == 1);
    Press();
    g_now += 60;
    Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false);
    CHECK(g_latest_calls == 1);
    g_now += 60;
    Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false);
    Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false);
    CHECK(g_latest_calls == 2);
    // outside the GUI: the engine, every time
    phase::g_test_gui_depth = 0;
    g_latest_calls = 0;
    for (int i = 0; i < 3; ++i) CHECK(Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false) == first);
    CHECK(g_latest_calls == 3);
    phase::g_test_gui_depth = 1;

    // 7. verify: the engine answers every time; an answer that changed counts once per change
    design::SetCacheMode(2);
    design::detail::Forget();
    g_now += 2000;
    c = design::Read();
    g_latest_calls = 0;
    for (int i = 0; i < 4; ++i) CHECK(Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false) == first);
    CHECK(g_latest_calls == 4 && design::Read().latest_mismatches == c.latest_mismatches && design::Read().value_mismatches == c.value_mismatches);
    CHECK(design::Read().latest_kept == c.latest_kept + 3);
    g_candidates = 1;  // the game state changed: only the first design is left, and it is another answer
    g_bias = 7;
    const uint64_t changed = Latest(&country_a, &size_a, 0, &g_designs[1], false, true, nullptr, false);
    const uint64_t again = Latest(&country_a, &size_a, 0, &g_designs[1], false, true, nullptr, false);
    CHECK(changed == again && (uint32_t)changed == 1000);
    CHECK(Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false) != first);
    CHECK(design::Read().latest_mismatches == c.latest_mismatches + 1 && design::Read().value_mismatches == c.value_mismatches + 1);
    g_candidates = 3;
    g_bias = 0;

    // 8. the caches need commands kept out of the GUI context
    phase::g_test_commands_outside = false;
    design::SetCacheMode(1);
    CHECK(!design::CacheInstalled());
    design::detail::Forget();
    g_latest_calls = 0;
    for (int i = 0; i < 3; ++i) Latest(&country_a, &size_a, 0, &g_designs[0], false, true, nullptr, false);
    CHECK(g_latest_calls == 3);
    phase::g_test_commands_outside = true;

    // 9. both on together, as shipped: the lookup's values come from the engine once, with each category once
    design::SetCacheMode(1);
    design::SetOnceMode(1);
    design::detail::Forget();
    g_now += 2000;
    g_latest_calls = g_upkeep_calls = g_global_calls = 0;
    for (int i = 0; i < 50; ++i) {
        g_now += 16;
        CHECK(Latest(&country_a, &size_a, 0, &g_designs[i % 2], false, true, nullptr, false) != 0);
    }
    CHECK(g_latest_calls == 2 && g_upkeep_calls == 3 && g_global_calls == 3 + 3 + 16);

    // 10. the hooks removed: the engine's own calls again
    CHECK(MH_DisableHook(MH_ALL_HOOKS) == MH_OK);
    g_global_calls = g_upkeep_calls = 0;
    CHECK(Ask(unit, &g_resource_a) == Reference(ship, &g_modifier_a, &g_resource_a, 100000) && g_global_calls == tables_with_value);
    MH_Uninitialize();

    printf("%s\n", design::Stats(1e-6).c_str());
    printf("%d checks, %d failed\n", g_checked, g_failed);
    return g_failed;
}
