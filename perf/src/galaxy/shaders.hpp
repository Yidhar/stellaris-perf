#pragma once
#include "shared.hpp"
#include <d3dcompiler.h>

namespace perf::galaxy {
// Retain only CPU bytes, never a device or a compiler COM object. Each
// cache has a single writer: the INI worker for compute, the (sole) display
// worker for composition. A new consumer cannot start until its predecessor
// has exited. Failed compilations also have a stable result.
struct ShaderBytes {
    std::vector<uint8_t> bytes;
    HRESULT result = E_PENDING;

    bool prepare(const char* src, size_t n, const char* entry, const char* profile, UINT flags) noexcept {
        if (result != E_PENDING)
            return SUCCEEDED(result);
        ComPtr<ID3DBlob> binary;
        result = D3DCompile(src, n, "stellaris-perf/galaxy", nullptr, nullptr, entry, profile, flags, 0,
                            &binary, nullptr);
        if (FAILED(result))
            return false;
        try {
            const auto* first = static_cast<const uint8_t*>(binary->GetBufferPointer());
            bytes.assign(first, first + binary->GetBufferSize());
        } catch (...) {
            result = E_OUTOFMEMORY;
            return false;
        }
        return true;
    }
};
bool PrepareCompute() noexcept;
} // namespace perf::galaxy
