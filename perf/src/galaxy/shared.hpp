#pragma once
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <cstdio>
#include <vector>

namespace perf::galaxy {
using Microsoft::WRL::ComPtr;

// Set from the native back buffer before starting the consumer. Never changed
// until that consumer has exited and its resources have been released.
inline int W = 0, H = 0;
constexpr int CX = 320, CY = 144, OX = 128, OY = 48;
constexpr int AW = CX * 16, AH = CY * 64;
constexpr int Ntex = 7, Ring = 4;
constexpr uint32_t System = 1, Fleet = 2, Storm = 3;
inline double now() noexcept {
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return 1000.0 * t.QuadPart / f.QuadPart;
}
struct Root {
    uint32_t type, id;
    float x, y, z;
    int u, v, count, text, slot;
    bool wide = false;
};
struct Frame {
    uint64_t seq = 0, epoch = 0;
    double clockMs = 0, readyMs = 0;
    float vp[16]{};
    bool under = false;
    std::vector<Root> roots;
};
struct Instance {
    float x, y;
    float ax, ay, bx, by;
    float source, hasOther;
    float u, v, u2, v2;
};
struct Plan {
    float ha[12]{}, hb[12]{};
    float vp[16]{};
    float t = 1;
    bool useLatest = true;
    int reason = 0;
    float dx = 0, dy = 0, scale = 1;
    std::vector<Instance> items;
};
using Layers = std::array<ID3D11ShaderResourceView*, Ntex>;
struct Packet {
    Frame data;
    std::atomic<int> state{0}; // 0 idle, 1 being written, 2 ready, 3 consumer owns
    HANDLE handles[Ntex]{};
    uint64_t atlasGeneration = 0, serial = 0;
};
struct Shared {
    HWND window = nullptr;
    LUID luid{};
    Packet slots[Ring];
    std::atomic<bool> stop{}, ready{}, visible{}, fatal{}, valid{}, profile{}, exited{}, recreate{};
    std::atomic<int> rate{}, count{}, busy{}, shown{}, miss{}, failures{};
    std::atomic<uint64_t> epoch{1};
    std::atomic<double> period{};
    // First reporter owns the diagnostic text; either side can veto
    // recovery. The owner consumes it only after the worker has exited.
    std::atomic_flag reported = ATOMIC_FLAG_INIT;
    std::atomic<bool> permanent{};
    std::atomic<bool> invisible{}, occluded{};
    void pause(bool covered) noexcept {
        if (covered) occluded = true;
        invisible = true;
        recreate = true;
    }
    char reason[192]{};
    void fail(const char* what, bool retry) noexcept {
        if (!retry) permanent = true;
        if (!reported.test_and_set()) std::snprintf(reason, sizeof reason, "%s", what);
        fatal = true;
    }
    std::thread worker;
    void dispatch();
};
void ReportPresent(double beforeMs, double afterMs, int reason, uint64_t seq, int hz) noexcept;
void ReportFailure(const char* text) noexcept;
} // namespace perf::galaxy
