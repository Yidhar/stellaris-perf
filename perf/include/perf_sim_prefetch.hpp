#pragma once
#include <cstdint>
#include <string>

namespace perf {
struct Settings;
namespace sim_prefetch {
void Install(uintptr_t);
void Request(const Settings&);
void Idle();
void Begin();
void End();
std::string Stats();
} // namespace sim_prefetch
} // namespace perf
