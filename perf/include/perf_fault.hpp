#pragma once
#include <atomic>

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
};
#ifdef PERF_TEST_FAULTS
inline std::atomic<int> bits{0};
inline bool On(int kind) { return bits.load(std::memory_order_relaxed) & kind; }
#else
constexpr bool On(int) { return false; }
#endif
}  // namespace perf::fault
