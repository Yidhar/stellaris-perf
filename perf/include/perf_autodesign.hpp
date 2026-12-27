#pragma once
#include <cstdint>
#include <string>
namespace perf::autodesign {
void Install(uintptr_t);
void Apply(int optimize,int profile);
void Publish(double ms_per_cycle);
std::string Stats();
// Nonzero only for an unambiguous Create or standalone Populate on this thread.
uint64_t FitGeneration();
}
