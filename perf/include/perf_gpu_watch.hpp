#pragma once

#ifdef PERF_TEST_FAULTS
struct ID3D11DeviceContext1;
namespace perf::gpu_watch {
// On the recording thread; bracket startup through join, including the startup failure path.
void Start(ID3D11DeviceContext1* immediate, const int* syncDepth) noexcept;
void Stop() noexcept;

// Only around the existing Present(TEST). It can re-enter the renderer.
struct PresentScope {
    PresentScope() noexcept;
    ~PresentScope() noexcept;
    PresentScope(const PresentScope&) = delete;
    PresentScope& operator=(const PresentScope&) = delete;
};
} // namespace perf::gpu_watch
#endif
