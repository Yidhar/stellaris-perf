#pragma once
#include <atomic>
#include <cstdint>
namespace perf::galaxy {
// Only the configuration worker can arm/disarm hooks. The engine thread owns
// capture, and the consumer sees just immutable frame values and GPU handles.
void Configure(uintptr_t base, bool requested, int hz, bool profile);
// Native presentation thread only. Covers recorder setup and final playback too.
bool BeforeScene() noexcept;
void AfterScene() noexcept;
void TrackIcons(uintptr_t base, bool on);
void Service();
void Drain();
// Least source frames per second while there is input or the camera moves.
inline constexpr int kMovingHz = 30;
extern std::atomic<bool> polling;
int PollAndGetRate(int native) noexcept;
inline int EffectiveRate(int native) noexcept {
    return polling.load(std::memory_order_relaxed) ? PollAndGetRate(native) : native;
}
} // namespace perf::galaxy
