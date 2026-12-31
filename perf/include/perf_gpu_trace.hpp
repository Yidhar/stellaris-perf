#pragma once
#include <cstdint>
#include <cstdio>

struct ID3D11Device;

namespace perf::gpu_trace {

// The regular logger owns this append stream for the life of the DLL. Publish
// its handle after the first flush, not from the device-loss path.
void SetLog(std::FILE* log) noexcept;

// No formatting, allocations or I/O. Use literals for the step names.
inline constexpr unsigned Capacity = 512;
void Step(const char* label, long hr = 0, uint64_t detail = 0) noexcept;

// Presentation owner only, at pool and scene transitions. Local segment,
// bytes. Reuse a successful budget check when one is already required.
void Budget(const char* label, uint64_t used, uint64_t budget) noexcept;
void Memory(const char* label, ID3D11Device* device) noexcept;

// One writer per lane. The existing capture event (0) and composition fence (3) precede presentation.
// Preserve the last GPU completions even if CPU steps have wrapped the ring.
void Progress(unsigned lane, uint64_t submitted, uint64_t completed) noexcept;

// Scene and Capture may overlap on the same game device. Each role has one
// owner; pass nullptr at teardown. Never call from DllMain.
enum class Role { Scene, Capture, Display };
void SetDevice(Role role, ID3D11Device* device) noexcept;

// Only after actual loss. The optional device is borrowed from the reporting
// thread, e.g. a native Present failure before the producer has started.
void Lost(Role role, const char* where, long hr, ID3D11Device* local = nullptr) noexcept;

} // namespace perf::gpu_trace
