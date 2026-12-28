#pragma once
#include <cstdint>
#include <string>
namespace perf::galaxy::pins {
void Install(uintptr_t base);
void Configure(int mode);
std::string Stats();
void Release();
bool Accept(void* context);
void Credit(unsigned n);
}
