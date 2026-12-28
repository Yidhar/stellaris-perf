#pragma once
#include <cstdint>

namespace perf::name_ids {
// Start-up setting, deliberately not a hot switch. All calls are on the
// settings worker; the game threads only run the checked write gates.
void Request(bool on);
void Install(uintptr_t image);
void Commit(bool applied);
void Service();
void Report();
}
