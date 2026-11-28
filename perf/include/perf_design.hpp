#pragma once

#include "perf_input.hpp"

#include <cstdint>
#include <string>

namespace perf::design {

// "Which design is this ship's latest?" The engine has no version to compare: CCountry::GetLatestShipDesign goes
// through every design of the country (and the global ones for some country types), and for each one of the asked
// ship size it works out that design's upkeep of the size's evaluation_resource (common/ship_sizes; energy unless
// scripted). The design with the highest upkeep is the latest; one named like the ship's own counts ten times
// (SHIP_DESIGN_SAME_NAME_FACTOR). CShip::CalcLatestDesign asks this for a ship, and the upgrade checks ask it for
// the ships they look at: the fleet window's upgrade button (every frame) and the outliner's fleet rows once per
// design in the fleet, the upgrade cost for every ship, the AI per fleet, the station orders per candidate planet.
//
// A design's upkeep of one resource (CEconomicUnitCollection<CShipGrowthStageEconomicUnit>::CalcResource<upkeep>)
// takes the hull's and every distinct component template's table value, and for each one that is not 0 applies the
// upkeep multipliers of the table's economic category and its parents: with the game's categories that is twelve
// lookups in the country's modifier, each a linear search of all its entries, plus the triggers of the triggered
// modifiers that have a value. That is why a component costs time here exactly when its upkeep has the evaluation
// resource, and why the cost grows with the mods' components and modifiers.
//
// Two things are done about it.
//
// design_upkeep_once: inside one such evaluation the multipliers depend on the category, the scope, the resource and
// the modifier, and only the category changes from table to table. They are computed for the first table of a
// category and reused for the others of the same evaluation (the two multiplier calls of the evaluation are answered
// together; every table's own arithmetic is the engine's). Same result on every thread and for every caller: the
// simulation, the AI and the GUI alike. 0 = off, 1 = on, 2 = verify (the engine computes them again and the two
// are compared).
//
// latest_design_cache: the per-frame GUI asks the same question for every ship of a fleet, frame after frame. While
// the calling thread is inside a per-frame GUI update (phase::GuiDepth; never while commands or a tick run), the
// answers are kept: GetLatestShipDesign's for the same country, ship size, owner kind, name and flags, and a
// design's upkeep value for the same owner, growth stage, modifier and resource. Both for at most a second of real
// time and never across a game day. A key or mouse button going down or up ends them as well, 100 ms later (the
// time its effect needs to reach the game state); until then the GUI keeps what it showed before, and then it asks
// once. Display only. 0 = off, 1 = on, 2 = verify (the engine answers every time and the kept answer is compared).

// Hooks the functions (they pass through while both modes are 0). False when a hook could not be placed.
bool Install(uintptr_t base);
void SetCacheMode(int mode);  // latest_design_cache
void SetOnceMode(int mode);   // design_upkeep_once
bool CacheInstalled();
bool OnceInstalled();

struct Counters {
    // GetLatestShipDesign inside the GUI: answered from the cache / by the engine (cycles: TSC inside the engine)
    uint64_t latest_kept, latest_asked, latest_mismatches, latest_cycles;
    // a design's upkeep value: answered from the GUI's cache / evaluated by the engine (any caller, any thread)
    uint64_t value_kept, value_asked, value_mismatches, value_cycles;
    // category multipliers inside the evaluations: reused / computed
    uint64_t once_kept, once_computed, once_mismatches;
};
Counters Read();
std::string Stats(double ms_per_cycle);

// For the offline test (tests/design_test.cpp), which has no engine: the hooks on given functions, the return
// addresses of the evaluation's two multiplier calls, and the clock and input state replaced by a source the test steps.
namespace detail {
using Clock = void (*)(uint64_t* now_ms, perf::input::Actions* actions);
bool InstallAt(void* upkeep, void* latest, void* global, void* resource, uintptr_t global_return, uintptr_t resource_return);
void SetClock(Clock clock);
void Forget();  // empties the caches and lets another thread own them
}  // namespace detail

}  // namespace perf::design
