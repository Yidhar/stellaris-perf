#pragma once
namespace perf::device_trace {
// Game thread. Observe the real primary device only, never the shared
// driver table, the composition device, or the swap chain.
bool Start(void* device) noexcept;
// Only direct calls from the game or this DLL, on the recording thread.
// No lock on callbacks made inside the driver, loader, Sync or Present.
bool EnterCreate(const void* caller) noexcept;
void LeaveCreate() noexcept;
void Stop() noexcept;
} // namespace perf::device_trace
