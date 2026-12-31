#pragma once
#include <atomic>
#ifdef PERF_TEST_FAULTS
#include <windows.h>
#endif

// Failures on demand, for testing the ways back to the engine. Only a build made with -DPERF_TEST_FAULTS=ON knows them (its
// ini key test_faults, a sum of the numbers below); in a release the test is constant and the key is not read.
namespace perf::fault {
enum Kind {
    kShader = 1,       // a shader cannot be compiled
    kBuffer = 2,       // the driver gives no buffer
    kMap = 4,          // a buffer cannot be mapped
    kOffsets = 8,      // no constant buffer offsets (Direct3D 11.1)
    kLayout = 16,      // a layout is not recognized
    kChunk = 32,       // a piece of parallel work raises an exception
    kText = 64,        // a particle shader's text is not understood
    kPresent = 128,    // the display fails while the scene thread draws
    kPlay = 256,       // the scene thread meets an exception
    kForeign = 512,    // another thread calls the engine's context
    kAhead = 1024,     // an address collected for reading ahead is bad
    kMatch = 2048,     // an exception while a new frame is matched with the one before
    kShort = 4096,     // the system has no memory left
    kLatency = 16384,    // 100 ms; OR kHalf or kLong for 500 or 3000 ms
    kHalf = 32768,
    kLong = 65536,
    kTransientPresent = 131072, // no successful presentation for 500 ms
    kPressure = 262144,  // insufficient budget for 5 seconds
    kPersist = 524288,   // keep the selected display failure until explicitly cleared
    kHidden = 1048576,   // 90 seconds without a visible window
    kOccluded = 2097152, // 90 seconds of DXGI_STATUS_OCCLUDED
    kMockFocus = 4194304,// test-only background/foreground transition
    kFront = 8388608,
    kOldCapture = 16777216, // reproduce the unguarded context handoff (tests only)
    kAltKey = 8192,    // Alt+F24 counts as Alt+Enter, which would really switch the display
};
#ifdef PERF_TEST_FAULTS
inline std::atomic<int> bits{0};
inline std::atomic<ULONGLONG> started{};
inline void Set(int value) {
    if (bits.load() == value) return;
    bits.store(0);
    started.store(GetTickCount64());
    bits.store(value);
}
inline bool On(int kind) {
    int f = bits.load(std::memory_order_relaxed);
    if (!(f & kind)) return false;
    if (kind == kHidden || kind == kOccluded) return GetTickCount64() - started.load() < 90000;
    if ((f & kPersist) || (kind != kLatency && kind != kPressure && kind != kTransientPresent)) return true;
    ULONGLONG ms = kind == kPressure ? 5000 : kind == kTransientPresent ? 500 :
                   (f & kLong) ? 3000 : (f & kHalf) ? 500 : 100;
    return GetTickCount64() - started.load() < ms;
}
#else
constexpr bool On(int) { return false; }
#endif
}  // namespace perf::fault
