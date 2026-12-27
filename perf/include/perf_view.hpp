#pragma once
#include <cstdint>
#include <string>

// Leaving a system in a large battle. (Entering one: perf_trails.hpp.)
//
// system_exit_batch: when the view leaves a system, the engine destroys its particles, meshes and strike crafts one by
//   one, and takes each out of an unsorted array by searching it from the front and moving everything behind it. With
//   n objects that is n * n steps: 300,000 particles took 17 seconds. Inside the functions that drop a system's
//   graphics, a removal now clears the object's slot, found through a table, and one pass at the end closes the gaps.
//   The arrays end up with the same elements in the same order; destruction itself is the engine's own.
//
// 0 = off (the engine's code runs untouched), 1 = on, 2 = on, with every array compared with what
// the engine's own loop would have left (slow).
namespace perf::view {
void Install(uintptr_t base);
void Apply(int exit_batch);
bool ShareCrafts();   // the strike craft update goes through perf_flock from now on, whatever exit_batch is
bool ExitBatchOn();   // shared craft hooks must remain while system_exit_batch owns view teardown
bool Waits();         // the updates of ships and crafts both come through here, and can wait for the next picture (perf_render.hpp)
void StopCrafts();
void Drain();  // before the hooks go: no removal may be pending
std::string Stats(double ms_per_cycle);

// The ship graphics update can be hooked once only, and this module owns the hook. The frame timer (perf_phase) runs
// inside it: ShareShips hands over the timer's wrapper and what it has to call, before Apply; false = not hooked here.
using ShipsFn = void (*)(void* self, float, float, const void* system);
bool ShareShips(ShipsFn wrapper, ShipsFn* inner);
void ShipsTimer(bool on);
}  // namespace perf::view
