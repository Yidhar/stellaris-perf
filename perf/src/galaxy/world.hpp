#pragma once
#include "gpu.hpp"
#include <bitset>

namespace perf::galaxy {
// The low-resolution dust is an intermediate of the game's own GalaxyRestore
// pass, not part of the main HDR plane until that pass samples it.
inline bool HalfDust(const D3D11_TEXTURE2D_DESC& d, UINT w, UINT h) noexcept {
    return d.Width == w / 2 && d.Height == h / 2 && d.MipLevels == 1 && d.ArraySize == 1 &&
           d.Format == DXGI_FORMAT_R32G32B32A32_FLOAT && d.SampleDesc.Count == 1 &&
           d.SampleDesc.Quality == 0 && (d.BindFlags & D3D11_BIND_SHADER_RESOURCE);
}
inline bool LowSource(const D3D11_SHADER_RESOURCE_VIEW_DESC& v, bool same) noexcept {
    return same && v.Format == DXGI_FORMAT_R32G32B32A32_FLOAT &&
           v.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D && v.Texture2D.MostDetailedMip == 0 &&
           v.Texture2D.MipLevels == 1;
}
enum class Miss : unsigned {
    None, Slot, NoSky, NoChain, NoTransmission, Buffer, Size, Format, Layers, Samples,
    NoTarget, MultipleTargets, Texture, DuplicateSky, Budget, Transmission, Pack,
    DifferentTarget, Blend, DefaultDepth, WritesDepth, Stencil,
    LowSize, LowFormat, LowSampling, UnexpectedLow, MissingRestore, LowSource, LowView, LowGeometry, Count
};
struct WorldIssue {
    Pass pass{};
    Miss miss{};
    D3D11_TEXTURE2D_DESC desc{};
    HRESULT hr{};
    int detail{};
    unsigned key() const noexcept {
        return unsigned(pass) * unsigned(Miss::Count) + unsigned(miss);
    }
    const char* stage() const noexcept {
        static constexpr const char* names[] = {
            "Sky", "Region", "Nebula", "Dust", "Way", "Storm", "Text", "Pin", "Restore", "LowRestore", "Other"};
        static_assert(sizeof names / sizeof *names == unsigned(Pass::Other) + 1);
        return names[unsigned(pass)];
    }
    const char* cause() const noexcept {
        static constexpr const char* names[] = {
            "none", "slot/state", "missing sky", "no chain", "missing transmission", "GetBuffer", "size",
            "format", "array/mips", "samples or quality", "no target", "multiple targets", "texture type",
            "duplicate sky", "budget", "create transmission", "HDR pack", "changed HDR target", "blend",
            "default depth state", "depth write", "stencil", "low size", "low format", "low descriptor",
            "unexpected intermediate", "missing low restore", "low source mismatch", "low SRV", "low primitive"};
        static_assert(sizeof names / sizeof *names == unsigned(Miss::Count));
        return names[unsigned(miss)];
    }
};
struct WorldKey {
    uintptr_t game{}, idler{}, chain{};
    UINT width{}, height{}, format{}, count{}, quality{};
    int graphics{};
    bool operator==(const WorldKey& b) const noexcept {
        return game == b.game && idler == b.idler && chain == b.chain && width == b.width &&
               height == b.height && format == b.format && count == b.count &&
               quality == b.quality && graphics == b.graphics;
    }
};
struct WorldHistory {
    std::bitset<(unsigned(Pass::Other) + 1) * unsigned(Miss::Count)> seen;
    bool first(WorldIssue w) noexcept {
        const unsigned i = w.key();
        const bool repeat = seen[i];
        seen[i] = true;
        return !repeat;
    }
    // Keep the same retry window across recreation, not across games, modes
    // or devices. These are identity tokens only; no borrowed pointers.
    WorldKey failed{};
    bool cooling{};
    bool changed(const WorldKey& key) noexcept {
        if (!cooling || failed == key) return false;
        cooling = false;
        return true;
    }
};
struct RejectRun {
    unsigned last{}, consecutive{};
    bool record(unsigned key) noexcept {
        if (!key || key != last) consecutive = 0;
        last = key;
        return key && ++consecutive == 4;
    }
};
} // namespace perf::galaxy
