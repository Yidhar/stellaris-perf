#pragma once
#include <atomic>
#include <cstdint>
#include <string>

// scene_thread: the inside of a star system is drawn by a thread of the plugin. While a system is in view the main thread's
//   Direct3D calls are written down instead of made (scene/recorder.hpp). The scene thread owns the device's context, plays
//   the last frame as often as the display shows a picture, each time with the camera and the objects a little further on
//   their way to where the main thread saw them last (scene/moves.hpp), and presents. What is shown is therefore one frame
//   of the main thread behind; the simulation, the order of its work and the saves are not touched.
//   Outside of systems, and with the option off, the engine's own pointers are in their places and none of this runs.
// scene_pause_idle: while the game is paused, a pass of the main loop that hands over no picture does not bring ships,
//   entities and particles up to date either; the time is made up for in the next (perf_render.hpp).
// scene_keyframe_hz: frames a second asked of the main thread while nobody touches the view; otherwise at least 30.
//
// Temporary pressure and presentation failures return the context and retry after a delay. Structural errors
// (foreign context access, playback exceptions, persistent readback) still require an explicit off/on cycle.
namespace perf::scene {
void InstallImGui(uintptr_t base);
void Configure(uintptr_t base, bool on, bool pause_idle, int hz, bool serialize);
// Mark the first bind of each rewritten program per context handoff.
void Rewritten(unsigned& last, bool exhaust, void* shader) noexcept;
void OnAppUpdate();                 // the game's thread, no picture being drawn
bool Drain();  // false: keep the DLL resident
void* Real(void* p);                // the engine's own context or swap chain behind ours; any other pointer as it is
extern std::atomic<bool> recording, pause_idle;
inline bool Recording() { return recording.load(std::memory_order_relaxed); }
inline bool PauseIdle() { return pause_idle.load(std::memory_order_relaxed); }
bool BeginColumns() noexcept;
void Column(uintptr_t sorted) noexcept;
void IconRoots(uintptr_t manager) noexcept;
uint16_t IconGroup(uintptr_t object) noexcept;
inline std::atomic<unsigned> iconRevision{};
inline thread_local uint16_t iconTag = 0;
bool Wanted();                      // the option is on, whatever is in view

// The game's thread, while a frame is recorded; `data` was got by Map just now.
enum Kind { kMatrices, kFlames, kStrips };
uint64_t* Keys(void* data, int n, int stride, Kind kind = kMatrices);   // it will hold n elements, a world matrix (or an exhaust::Record) first. Where to put which object each is (0 = nobody's), or null
void Strip(void* data, uint64_t key, int start, int n);                 // a trail in it: n vertices from `start` on
void Used(void* data, size_t bytes);                                    // only so much of it was written
bool PlayerCamera(void* camera);    // it looks as the player does
uint64_t Frame();                   // the number of the frame being recorded; 0 = none is
// During a handoff the old scene's timer must not delay the next view.
bool Leaving() noexcept;
int EffectiveRate(int native) noexcept;
std::string Stats();
}  // namespace perf::scene
