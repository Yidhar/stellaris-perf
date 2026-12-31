#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>

struct ID3D11Device;

namespace perf::gpu_trace {

// The regular logger owns this append stream for the life of the DLL. Publish
// its handle after the first flush, not from the device-loss path.
void SetLog(std::FILE* log) noexcept;

// No formatting, allocations or I/O. Use literals for the step names.
// Keep the high-frequency paths out of Life (transitions, rebuilds, releases).
enum class Track { Life, Device, Borrow, Submit, Play, Shader, Capture, Compile, Create, Count };
inline constexpr unsigned PerTrack = 64, Capacity = unsigned(Track::Count) * PerTrack;
void Step(Track track, const char* label, long hr = 0, uint64_t detail = 0) noexcept;
void Step(const char* label, long hr = 0, uint64_t detail = 0) noexcept;

// Presentation owner only, at pool and scene transitions. Local segment,
// bytes. Reuse a successful budget check when one is already required.
void Budget(const char* label, uint64_t used, uint64_t budget) noexcept;
void Memory(const char* label, ID3D11Device* device) noexcept;
void Sample(uint64_t used, uint64_t budget, uint64_t nowMs = 0) noexcept; // periodic Pressure checks

// One scene writer. The CPU position is not a GPU completion or a claim
// about which command caused removal. Indices into the tape are zero based.
struct Counts {
    uint64_t commands{}, draws{}, discards{}, discardBytes{}, cb1{};
    uint64_t errorAt{};
    long error{}; // first observed failure, if any
};
// Only host-side constant uploads. Findings are leads, not diagnoses:
// integer lanes and padding can have non-finite IEEE-754 bit patterns.
void CheckConstants(const void* data, uint32_t bytes, uint64_t serial) noexcept;
void Frame(uint64_t serial, const Counts& counts) noexcept;

// Only the scene recorder's owner writes. Publish immutable first-hit
// details before the count; the logger and a faulting thread never wait.
struct AppendCount {
    std::atomic<uint64_t> total{};
    uint64_t firstSerial{};
    uint32_t firstBytes{};
    void Hit(uint64_t serial, uint32_t bytes) noexcept;
};
extern AppendCount appendCross, appendSplit, appendEarly;

// Lifetime totals. Frames are calls to the DX11 backend; draws are
// draw commands inside a successful recorder scope, not repeated displays.
struct ImGuiCounts {
    std::atomic<uint64_t> frames{}, draws{}, swapped{}, startedInside{};
};
inline ImGuiCounts imgui;
void PlayBegin(uint64_t serial, uint64_t from) noexcept;
void PlayEnd(uint64_t serial, uint64_t at, long hr = 0) noexcept;
extern std::atomic<bool> frozen;
extern std::atomic<uint64_t> playCursor;
inline void Cursor(uint64_t at) noexcept {
    if (!frozen.load()) playCursor.store(at, std::memory_order_relaxed);
}

// One writer per lane. The existing capture event (0) and composition fence (3) precede presentation.
// Preserve the last GPU completions even if CPU steps have wrapped the ring.
void Progress(unsigned lane, uint64_t submitted, uint64_t completed) noexcept;

// Scene and Capture may overlap on the same game device. Each role has one
// owner; pass nullptr at teardown. Never call from DllMain.
enum class Role { Scene, Capture, Display };
void SetDevice(Role role, ID3D11Device* device) noexcept;

// One producer per swap chain (Scene and Display only). Begin publishes an
// in-flight call even if this Present1 never returns.
void PresentBegin(Role role, uint64_t serial = 0) noexcept;
void PresentEnd(Role role, long hr) noexcept;

// Only after actual loss. The optional device is borrowed from the reporting
// thread, e.g. a native Present failure before the producer has started.
void Lost(Role role, const char* where, long hr, ID3D11Device* local = nullptr) noexcept;

} // namespace perf::gpu_trace
