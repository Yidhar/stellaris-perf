#pragma once
#include <atomic>
#include <cstdint>

namespace perf::frame_wait {

// Diagnostic only. Main thread records at existing checks; the plugin worker drains the buffer.
inline std::atomic<bool> enabled{false};
void Install(uintptr_t base);
void Apply(bool on, double ms_per_cycle);
void Publish();
void Shutdown();
void Poll(const void* ret);
uint64_t OpenFrame(const void* ret);
void CloseFrame(uint64_t start);
void Day(uint64_t start, uint64_t end, uint32_t day, int ticks);
void Countries(uint64_t start, uint64_t end, int n, const uint64_t* begins, const uint64_t* costs, const uint32_t* tids);

}  // namespace perf::frame_wait
