#pragma once
#include <cstdint>
#include <string>
namespace perf::autodesign {
void Install(uintptr_t);
void SetMarket(int mode);
bool MarketAllowed();
void Apply(int optimize,int profile,int batch,int available);
void SyncAvailableAtTick();
void SetDefaults(int mode);
void SyncDefaultsAtTick();
bool NeedsAiContext();
void Publish(double ms_per_cycle);
std::string Stats(double ms_per_cycle = 0);
// One non-recycled token per outer Create or standalone Populate. Ordinary
// Populate inside Create shares that token; recursive fits invalidate it.
bool InCreate();
bool Fitting();
uint64_t FitGeneration();
}
