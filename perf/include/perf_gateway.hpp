#pragma once

#include <cstdint>
#include <string>

namespace perf::gateway {
void Install(uintptr_t base);
void Apply(int mode, int profile, int sources, int prune);
int SetStage(int stage);
void PrepareStar(int mode);
void ApplyStar(int mode);
std::string StarStats();
void PrepareMilitary(int value);
void ApplyMilitary(int value);
std::string MilitaryStats();
void PrepareFleet(int paths,int access);
void ApplyFleet(int level,int endpoints);
void ApplyProof(int level);
std::string FleetStats();
void Drain();
void Publish();
void Shutdown();
std::string Stats();
}
