#include "perf_render.hpp"
#include "perf_galaxy.hpp"
#include "perf_scene.hpp"
#include "perf_view.hpp"
#include "perf_frame_walks.hpp"
#include "perf_frame_wait.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "perf_ui.hpp"
#include "perf_phase.hpp"
#include "perf_count.hpp"
#include "MinHook.h"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace perf::render {
namespace {

using RenderFn = void (*)(void*, void*, void*, void*);
RenderFn g_orig = nullptr;
uint8_t* g_target = nullptr;
uintptr_t g_base = 0;
std::atomic<int> g_fps{ 0 };
std::atomic<int> g_in_tick{ 0 };
std::atomic<uint64_t> g_dropped{ 0 }, g_passed{ 0 };
uint64_t g_last = 0;      // TSC of the last frame let through inside a tick (main thread only)
double g_tsc_per_sec = 0;  // measured when the hook is installed

// Both normal drawing and frame smoothing ask the same question. Leave the engine's clock,
// last-Present bookkeeping, and any unconditional draws alone. Only shift the by-value margin.
using NeededFn = bool (*)(const void*, double);
NeededFn g_needed = nullptr;
bool g_rate_installed = false;
std::atomic<int> g_rate{ 0 };

struct RenderNeedCountTag {};
using RenderNeedCounts = perf::ThreadCounts<RenderNeedCountTag, 4>;

template<class T>
T Read(const void* from, ptrdiff_t offset = 0) {
    T value;
    memcpy(&value, static_cast<const uint8_t*>(from) + offset, sizeof value);
    return value;
}

constexpr int kFloor = static_cast<int>(sdk::rt::CInGameIdler_render_rate_floor);
constexpr ptrdiff_t kHz = sdk::ent::CGraphicsSettings::refreshRate;
constexpr ptrdiff_t kCap = sdk::ent::CGraphicsSettings::refreshCap;

// The engine divides in single precision, then promotes to double to subtract the caller's margin.
// Original threshold = period(native) - margin. Substituting this argument gives period(target) - margin.
constexpr double Period(int hz) { return static_cast<double>(1.0f / static_cast<float>(hz)); }

double AdjustMargin(const void* idler, double margin, int rate) {
    const auto* graphics = Read<const void*>(idler, sdk::rt::CGameIdler_graphics);
    const auto* settings = Read<const void*>(graphics, sdk::rt::CGraphics_settings);
    const int hz = Read<int>(settings, kHz);
    const int target = rate == -1 ? hz : rate;
    if (target <= 0) return margin;
    const int cap = Read<int>(settings, kCap);
    const int lower = hz < cap ? hz : cap;
    const int native = lower < kFloor ? kFloor : lower;
    return native == target ? margin : margin + (Period(native) - Period(target));
}

// While the inside of a system is drawn on its own thread (perf_scene.hpp) one pass of the main loop asks the refresh timer
// once, before anything of the picture is brought up to date (Spare), and keeps to that answer.
uintptr_t g_outer_return = 0;          // of the check that lets a picture through
bool g_inside_frame = false;           // the game's thread
int g_due = -1;                        // -1: not asked yet in this pass
const void* g_due_idler = nullptr;     // good only while g_due_game is the current game: with the next one it is gone
const void* g_due_game = nullptr;
double g_due_margin = 0;
uint64_t g_due_at = 0;
const void* Game() { return Read<const void*>((const void*)g_base, sdk::glob::g_CurrentInGameIdler); }   // null while there is none
bool Ask(const void* idler, double margin) {
    const int rate = scene::EffectiveRate(galaxy::EffectiveRate(g_rate.load(std::memory_order_relaxed)));
    return g_needed(idler, rate ? AdjustMargin(idler, margin, rate) : margin);
}
bool NeededDetour(const void* idler, double margin) {
    const bool diagnose = frame_wait::enabled.load(std::memory_order_relaxed);
    const uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
    if (diagnose) frame_wait::Poll((const void*)ret), RenderNeedCounts::Add(0);
    if (scene::Recording() && ret == g_outer_return) {
        // RenderDetour let this frame through and everything in it is up to date by now: asked again a little more or less
        // than the same time later, the timer could throw all of that away.
        if (g_inside_frame) return true;
        const void* game = Game();
        const int due = game == g_due_game ? g_due : -1;
        g_due_idler = idler, g_due_game = game, g_due_margin = margin;
        g_due = -1;
        if (due >= 0 && !scene::Leaving()) return due != 0;
    }
    const bool answer = Ask(idler, margin);
    if (diagnose) {
        RenderNeedCounts::Add(1, answer ? 1 : 0);
        const uintptr_t rva = ret - g_base;
        if (rva == sdk::site::CInGameIdler_RenderInternal_CheckRefresh + 5) RenderNeedCounts::Add(2);
        else if (rva == sdk::site::CGameState_IsRenderFrameNeeded_CheckRefresh + 5) RenderNeedCounts::Add(3);
    }
    return answer;
}

bool CallsPredicate(const uint8_t* site, const uint8_t* target) {
    return site[0] == 0xE8 && site + 5 + Read<int32_t>(site + 1) == target &&
           site[5] == 0x84 && site[6] == 0xC0;  // test al, al
}

// Reject a changed entry or calculation even if the executable has a supported timestamp.
// Walk the instruction stream, checking displacements against the SDK, not a build-specific RVA.
bool MatchesPredicate(const uint8_t* p) {
    auto match = [&](std::initializer_list<uint8_t> bytes) {
        if (memcmp(p, bytes.begin(), bytes.size()) != 0) return false;
        p += bytes.size();
        return true;
    };
    auto field = [&](ptrdiff_t expected) {
        const int32_t d = Read<int32_t>(p);
        p += sizeof d;
        return d == expected;
    };
    if (!match({0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b, 0xd9, 0x0f, 0x29, 0x74, 0x24, 0x20,
                0x48, 0x8b, 0x0d})) return false;
    p += sizeof(int32_t);  // clock object, RIP-relative
    if (!match({0x0f, 0x28, 0xf1, 0x48, 0x8b, 0x01, 0xff, 0x50})) return false;
    ++p;  // clock's virtual slot; only the original calls it
    if (!match({0x4c, 0x8b, 0x8b}) || !field(sdk::rt::CGameIdler_graphics) ||
        !match({0x41, 0xb8}) || !field(kFloor) || !match({0xf3, 0x0f, 0x10, 0x0d})) return false;
    const int32_t disp = Read<int32_t>(p);
    p += sizeof disp;
    if (Read<float>(p, disp) != 1.0f || !match({0x0f, 0x28, 0xd8, 0x49, 0x8b, 0x41}) ||
        Read<int8_t>(p++) != sdk::rt::CGraphics_settings) return false;
    return match({0xf2, 0x41, 0x0f, 0x5c, 0x99}) && field(sdk::rt::CGraphics_last_present) &&
           match({0x8b, 0x90}) && field(kHz) && match({0x8b, 0x88}) && field(kCap) &&
           match({0x41, 0x8b, 0xc0, 0x3b, 0xc8, 0x0f, 0x4f, 0xc1, 0x41, 0x3b, 0xd0, 0x44, 0x0f, 0x4f, 0xc2,
                  0x41, 0x3b, 0xc0, 0x44, 0x0f, 0x4c, 0xc0, 0x66, 0x41, 0x0f, 0x6e, 0xc0, 0x0f, 0x5b, 0xc0,
                  0xf3, 0x0f, 0x5e, 0xc8, 0x0f, 0x5a, 0xd1, 0xf2, 0x0f, 0x5c, 0xd6, 0x0f, 0x28, 0x74, 0x24, 0x20,
                  0x66, 0x0f, 0x2f, 0xd3, 0x0f, 0x96, 0xc0});
}

bool InstallRate(uintptr_t base) {
    auto* target = reinterpret_cast<uint8_t*>(base + sdk::fn::CInGameIdler_IsRenderNeeded);
    const auto* outer = reinterpret_cast<const uint8_t*>(base + sdk::site::CInGameIdler_RenderInternal_CheckRefresh);
    const auto* nested = reinterpret_cast<const uint8_t*>(base + sdk::site::CGameState_IsRenderFrameNeeded_CheckRefresh);
    g_outer_return = base + sdk::site::CInGameIdler_RenderInternal_CheckRefresh + 5;
    bool matches = false;
    __try {
        matches = CallsPredicate(outer, target) && CallsPredicate(nested, target) && MatchesPredicate(target);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        matches = false;  // e.g. an unreadable RIP-relative constant
    }
    if (!matches) {
        Log("render_rate unavailable: refresh calls or IsRenderNeeded bytes do not match the SDK");
        return false;
    }
    if (MH_CreateHook(target, (LPVOID)&NeededDetour, (LPVOID*)&g_needed) != MH_OK || perf::EnableHook(target) != MH_OK) {
        Log("render_rate unavailable: could not hook IsRenderNeeded");
        return false;
    }
    Log("render_rate: verified IsRenderNeeded RVA 0x%llX (outer call 0x%llX, nested call 0x%llX)",
        (unsigned long long)sdk::fn::CInGameIdler_IsRenderNeeded,
        (unsigned long long)sdk::site::CInGameIdler_RenderInternal_CheckRefresh,
        (unsigned long long)sdk::site::CGameState_IsRenderFrameNeeded_CheckRefresh);
    return true;
}

void RenderDetour(void* a, void* b, void* c, void* d) {
    int fps = g_fps.load(std::memory_order_relaxed);
    bool between = ui::CapAll();
    // The galaxy map's own display fills in between source frames. While nobody touches the map, the frames the engine
    // draws without asking its refresh timer are dropped too: they are what costs the simulation's thread its time.
    if (const int source = galaxy::EffectiveRate(0); source > 0 && source < galaxy::kMovingHz && (fps <= 0 || source < fps)) {
        fps = source;
        between = ui::Running();
    }
    if (scene::Recording()) {   // the scene thread shows the pictures between: none beyond what it asks for, whoever wants one
        const int source = scene::EffectiveRate(0);
        if (source > 0) {
            if (fps <= 0 || source < fps) fps = source;
            between = true;
        }
    }
    if (fps > 0 && (g_in_tick.load(std::memory_order_relaxed) > 0 || between)) {
        // the engine's own timer stays "due" while frames are dropped, so this is asked at every check: rdtsc, not QPC
        const uint64_t now = __rdtsc();
        if ((double)(now - g_last) < g_tsc_per_sec / fps) {
            g_dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        g_last = now;
    }
    g_passed.fetch_add(1, std::memory_order_relaxed);
    const bool ph = phase::Enter(phase::kRenderTick);  // becomes render_between when no tick is running
    const uint64_t sample = frame_wait::enabled.load(std::memory_order_relaxed) ? frame_wait::OpenFrame(_ReturnAddress()) : 0;
    const auto start = walks::Begin();
    g_inside_frame = true;
    g_orig(a, b, c, d);
    g_inside_frame = false;
    if (start) walks::End(start);
    if (sample) frame_wait::CloseFrame(sample);
    phase::Exit(ph);
}

}  // namespace

bool Install(uintptr_t base) {
    g_base = base;
    g_rate_installed = InstallRate(base);  // independent of the optional extra cap
    auto* target = reinterpret_cast<uint8_t*>(base + sdk::fn::CGameState_RenderFrame);
    constexpr uint8_t entry[] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x18};
    if (memcmp(target, entry, sizeof entry) != 0) {
        Log("render: RenderFrame entry mismatch; the extra cap stays off");
        return false;
    }
    {   // TSC rate against QPC (the TSC is invariant on every CPU this game runs on)
        LARGE_INTEGER f, q0, q1;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&q0);
        const uint64_t t0 = __rdtsc();
        Sleep(50);
        QueryPerformanceCounter(&q1);
        const uint64_t t1 = __rdtsc();
        g_tsc_per_sec = (double)(t1 - t0) * (double)f.QuadPart / (double)(q1.QuadPart - q0.QuadPart);
    }
    g_target = target;
    if (MH_CreateHook(g_target, (LPVOID)&RenderDetour, (LPVOID*)&g_orig) != MH_OK || perf::EnableHook(g_target) != MH_OK) {
        Log("render: could not hook RenderFrame; the cap stays off");
        g_target = nullptr;
        return false;
    }
    Log("render: RenderFrame at RVA 0x%llX", (unsigned long long)sdk::fn::CGameState_RenderFrame);
    return true;
}

// Only while the game is paused. Running, every pass may see a turret's shot (its count is compared with the last one seen), be a
// trail's next point, or play the animation that the next shot replaces: left out, some of those would be gone.
bool Spare() {
    if (!scene::Recording() || !scene::PauseIdle() || !view::Waits() || g_inside_frame) return false;
    // In particular, do not skip the OnAppUpdate which returns the context.
    // A cached negative refresh decision belongs to the old camera.
    if (scene::Leaving()) {
        Forget();
        return false;
    }
    const void* idler = Game();
    if (idler != g_due_game) Forget();   // a save was loaded
    if (!idler || !g_due_idler || !(Read<uint32_t>(idler, sdk::rt::CInGameIdler_paused) & 0xFF)) return false;
    const uint64_t now = __rdtsc();
    if (g_due < 0 || (double)(now - g_due_at) > g_tsc_per_sec * .1) g_due = Ask(g_due_idler, g_due_margin), g_due_at = now;
    return !g_due;
}
void Forget() { g_due_idler = g_due_game = nullptr, g_due = -1; }
bool g_ships_moved = false;   // the game's thread
void ShipsMoved() { g_ships_moved = true; }
bool SpareEntities() {
    if (!g_ships_moved && Spare()) return true;
    g_ships_moved = false;
    return false;
}
bool RateInstalled() { return g_rate_installed; }
void SetRate(int rate) { g_rate.store(g_rate_installed && rate >= -1 ? rate : 0, std::memory_order_relaxed); }
void SetFps(int fps) { g_fps.store(fps < 0 ? 0 : fps); }
void TickBegin() { g_in_tick.fetch_add(1); }
void TickEnd() { g_in_tick.fetch_sub(1); }
bool Installed() { return g_target != nullptr; }
uint64_t Dropped() { return g_dropped.load(); }
uint64_t Passed() { return g_passed.load(); }
std::string NeedStats() {
    if (!frame_wait::enabled.load(std::memory_order_relaxed)) return {};
    char b[192];
    snprintf(b, sizeof b, " | IsRenderNeeded asks=%llu due=%llu outer=%llu nested=%llu",
             (unsigned long long)RenderNeedCounts::Sum(0), (unsigned long long)RenderNeedCounts::Sum(1),
             (unsigned long long)RenderNeedCounts::Sum(2), (unsigned long long)RenderNeedCounts::Sum(3));
    return b;
}

}  // namespace perf::render
