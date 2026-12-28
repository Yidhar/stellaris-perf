#pragma once
#include "perf_resource_retry.hpp"
#include "perf_state.hpp"
#include <d3d11_1.h>

namespace perf::instances::mesh_retry {

// Settings worker only. A pass shared with the turret store cannot be
// detached just because the instancing option is now off.
struct Pass {
    bool hooked{}, accepted{}, locked{}, trimmed{};
    template<class Toggle>
    bool sync(bool mesh, bool turrets, Toggle change) {
        if (locked) return false;
        const bool want = mesh || turrets;
        if (want != hooked) {
            if (!change(want)) {
                if (want) {
                    locked = mesh && !accepted;
                    state::Note(state::Id::MeshPass, locked ? state::Level::Locked : state::Level::Partial,
                                accepted ? "pass_reenable" : "pass_enable");
                } else
                    state::Note(state::Id::MeshPass, state::Level::Partial, "pass_disable");
                return false;
            }
            hooked = want;
        }
        if (mesh) accepted = true;
        state::Clear(state::Id::MeshPass);
        return true;
    }
    bool trim(bool mesh) {
        if (!mesh || !hooked || trimmed) return false;
        trimmed = true;
        return true;
    }
};

// A retry belongs to exactly one program, engine shader serials and device.
// Waiting is aggregate: success for one pair cannot hide a second pending pair.
struct Starts {
    unsigned pending{};
    bool failed(resource::Retry& r, uint64_t now) noexcept {
        if (r.exhausted()) return false;
        if (!r.failures()) ++pending;
        state::Note(state::Id::MeshThread, state::Level::Waiting, "thread_create");
        if (r.fail(now)) return true;
        if (!--pending) state::Clear(state::Id::MeshThread);
        state::Note(state::Id::MeshPair, state::Level::Partial, "thread_limit");
        return false; // caller refuses just this pair, as for a shader error
    }
    void finish(resource::Retry& r) noexcept {
        if (r.failures() && !r.exhausted() && !--pending) state::Clear(state::Id::MeshThread);
        r.reset();
    }
};

inline bool temporary(HRESULT hr) noexcept {
    return hr == E_OUTOFMEMORY || hr == E_PENDING || hr == DXGI_ERROR_WAS_STILL_DRAWING ||
           hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE || hr == DXGI_ERROR_WAIT_TIMEOUT ||
           hr == HRESULT_FROM_WIN32(ERROR_BUSY) || hr == HRESULT_FROM_WIN32(ERROR_RETRY) ||
           hr == HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_MEMORY);
}

// Game thread only. A recorder and the immediate context it wraps share the
// same device budget. Unsupported features never arm the timer.
struct Device {
    resource::Retry retry;
    bool refused{};
    void* identity{}; // comparison only; loss of visibility does not mean a new context
    bool change(void* real) noexcept {
        if (!real || real == identity) return false;
        identity = real;
        reset();
        return true;
    }
    void reset() noexcept {
        refused = false;
        retry.reset();
        state::Clear(state::Id::MeshDevice);
    }
    bool due(uint64_t now) const noexcept { return !refused && retry.due(now); }
    bool fail(uint64_t now, bool again, const char* why) noexcept {
        const bool waiting = again && retry.fail(now);
        refused = !waiting;
        state::Note(state::Id::MeshDevice, waiting ? state::Level::Waiting : state::Level::Partial, why);
        return false;
    }
    // 'borrowed' remains valid through the retained interface only. Neither
    // output is published until both queries have succeeded.
    template<class Context, class D, class C1>
    bool probe(Context* context, D*& borrowed, C1*& retained, uint64_t now) {
        if (!context || !due(now)) return false;
        D* device = nullptr;
        context->GetDevice(&device);
        if (!device) return fail(now, true, "no_device");
        D3D11_FEATURE_DATA_D3D11_OPTIONS opts{};
        HRESULT hr = device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &opts, sizeof opts);
        if (FAILED(hr) || !opts.ConstantBufferOffsetting) {
            device->Release();
            return fail(now, temporary(hr), FAILED(hr) ? "feature_query" : "offsets_unsupported");
        }
        C1* one = nullptr;
        hr = context->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&one);
        if (FAILED(hr) || !one) {
            device->Release();
            return fail(now, temporary(hr), hr == E_NOINTERFACE ? "no_context1" : "interface_query");
        }
        retained = one;
        borrowed = device;
        device->Release();
        reset();
        return true;
    }
};

} // namespace perf::instances::mesh_retry
