#pragma once
#include <cstdint>
#include <string>

// mesh_instances: hulls, turrets and every other mesh. For each object the engine's mesh pass writes a small constant
//   buffer, binds it and issues one draw call. Here the constants of the whole list are written into one large buffer, by
//   several threads, and neighbours in the list that differ in nothing but those constants become one instanced draw: the
//   same triangles in the same order. The shaders for that are made from the engine's own text, in memory, and compiled in
//   the background (perf_instanced_shader.hpp; the results are kept on disk, perf_shader_cache.hpp). Until a pair is
//   ready, and where a text is not understood, the engine's shaders and one call per object stay.
//   The engine draws through a table of function pointers; ours are in it only while a mesh pass runs.
//
// 0 = off (the engine's code runs untouched), 1 = on, 2 = on, and one pass in seventeen is drawn twice, by the engine and
// by the plugin, from the same starting picture, and compared byte for byte (slow).
namespace perf::instances {
void InstallEarly(uintptr_t base);   // before the game makes its shaders
bool KeepsTexts();   // every shader text comes by from the start of the game on, also with the option off
bool Seen(void* shader);        // its text came by
void Missed();                  // a shader was made before the plugin could read its text
void OnAppUpdate(bool needed);  // the game's thread, no picture being drawn: what was missed is made again, once a game
void Apply(int mode, bool turretPass);   // settings worker, after the turret store has applied its own transition
bool WatchPass();   // for the turret store: the mesh pass comes by here whatever the mode; false: it cannot
void Drain();      // before the hooks go: the engine's own way, and no pass is on its way
void Shutdown();   // after they are gone: the compiling threads have ended
std::string Stats(double ms_per_cycle);
}  // namespace perf::instances
