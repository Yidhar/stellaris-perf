#pragma once
#include <cstdint>
#include <string>

// craft_lookup: when a strike craft shoots, its target's graphics get a projectile, and for that the engine looks for the
//   shooter's graphics: from the front of the list of every craft on screen, resolving each one's id in the database.
//   With 32,000 crafts that is a walk through as many cold objects per shot. The answer is now taken from a table of
//   ids (perf_craft_table.hpp) and checked at the entry itself. Reads only; same entry, also where an id is there twice.
//
// 0 = off (the engine's code runs untouched), 1 = on, 2 = every answer compared with the engine's, which is used.
namespace perf::crafts {
void Install(uintptr_t base);
void Apply(int mode);
std::string Stats(double ms_per_cycle);
}  // namespace perf::crafts
