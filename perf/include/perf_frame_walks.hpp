#pragma once
#include <cstdint>
#include <string>

// The callbacks do not replace any decision. The only use of a previous
// address is PREFETCHT0. In particular it is never followed as a pointer.
namespace perf::walks {
void Install(uintptr_t base);
void Apply(int mode);
uint64_t Begin();
void End(uint64_t start);
std::string Stats(double ms_per_cycle);
}  // namespace perf::walks
