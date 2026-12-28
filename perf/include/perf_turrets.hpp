#pragma once
#include <cstdint>
#include <string>

// turret_store: ships with very many turrets. The engine keeps an entity, a mesh object and several list entries for every
//   turret and walks over all of them five or six times a frame, on one thread. Here the turrets of such a section are kept
//   in one compact table: 128 bytes each, one behind the other. Several threads turn them, and their matrices are written
//   straight into the buffer the mesh pass draws from.
//   The engine's own walks see a short list: one turret of each kind, which stands for the others in the draw lists, and
//   those that fire, charge or show an effect at the moment; for these the engine's own function still does everything.
//   The engine's objects of the others are brought up to date when somebody asks for them.
//
// Only what is shown is kept here. When a weapon fires, at what, and what it hits is decided by the simulation, which does
// not read any of it. The direction of a turret can differ a little from the engine's: the spot aimed at is looked up once
// per frame for all turrets with the same target.
//
// 0 = off (the engine's code runs untouched), 1 = on, 2 = on, but the engine still does everything and the table is compared.
namespace perf::turrets {
constexpr int kLeastDefault = 16;
void Install(uintptr_t base);
bool UsesPass();  // settings thread only, including a pending drain
void Apply(int mode, int least, bool ahead);   // least: turrets a section must have to get a table; ahead: perf_turret_ahead.hpp, while the scene thread draws
void Drain();
void Forget();   // the map goes: what is known of the engine's objects by their address only
std::string Stats(double ms_per_cycle);

// ---- for the mesh pass (perf_instances.cpp), on the game's thread
struct Group {
    void* section = nullptr;
    int kind = 0, count = 0;       // how many turrets the object stands for
};
bool Any();                        // some turrets are in no list of the engine
Group Of(uintptr_t mesh);          // count 0: an ordinary object
void Look(const Group& g);         // before Worlds(): where the ship is now
// The matrices of the turrets [from, from + n) of a group, one every `stride` bytes. Called by several threads, for
// different turrets; `rest` is what follows each matrix, stride - 64 bytes; everything 16 byte aligned.
void Worlds(const Group& g, int from, int n, char* to, int stride, const void* rest);
void Names(const Group& g, int from, int n, uint64_t* to);   // which turret each of them is, the same as long as it lives
}  // namespace perf::turrets
