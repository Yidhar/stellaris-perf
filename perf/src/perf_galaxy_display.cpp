#include "perf_gpu_trace.hpp"
#include "galaxy/shared.hpp"
#include "galaxy/compositor.hpp"
#include "galaxy/pose.hpp"
#include "galaxy/recovery.hpp"
#include "galaxy/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace perf::galaxy {
// One submission point for the private chain. Never re-enter the engine
// wrapper and never invoke a plug-in's saved Present pointer. Present1, not Present: a plug-in that hooks
// IDXGISwapChain::Present (the MCP bridge) catches every swap chain of the process, and would run its work for
// the game's main thread on this one.
__declspec(noinline) HRESULT SubmitDisplay(IDXGISwapChain1* chain) noexcept {
    const DXGI_PRESENT_PARAMETERS whole{};
    return chain->Present1(1, DXGI_PRESENT_DO_NOT_WAIT, &whole);
}
namespace {

// Consumer references are private to this thread. In particular these are not
// the game's texture pointers: objects are opened on the second D3D11 device.
struct Input {
    uint64_t atlasGeneration{};
    ComPtr<ID3D11ShaderResourceView> srv[Ntex];
    Layers view{};

    bool open(ID3D11Device* device, const Packet& packet, int layer) {
        ComPtr<ID3D11Texture2D> texture;
        if (!packet.handles[layer] ||
            FAILED(device->OpenSharedResource(packet.handles[layer], IID_PPV_ARGS(&texture))))
            return false;
        if (FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, srv[layer].ReleaseAndGetAddressOf())))
            return false;
        view[layer] = srv[layer].Get();
        return true;
    }

    bool prepare(ID3D11Device* device, const Packet& packet) {
        // Lazy layers are replaced only by the producer while this slot is free.
        if (!srv[5] || atlasGeneration != packet.atlasGeneration) {
            if (!open(device, packet, 5)) return false;
            atlasGeneration = packet.atlasGeneration;
        }
        if (packet.data.under && !srv[6] && !open(device, packet, 6)) return false;
        view[6] = packet.data.under ? srv[6].Get() : view[0];
        return true;
    }
};

class Display {
    Shared& shared;
    Surface surface;
    Composer compositor;
    Pose pose;
    Plan plan;
    Recovery recovery;
    Input inputs[Ring];
    ComPtr<ID3D11DeviceContext4> context4;
    ComPtr<ID3D11Fence> retired;
    uint64_t stamp{}, active{}, used[Ring]{}, completed{};
    bool releasing[Ring]{};
    int a = -1, b = -1;
    double busySince{};

    void hide() {
        shared.visible = false;
        if (surface.visible && !surface.show(false)) shared.fail(surface.error, surface.transient);
    }
    void fail(const char* message, bool transient = true) {
        const auto removed = surface.dev ? surface.dev->GetDeviceRemovedReason() : S_OK;
        if (FAILED(removed))
            gpu_trace::Lost(gpu_trace::Role::Display, message, removed, surface.dev.Get());
        if (!shared.stop)
            shared.fail(message, transient && SUCCEEDED(removed));
        hide();
    }

    // If a GPU read may still be in flight, retain ownership of the slot even
    // though it is no longer one of our two interpolation endpoints.
    void reap() {
        auto complete = retired->GetCompletedValue();
        if (complete == UINT64_MAX) {
            fail("display fence: adapter removed", false);
            return;
        }
        completed = complete;
        gpu_trace::Progress(3, stamp, completed);
        for (int i = 0; i < Ring; ++i) {
            if (!releasing[i] || complete < used[i]) continue;
            releasing[i] = false;
            shared.slots[i].state.store(0, std::memory_order_release);
        }
    }
    void drop(int i) {
        if (i >= 0) releasing[i] = true;
    }
    void reset() {
        hide();
        drop(a);
        drop(b);
        drop(recovery.pending);
        a = b = -1;
        recovery = Recovery{};
        pose = Pose{};
        busySince = 0;
        surface.ctx->Flush(); // an epoch can be revoked between draw and Present
    }
    bool stale() const {
        return shared.stop || shared.fatal || !shared.valid || !shared.rate || shared.epoch.load() != active;
    }
    bool windowCurrent() {
        auto status = surface.status();
        if (status == Surface::Status::Current) return true;
        // No rebuilds on the consuming thread. The owner debounces actual
        // back-buffer size and visibility before constructing another worker.
        hide();
        if (status == Surface::Status::Hidden)
            shared.pause(false);
        else
            shared.fail("window changed or unavailable", true);
        return false;
    }
    void acquire(double ts, bool drain = false) {
        for (int i = 0; i < Ring; i++) {
            auto& p = shared.slots[i];
            int published = 2;
            if (!p.state.compare_exchange_strong(published, 3)) continue;
            // Publication may race an epoch bump while we are scanning slots.
            // Preserve a newly published frame for the next iteration.
            if (drain || p.data.epoch != active) {
                if (shared.valid && shared.rate && p.data.epoch == shared.epoch.load())
                    p.state.store(2, std::memory_order_release);
                else
                    drop(i);
                continue;
            }
            if (b >= 0 && p.serial <= shared.slots[b].serial) {
                drop(i);
                continue;
            }
            recovery.offer(i, p.serial, ts, [this](int slot) { drop(slot); });
        }
    }
    bool advance(int hz) {
        int candidate = recovery.take();
        if (candidate < 0) return true;
        auto& packet = shared.slots[candidate];
        if (!inputs[candidate].prepare(surface.dev.Get(), packet)) {
            fail("display: failed to open shared atlas or HUD prefix");
            return false;
        }
        const auto& next = packet.data;
        if (b >= 0) {
            double span = next.clockMs - shared.slots[b].data.clockMs;
            if (!(span > 0) || span > 1400) {
                drop(a);
                drop(b);
                a = b = -1;
                pose = Pose{};
            }
        }
        drop(a);
        a = b;
        b = candidate;
        bool follow = recovery.steps > 0;
        const auto& old = shared.slots[a < 0 ? b : a].data;
        recovery.accept(old.clockMs, next.clockMs, hz, surface.periodMs, a < 0);
        if (a >= 0 && (recovery.steps || follow)) {
            int limit = Pose::recoverySteps(old, next, surface.periodMs);
            // A held successor may be only two keyframes apart. Keep limiting
            // displacement until it too can be reached without a sudden jump.
            if (recovery.steps || limit >= 3) {
                recovery.steps = std::max(recovery.steps, limit);
                recovery.finished = false;
                recovery.play = old.clockMs;
            }
        }
        return true;
    }
    bool submit(int hz, double ts) {
        int left = a < 0 ? b : a;
        const auto& prev = shared.slots[left].data;
        const auto& next = shared.slots[b].data;
        double t = recovery.sample(ts, prev.clockMs, next.clockMs);
        pose.compute(prev, next, t, plan, recovery.steps != 0);
        if (plan.reason == Pose::Invalid) {
            fail("display: invalid pose or icon identity", false);
            return false;
        }
        if (!compositor.draw(surface.ctx.Get(), surface.rtv.Get(), inputs[left].view, inputs[b].view, plan)) {
            fail(compositor.error.c_str(), compositor.transient);
            return false;
        }
        if (FAILED(context4->Signal(retired.Get(), ++stamp))) {
            fail("display: retirement fence signal");
            return false;
        }
        gpu_trace::Progress(3, stamp, completed);
        used[left] = used[b] = stamp;
        if (stale()) return true;
        if (!windowCurrent()) return false;
        const bool profile = shared.profile.load(std::memory_order_relaxed);
        double before = profile ? now() : 0.;
        auto hr = surface.present();
        double after = profile ? now() : 0.;
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
            ++shared.busy;
            if (!busySince) busySince = ts;
            if (ts - busySince >= retry::kTimeoutMs) {
                fail("display: composition queue did not advance");
                return false;
            }
            return true;
        }
        if (hr == DXGI_STATUS_OCCLUDED) {
            shared.pause(true);
            hide();
            return false;
        }
        if (hr != S_OK) {
            fail(surface.error, surface.transient);
            return false;
        }
        busySince = 0;
        if (stale()) return true;
        if (!surface.visible) {
            if (!windowCurrent()) return false;
            if (!surface.show(true)) {
                fail(surface.error, surface.transient);
                return false;
            }
            if (stale()) {
                hide();
                return true;
            }
            shared.visible = true;
            ++shared.shown;
        }
        if (profile) ReportPresent(before, after, plan.reason, next.seq, hz);
        ++shared.count;
        recovery.presented(plan.useLatest, next.clockMs);
        if (plan.useLatest && a >= 0) {
            drop(a);
            a = -1;
        }
        return true;
    }

  public:
    explicit Display(Shared& state) : shared(state) {}
    ~Display() { hide(); }
    void run() {
        if (!surface.start(shared.window, shared.luid)) {
            if (retry::Hidden(shared.window) || surface.status() == Surface::Status::Hidden)
                shared.pause(false);
            else if (surface.status() != Surface::Status::Current)
                shared.fail("window unavailable during display setup", true);
            else
                fail(surface.error, surface.transient);
            return;
        }
        if (shared.stop) return;
        ComPtr<ID3D11Device5> device5;
        if (FAILED(surface.dev.As(&device5)) || FAILED(surface.ctx.As(&context4))) {
            fail("display: unsupported secondary fence", false);
            return;
        }
        HRESULT fence = device5->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(&retired));
        if (FAILED(fence)) {
            fail("display: no secondary fence", !retry::Permanent(fence));
            return;
        }
        if (!compositor.init(surface.dev.Get())) {
            fail(compositor.error.c_str(), compositor.transient);
            return;
        }
        for (int i = 0; i < Ring; i++) {
            if (shared.stop) return;
            for (int j = 0; j < 5; ++j) {
                if (!inputs[i].open(surface.dev.Get(), shared.slots[i], j)) {
                    fail("display: failed to open shared scene");
                    return;
                }
            }
        }
        plan.items.reserve(2 * (AW / CX) * (AH / CY));
        shared.period = surface.periodMs;
        shared.ready = true;
        while (!shared.stop && !shared.fatal && !shared.recreate) {
            reap();
            int hz = shared.rate;
            auto generation = shared.epoch.load();
            if (!shared.valid || !hz || generation != active) {
                if (a >= 0 || b >= 0 || recovery.pending >= 0 || generation != active) reset();
                active = generation;
                if (!shared.valid || !hz) {
                    // Drain revoked publications even without a visible frame:
                    // otherwise all four slots can stay occupied indefinitely.
                    acquire(0., true);
                    Sleep(2);
                    continue;
                }
            }
            if (!windowCurrent()) return;
            if (!surface.pace()) {
                if (windowCurrent()) fail(surface.error, surface.transient);
                return;
            }
            if (stale()) continue;
            double ts = now();
            acquire(ts);
            if (!advance(hz)) return;
            reap();
            if (b >= 0 && !stale() && !submit(hz, ts)) return;
        }
    }
};
} // namespace

void Shared::dispatch() {
    try {
        Display(*this).run();
    } catch (const std::bad_alloc&) {
        if (!stop) fail("display: out of memory", true);
    } catch (...) {
        if (!stop) fail("display: unexpected display exception", false);
    }
    ready = false;
    visible = false;
    exited.store(true, std::memory_order_release);
}

} // namespace perf::galaxy
