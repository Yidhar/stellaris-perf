#pragma once
#include "shared.hpp"
#include <d3dcompiler.h>
#include <new>

namespace perf::galaxy {
// The configuration worker prepares all CPU bytes before enabling capture.
// The display worker only sees successful, immutable results. Rebuilding a
// device does not require a new compilation.
struct ShaderBytes {
    std::vector<uint8_t> bytes;
    HRESULT result = E_PENDING;

    template<class Compile> bool build(Compile compile) noexcept {
        if (result != E_PENDING && result != E_OUTOFMEMORY)
            return SUCCEEDED(result);
        try {
            std::vector<uint8_t> output;
            result = compile(output);
            if (SUCCEEDED(result)) {
                if (output.empty()) result = E_FAIL;
                else bytes.swap(output);
            }
        } catch (const std::bad_alloc&) {
            result = E_OUTOFMEMORY;
        } catch (...) {
            result = E_FAIL;
        }
        return SUCCEEDED(result);
    }
    bool prepare(const char* src, size_t n, const char* entry, const char* profile, UINT flags) noexcept {
        return build([&](std::vector<uint8_t>& output) -> HRESULT {
            ComPtr<ID3DBlob> binary;
            HRESULT hr = D3DCompile(src, n, "stellaris-perf/galaxy", nullptr, nullptr, entry, profile, flags, 0,
                                    &binary, nullptr);
            if (FAILED(hr)) return hr;
            if (!binary || !binary->GetBufferSize()) return E_FAIL;
            const auto* first = static_cast<const uint8_t*>(binary->GetBufferPointer());
            output.assign(first, first + binary->GetBufferSize());
            return S_OK;
        });
    }
};
HRESULT PrepareCompute() noexcept;
} // namespace perf::galaxy
