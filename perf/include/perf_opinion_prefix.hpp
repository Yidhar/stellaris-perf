#pragma once
#include <cstdint>
namespace perf::opinion78 {
void Install(uintptr_t);
void Apply(int);
void Begin();
void Finish();
using Opinion = int (*)(const void*, const void*, void*);
struct Window;
inline thread_local Window* window = nullptr;
int directed(Window*, uintptr_t, Opinion, const void*, const void*, void*);
}
