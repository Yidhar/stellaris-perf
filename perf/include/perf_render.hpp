#pragma once

#include <cstdint>
#include <string>

namespace perf::render {

// Two separate display controls. IsRenderNeeded is shared by the ordinary draw and frame smoothing.
// RenderFrame is only the latter (inside ticks and optionally between ticks).
bool Install(uintptr_t base);
// 0 leaves the timer alone, -1 follows refreshRate, positive values set the timer's Hz.
void SetRate(int rate);
// The game's thread, while the scene thread shows the pictures and the game is paused: true if this pass of the main loop will
// hand over no picture, so what only a picture needs can wait. Who leaves something out adds the time to the next turn.
bool Spare();
void Forget();   // the scene thread has ended, or another game has begun
bool SpareEntities();   // the same for the entities and particles: not before they have followed the ships
void ShipsMoved();      // ships or crafts were brought up to date
constexpr double kLongestStep = 0.1;   // seconds; the engine cuts every pass of its own down to this
template <class T> T Together(T now, T& held) {   // what was held back comes on top, but not beyond the same limit
    const T sum = now + held, most = now > (T)kLongestStep ? now : (T)kLongestStep;
    held = 0;
    return sum < most ? sum : most;
}
bool RateInstalled();
// Optional extra cap on inserted frames; 0 = no cap.
void SetFps(int fps);
// The tick detour reports where a tick starts and ends (main thread).
void TickBegin();
void TickEnd();
bool Installed();
uint64_t Dropped();
uint64_t Passed();
std::string NeedStats();

}  // namespace perf::render
