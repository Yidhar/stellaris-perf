#pragma once
#include <cstdint>
#include <string>

namespace perf::micro {
void Install(uintptr_t base);
void Apply(int carrier, int participants, bool body_enabled);
void SetTargetWake(bool enable);
void Begin();
void BeforeShips();
void ShipRead(const void* ship, const void* participants);
void End();
std::string Stats(double ms_per_cycle);
} // namespace perf::micro
