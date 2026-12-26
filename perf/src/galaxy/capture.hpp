#pragma once
#include "shared.hpp"
#include "gpu.hpp"

namespace perf::galaxy {
using Address = uintptr_t;
struct Reading {
    double time, work, wait;
    uint64_t seq;
    int rate, reason, visible, groups, hud;
};
void ReportMain(const Reading& row) noexcept;
bool Requested() noexcept;
int RequestedRate() noexcept;
bool Profiling() noexcept;
uint64_t Revision() noexcept;
void CaptureStart(Address base) noexcept;
void SourcePresent(Address renderer) noexcept;
void SourceReturned(Address renderer, bool ok) noexcept;
void Camera(Address self, float dt) noexcept;
void Icons(Address manager) noexcept;
void CaptureDraw(Address self, Address caller, const Draw& draw) noexcept;
bool Drained() noexcept;
bool IsOwner() noexcept;
inline thread_local Address widget = 0;
inline thread_local bool isText = false;
inline thread_local Address instancedSite = 0;
} // namespace perf::galaxy
