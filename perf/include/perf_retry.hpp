#pragma once
#include <cstdint>
#include <dxgi1_2.h>
#include "perf_fault.hpp"

namespace perf::retry {
// Independent, game-thread-owned timers. No graphics objects, sleeps, worker
// callbacks, or deadlines tied to the simulated clock.
constexpr uint64_t kTimeoutMs = 250;
constexpr bool DeviceLost(HRESULT hr) noexcept {
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG ||
           hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}
constexpr bool Permanent(HRESULT hr) noexcept {
    return DeviceLost(hr) || hr == DXGI_ERROR_UNSUPPORTED || hr == E_NOINTERFACE ||
           hr == E_NOTIMPL || hr == E_INVALIDARG || hr == DXGI_ERROR_INVALID_CALL;
}

class Backoff {
    uint64_t due{}, since{};
    unsigned seconds{};
    bool recovering{}, stable{};
public:
    void Reset() noexcept { *this = {}; }
    void Interrupt() noexcept { stable = false; }
    bool Ready(uint64_t now) const noexcept { return !recovering || now >= due; }
    void Advance(uint64_t now) noexcept { if (now < due) due = now; }
    unsigned Delay() const noexcept { return seconds; }
    unsigned Fail(uint64_t now) noexcept {
        stable = false;
        recovering = true;
        seconds = !seconds ? 2 : seconds >= 30 ? 60 : seconds * 2;
        due = now + 1000ull * seconds;
        return seconds;
    }
    // A successful resource allocation alone does not establish recovery.
    // Only a minute of uninterrupted actual presentation restores the first delay.
    bool Success(uint64_t now) noexcept {
        if (!seconds) return false;
        const bool recovered = recovering;
        recovering = false;
        if (!stable) {
            stable = true;
            since = now;
        } else if (now - since >= 60000) {
            Reset();
        }
        return recovered;
    }
};

// Game thread only, once the old presenter has retired. Do not cache any
// HWND, COM reference or game pointer while the window is invisible.
inline bool Hidden(HWND window) noexcept {
    return fault::On(fault::kHidden) || !window || IsIconic(window) || !IsWindowVisible(window);
}

class WindowGate {
    uint64_t poll{}, earliest{};
    bool paused{}, probe{}, known{}, front{}, wasHidden{}, first{};
public:
    void Reset() noexcept { *this = {}; }
    void NewFailure() noexcept { known = false; }
    bool Paused() const noexcept { return paused; }
    void Later(uint64_t now) noexcept { poll = now + 100; }
    bool PollDue(uint64_t now) const noexcept { return now >= poll; }
    bool Pause(bool occluded) noexcept {
        probe |= occluded;
        wasHidden = true;
        const bool announce = !paused;
        paused = true;
        return announce;
    }
    // A restore edge buys one early attempt, not a reset of the fault
    // history. Position the next check independently of the retry delay.
    bool Observe(Backoff& retry, uint64_t now, bool hidden, bool foreground) noexcept {
        if (!retry.Ready(now)) {
            if (!hidden && (wasHidden || (known && !front && foreground)))
                retry.Advance(now);
            known = true;
            front = foreground;
        }
        wasHidden = hidden;
        bool allow = !hidden && retry.Ready(now) && now >= earliest;
        poll = allow ? 0 : now + 100;
        return allow;
    }
    HRESULT Check(Backoff& retry, uint64_t now, HWND window, IDXGISwapChain* chain) noexcept {
        if (!PollDue(now)) return S_FALSE;
        const bool hidden = Hidden(window);
        bool foreground = false;
        if (!retry.Ready(now)) {
            foreground = fault::On(fault::kMockFocus) ? fault::On(fault::kFront) :
                                                       GetForegroundWindow() == window;
        }
        if (hidden) {
            Observe(retry, now, true, foreground);
            return DXGI_STATUS_OCCLUDED;
        }
        if (probe) {
            // Test only after an explicit OCCLUDED. Never call Present
            // (the main-thread overlay hook), nor the scene recording proxy.
            IDXGISwapChain1* real = nullptr;
            HRESULT hr = chain->QueryInterface(IID_PPV_ARGS(&real));
            if (SUCCEEDED(hr)) {
                const DXGI_PRESENT_PARAMETERS empty{};
                hr = fault::On(fault::kOccluded) ? DXGI_STATUS_OCCLUDED :
                     real->Present1(0, DXGI_PRESENT_TEST, &empty);
                real->Release();
            }
            if (hr != S_OK) {
                if (hr == DXGI_STATUS_OCCLUDED) {
                    Observe(retry, now, true, foreground);
                    return hr;
                }
                // A failed probe is not itself proof of continued occlusion.
                // Do not repeatedly probe a failing chain during backoff.
                probe = false;
                if (Permanent(hr)) return hr;
                if (Observe(retry, now, false, foreground) && FAILED(hr)) return hr;
                poll = now + 100;
                return S_FALSE;
            }
            probe = false;
        }
        return Observe(retry, now, false, foreground) ? S_OK : S_FALSE;
    }
    void Starting(uint64_t now) noexcept {
        earliest = now + 1000; // also bound repeated unproductive starts
        first = true;
    }
    bool First() const noexcept { return first; }
    bool Presented(uint64_t now) noexcept {
        if (first) earliest = now + 1000;
        first = false;
        const bool announce = paused;
        paused = probe = wasHidden = known = false;
        return announce;
    }
};

}  // namespace perf::retry
