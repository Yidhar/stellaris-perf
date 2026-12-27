#pragma once

#include <cstdint>
#include <string>

namespace perf::render {

// Two separate display controls. IsRenderNeeded is shared by the ordinary draw and frame smoothing.
// RenderFrame is only the latter (inside ticks and optionally between ticks).
bool Install(uintptr_t base);
// 0 leaves the timer alone, -1 follows refreshRate, positive values set the timer's Hz.
void SetRate(int rate);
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
