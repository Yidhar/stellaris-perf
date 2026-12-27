#pragma once
#include <cstdint>
#include <string>

// craft_trail_batch: every strike craft's trail is a short triangle strip in vertex buffers of its own, written anew
//   each time the craft moves and drawn with a call of its own. All of them are drawn in a row with the same shaders and
//   states, bound once before the first. The strips are joined into a few large buffers and drawn with one call each:
//   the same triangles in the same order. The crafts' own buffers are neither written nor, for new crafts, created,
//   which also makes entering a system in a large battle fast and saves their memory.
//   Whenever the engine's own drawing takes over (option off, plugin unloaded, no memory for a large buffer), every
//   craft's buffer is written first.
//
// 0 = off (the engine's code runs untouched), 1 = on, 2 = the engine's own way for the picture, with the joined strips
// built and compared: vertices, triangles, what is in the crafts' buffers, and now and then both pictures (slow).
namespace perf::trails {
void Install(uintptr_t base);
void Apply(int mode);
void Drain();     // before the hooks go: the crafts' own buffers are written again
void Shutdown();  // after they are gone
void Release();   // the game's thread: the map goes
bool Batched();   // mode 1 and possible
void Touched();   // the game's thread: crafts' vertices were written by somebody else (perf_flock)
std::string Stats(double ms_per_cycle);
}  // namespace perf::trails
