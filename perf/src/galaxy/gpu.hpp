#pragma once
#include "shared.hpp"

#include <memory>

namespace perf::galaxy {

enum class Pass {
    Sky,
    Region,
    Nebula,
    Dust,
    Way,
    Storm,
    Text,
    Pin,
    Restore,
    LowRestore,
    Other
};
enum class DrawKind {
    Plain,
    Indexed,
    Instanced
};

struct Draw {
    DrawKind kind;
    UINT count, start, instances;
};

// Producer-side device resources. The caller owns all slot state transitions
// and invokes these methods only from the game's rendering thread.
struct WorldIssue;
struct Gpu {
    static std::unique_ptr<Gpu> Create(Shared&, IDXGISwapChain* chain);
    virtual ~Gpu() = default;

    virtual ID3D11Device* DeviceForTrace() const noexcept = 0; // borrowed, no context
    virtual bool Matches(void* context) const = 0;
    virtual bool WithinBudget() = 0;
    virtual bool SpareBudget() const = 0;
    virtual bool Begin(int slot) = 0;
    virtual bool World(int slot, Pass pass, const Draw& draw, IDXGISwapChain* chain, WorldIssue& issue) = 0;
    virtual bool OnBackBuffer() = 0;
    virtual bool Prefix(int slot) = 0;
    virtual bool Flush(int slot, UINT first, UINT n) = 0;
    virtual bool Ui(const Draw& draw, int index, int u, int v, bool wide = false) = 0;
    virtual bool Seal(int slot, UINT groups) = 0;
    virtual void Reset() = 0;

    // Never wait. -1 pending, 0 usable, 0x10000 a sprite touched the edge,
    // 0x40000 a larger atlas is needed, 0x800 device/resource failure.
    virtual int Poll(int slot, int& extend) = 0;
};
} // namespace perf::galaxy
