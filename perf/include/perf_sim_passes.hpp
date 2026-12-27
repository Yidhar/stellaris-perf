#pragma once

#include <cstdint>
#include <string>

namespace perf::species_scratch_fill {
void Install(uintptr_t base);
void Apply(int mode);
void Shutdown();
std::string Stats(double ms_per_cycle);
} // namespace perf::species_scratch_fill

namespace perf::modifier_scan_simd {
void Install(uintptr_t base);
void Apply(int mode);
void Shutdown();
std::string Stats(double ms_per_cycle);
} // namespace perf::modifier_scan_simd

namespace perf::utility_slot_prefix {
void Install(uintptr_t base);
void Apply(int mode);
void Shutdown();
std::string Stats(double ms_per_cycle);
} // namespace perf::utility_slot_prefix

namespace perf::aura_fleet_chunk {
void Install(uintptr_t base);
void Apply(int mode);
void Shutdown();
std::string Stats(double ms_per_cycle);
} // namespace perf::aura_fleet_chunk
