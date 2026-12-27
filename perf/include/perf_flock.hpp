#pragma once
#include "perf_boids.hpp"

#include <cstdint>
#include <string>

// craft_display: the strike crafts of the system in view, moved, placed and put into the draw lists by the plugin.
//   The engine updates each craft's graphics object, entity, mesh and seven engine flames one after another on the main
//   thread, and walks all of them again for the picture. Here a compact array holds what a craft needs; the plugin's own
//   threads work through it at the same moment of the frame, and the results are put into the engine's objects, which
//   stay as shells for whatever else looks at them (shots, hits, explosions). The simulation is only read.
//
// 0 = off (the engine's code runs untouched), 1 = the engine's own way of flying, 2 = flocking (perf_boids.hpp),
// 3 = the engine does everything, and what mode 1 would have written is compared with it bit by bit (slow).
//
// The threads work only while the main thread waits for them inside the engine's own graphics update or draw: the game
// simulates at another moment of the same thread, so what is read does not change under them.
namespace perf::flock {
void Install(uintptr_t base);
void Apply(int mode, const boids::Params& params);
void Drain();      // before the hooks go: everything is the engine's again
void Forget();     // the game's thread: the map goes; the engine's objects with it
// in place of the engine's strike craft update; false: not done, the engine's is to run
bool Update(uintptr_t manager, float dt, void (*engine)(uintptr_t, float));
bool Resident();   // the scene thread has the crafts (perf_fleet.hpp); the game's thread asks
void Shutdown();   // after the hooks are gone
std::string Stats(double ms_per_cycle);
}  // namespace perf::flock
