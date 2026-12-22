#pragma once

#include <cstdint>
#include <string>

namespace perf::gateway {
void Install(uintptr_t base);
void Apply(int mode, int profile, int sources, int prune);
int SetStage(int stage);
void Drain();
void Publish();
void Shutdown();
std::string Stats();
}
