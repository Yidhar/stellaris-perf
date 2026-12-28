#pragma once
#include "perf_resource_retry.hpp"
#include "perf_state.hpp"
#include <windows.h>
#include <dxgi.h>
#include <utility>

namespace perf::galaxy {
// One writer (the configuration thread). Keep the requested image only while
// waiting; the actual capture hooks are not armed until all stages succeeded.
struct ShaderStartup {
    resource::Retry retry;
    uintptr_t pending{};
    bool permanent{}, prepared{};

    void cancel() noexcept {
        pending = 0;
        if (permanent || !retry.failures()) return;
        retry.reset();
        state::Clear(state::Id::GalaxyShader);
    }
    template<class Compute, class Compose>
    bool prepare(uintptr_t base, uint64_t ms, Compute compute, Compose compose) noexcept {
        if (prepared) return true;
        if (permanent || !retry.due(ms)) return false;
        HRESULT hr = compute();
        const bool first = FAILED(hr);
        if (!first) hr = compose();
        pending = 0;
        if (SUCCEEDED(hr)) {
            prepared = true;
            retry.reset();
            state::Clear(state::Id::GalaxyShader);
            return true;
        }
        if (hr != E_OUTOFMEMORY) {
            permanent = true;
            state::Note(state::Id::GalaxyShader, state::Level::Locked,
                        first ? "compute shader compilation" : "composition shader compilation");
        } else if (retry.shaderFail(ms)) {
            pending = base;
            state::Note(state::Id::GalaxyShader, state::Level::Waiting,
                        first ? "compute shader: out of memory" : "composition shader: out of memory");
        } else {
            state::Note(state::Id::GalaxyShader, state::Level::Locked,
                        "shader memory retries exhausted");
        }
        return false;
    }
};

// The render owner keeps one gate per pin page. Neither interface becomes
// visible to the draw path on a failed query. No waits or shader work here.
template<class Native, class Extended>
struct PinInterfaces {
    Native native;
    Extended c;
    resource::Retry retry;
    bool unsupported{};

    template<class Pointer, class Probe>
    bool acquire(Pointer p, uint64_t ms, Probe probe) noexcept {
        if (native) return native.Get() == p;
        if (unsupported || !retry.due(ms)) return false;
        Extended candidate{};
        const HRESULT hr = probe(p, candidate);
        if (SUCCEEDED(hr) && candidate) {
            c = std::move(candidate);
            native = p;
            retry.reset();
            state::Clear(state::Id::PinDevice);
            return true;
        }
        if (hr == E_NOINTERFACE || hr == E_NOTIMPL || hr == E_INVALIDARG ||
            hr == DXGI_ERROR_UNSUPPORTED || hr == DXGI_ERROR_INVALID_CALL ||
            hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
            hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR) {
            unsupported = true;
            state::Note(state::Id::PinDevice, state::Level::Locked, "pin device or offsets unavailable");
        } else if (retry.fail(ms)) {
            state::Note(state::Id::PinDevice, state::Level::Waiting, "pin device query failed");
        } else {
            state::Note(state::Id::PinDevice, state::Level::Locked, "pin device retries exhausted");
        }
        return false;
    }
};
} // namespace perf::galaxy
