#pragma once
#include "perf_exhaust_math.hpp"

#include <cstdint>
#include <string>
#include <vector>

// craft_exhaust: the flames of the strike crafts, drawn by the plugin from the craft's place and the time alone.
//   The engine keeps five to seven particle emitters per craft, simulates every particle of them each frame and copies all
//   of them into the vertex buffers. Here the engine makes none: when a craft's entity starts a flame, its kind, node and
//   start time are noted instead. For each kind of flame the engine's own simulation is run once, off the picture, and what
//   512 particles did from birth to death is kept in a buffer. The vertex shader looks up, from the emission rate and the
//   age of the flame, which particles are alive now, and where in their lives they are: no state per particle, nothing to
//   simulate, 64 bytes per craft and frame. One real emitter per kind stays, frozen and of size zero: in the moment the
//   engine draws it everything that belongs to the flame (texture, blending, pixel shader, place among the other effects)
//   is bound, and the flames of all crafts are drawn there.
//   Which particle appears when differs from the engine's; their number, size, colour and movement are its own.
//
// 0 = off (the engine's emitters), 1 = on. Needs craft_display 1 or 2 and particle_batch, and says so in the log.
// Kinds of flame it cannot do (not moving with the craft, ending by themselves, not added to the picture ...) stay the engine's.
namespace perf::exhaust {
using Address = uintptr_t;

struct Flames {          // of one craft
    uint16_t set = 0;    // which flames, 0 = none
    uint32_t seed = 0;
    double born = 0;
    Address mesh = 0, state = 0;
};

void ShaderText(void* shader, const char* text);   // from perf_instances, which sees them all; any thread
void Install(uintptr_t base);
void Apply(int mode, bool possible);     // possible: what it needs is on
void Service();                         // settings worker: resume a stalled compiler queue
void Shutdown();                         // after the hooks are gone
bool Asked();                            // the option is on and can work
void Anew();                             // the shaders were made again: what was refused for want of one is asked anew
// all of these: the game's main thread
bool Want();
bool On();
void Switch(bool on, float rate);        // every known craft's flames change hands
void Sweep();                            // no frame is being drawn: what the last ones still pointed to goes
void Advance(double dt);
Flames* Seen(Address entity);            // a craft's entity; stays valid until Lost(), Only() or Clear()
void Lost(Address entity);
size_t Only(std::vector<Address>& alive);  // everything else is gone
void Clear();                            // the entities are gone
size_t Count();                 // crafts known
void Stale(size_t n);           // for the statistics: records that should have gone earlier
int Generation();                        // changes with it: nothing Seen() gave is valid any more
void Release();                          // the map goes
// the picture: per[set] crafts are coming; first[set] says where in the result to put them. Null = draw none
Record* Open(int view, int frame, const std::vector<int>& per, std::vector<int>& first, std::vector<std::pair<int, Address>>& proxies);
// the same for the scene thread to fill: per[set] at most
bool Promise(int view, int frame, const std::vector<int>& per, std::vector<std::pair<int, Address>>& proxies);
double Clock();
int Sets();
Record Of(const Flames& f, const Matrix& world);
void Layer(int view, Address kind, Address renderer, unsigned layer);   // before the engine draws it: everything is bound
void EndPass(int view);
std::string Stats(double ms_per_cycle);
}  // namespace perf::exhaust
