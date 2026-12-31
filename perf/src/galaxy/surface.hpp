#pragma once

#include "perf_gpu_trace.hpp"
#include "shared.hpp"
#include "perf_retry.hpp"
#include "perf_fault.hpp"

#include <dcomp.h>
#include <dwmapi.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace perf::galaxy {

HRESULT SubmitDisplay(IDXGISwapChain1* chain) noexcept;

// Completely separate from the game's swap chain. No window is created or
// subclassed, and the root remains detached until a successful Present.
class Surface {
    using Q = long long;
    HWND hwnd{};
    DWORD winTid{}, dpi{};
    HMONITOR monitor{};
    LONG clientW{}, clientH{};
    HANDLE latency{}, timer{};
    Q freq{}, period{}, next{};
    Q missedSince{};
    bool com{}, submitted{};
    ComPtr<IDCompositionDevice> dcomp;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    ComPtr<IDXGISwapChain2> swap;

    static Q clockQ() {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        return t.QuadPart;
    }

    static DWORD windowDpi(HWND h) {
        using Proc = UINT(WINAPI*)(HWND);
        static auto get =
            reinterpret_cast<Proc>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
        return get ? get(h) : 0;
    }

    bool failure(const char* where, HRESULT hr) {
        const auto removed = dev ? dev->GetDeviceRemovedReason() : S_OK;
        if (retry::DeviceLost(hr) || FAILED(removed))
            gpu_trace::Lost(gpu_trace::Role::Display, where, hr, dev.Get());
        transient = !retry::Permanent(hr) && hr != E_UNEXPECTED && SUCCEEDED(removed);
        std::snprintf(error, sizeof(error), "display: %s (0x%08lX)", where, static_cast<unsigned long>(hr));
        return false;
    }

    void measurePeriod() {
        double hz = 60.;
        MONITORINFOEXW m{};
        m.cbSize = sizeof(m);
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        bool known = GetMonitorInfoW(monitor, &m) &&
                     EnumDisplaySettingsW(m.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 20 &&
                     dm.dmDisplayFrequency <= 1000;
        if (known) hz = double(dm.dmDisplayFrequency);
        DWM_TIMING_INFO dwm{};
        dwm.cbSize = sizeof(dwm);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &dwm)) && dwm.qpcRefreshPeriod) {
            double z = double(freq) / double(dwm.qpcRefreshPeriod);
            if (z >= 20 && z <= 1000 && (!known || std::abs(z - hz) < 1.2)) hz = z;
        }
        periodMs = 1000. / hz;
        period = std::max<Q>(1, Q(double(freq) / hz + .5));
    }

    bool delayTo(Q due) {
        Q now = clockQ();
        if (now >= due) return true;
        Q dt = std::min<Q>(due - now, 2 * period);
        LARGE_INTEGER wait{};
        wait.QuadPart = -std::max<Q>(1, dt * 10000000LL / freq);
        if (!SetWaitableTimer(timer, &wait, 0, nullptr, nullptr, FALSE)) return false;
        DWORD x = WaitForSingleObject(timer, DWORD(std::ceil(dt * 1000. / freq)) + 8);
        return x == WAIT_OBJECT_0 || x == WAIT_TIMEOUT;
    }

  public:
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11RenderTargetView> rtv;
    double periodMs{};
    char error[192]{};
    bool visible{}, transient{};

    Surface() = default;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    // Created and destroyed on the display worker. Never run from DllMain.
    ~Surface() {
        if (visible) show(false);
        if (ctx) ctx->ClearState();
        visual.Reset();
        target.Reset();
        dcomp.Reset();
        rtv.Reset();
        if (latency) CloseHandle(latency);
        if (timer) CloseHandle(timer);
        swap.Reset();
        if (ctx) ctx->Flush(); // dispatch deferred D3D releases after dropping the composition chain
        ctx.Reset();
        if (dev) {
            gpu_trace::Step("display.destroy");
            gpu_trace::SetDevice(gpu_trace::Role::Display, nullptr);
        }
        dev.Reset();
        if (com) CoUninitialize();
    }

    enum class Status {
        Current,
        Hidden,
        Changed,
        Lost
    };
    Status status(bool first = false) {
        DWORD pid = 0;
        DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
        if (!hwnd || !IsWindow(hwnd) || !tid || pid != GetCurrentProcessId() || (!first && winTid != tid))
            return Status::Lost;
        if (retry::Hidden(hwnd)) return Status::Hidden;
        RECT rc{};
        if (!GetClientRect(hwnd, &rc)) return Status::Lost;
        LONG w = rc.right - rc.left, h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0) return Status::Hidden;
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (!mon) return Status::Lost;
        DWORD dp = windowDpi(hwnd);
        if (first) {
            winTid = tid;
            clientW = w;
            clientH = h;
            monitor = mon;
            dpi = dp;
        }
        if (clientW != w || clientH != h || monitor != mon || dpi != dp) return Status::Changed;
        return Status::Current;
    }

    bool start(HWND win, LUID id) {
        hwnd = win;
        LARGE_INTEGER q{};
        if (!QueryPerformanceFrequency(&q) || q.QuadPart < 1) return failure("QPC", E_UNEXPECTED);
        freq = q.QuadPart;
        if (status(true) != Status::Current)
            return failure("foreign, hidden or missing game window", E_ACCESSDENIED);
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr)) return failure("CoInitializeEx", hr);
        com = true;
        BOOL composition = FALSE;
        hr = DwmIsCompositionEnabled(&composition);
        if (FAILED(hr) || !composition) return failure("desktop composition", FAILED(hr) ? hr : E_FAIL);
        measurePeriod();

        // Shared textures are valid only on the very same hardware adapter.
        ComPtr<IDXGIFactory2> factory;
        hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) return failure("CreateDXGIFactory1", hr);
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0; i < 128; i++) {
            ComPtr<IDXGIAdapter1> candidate;
            hr = factory->EnumAdapters1(i, &candidate);
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            if (FAILED(hr)) return failure("EnumAdapters1", hr);
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(candidate->GetDesc1(&desc)) && desc.AdapterLuid.LowPart == id.LowPart &&
                desc.AdapterLuid.HighPart == id.HighPart && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                adapter = candidate;
                break;
            }
        }
        if (!adapter) return failure("exact hardware LUID not found", DXGI_ERROR_NOT_FOUND);
        D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0}, got{};
        gpu_trace::Step("display.create");
        hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                               want, 2, D3D11_SDK_VERSION, &dev, &got, &ctx);
        gpu_trace::Step("display.device", hr);
        if (FAILED(hr)) return failure("secondary D3D11 device", hr);
        gpu_trace::SetDevice(gpu_trace::Role::Display, dev.Get());
        gpu_trace::Progress(3, 0, 0);
        ComPtr<IDXGIDevice> dx;
        if (FAILED(hr = dev.As(&dx))) return failure("IDXGIDevice", hr);
        hr = DCompositionCreateDevice(dx.Get(), IID_PPV_ARGS(&dcomp));
        if (FAILED(hr)) return failure("DCompositionCreateDevice", hr);

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = W;
        desc.Height = H;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        desc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        ComPtr<IDXGISwapChain1> chain;
        hr = factory->CreateSwapChainForComposition(dev.Get(), &desc, nullptr, &chain);
        if (FAILED(hr)) return failure("composition swapchain", hr);
        if (FAILED(hr = chain.As(&swap))) return failure("IDXGISwapChain2", hr);
        if (FAILED(hr = swap->SetMaximumFrameLatency(1))) return failure("SetMaximumFrameLatency", hr);
        latency = swap->GetFrameLatencyWaitableObject();
        if (!latency) return failure("frame latency handle", E_HANDLE);
        // Private timer for an unpaced queue only. Do not change system timer resolution.
        timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                       TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (!timer) return failure("timer", HRESULT_FROM_WIN32(GetLastError()));

        ComPtr<ID3D11Texture2D> front;
        if (FAILED(hr = swap->GetBuffer(0, IID_PPV_ARGS(&front)))) return failure("GetBuffer", hr);
        if (FAILED(hr = dev->CreateRenderTargetView(front.Get(), nullptr, &rtv)))
            return failure("secondary RTV", hr);
        if (FAILED(hr = dcomp->CreateTargetForHwnd(hwnd, TRUE, &target)))
            return failure("CreateTargetForHwnd", hr);
        if (FAILED(hr = dcomp->CreateVisual(&visual))) return failure("CreateVisual", hr);
        if (FAILED(hr = visual->SetContent(swap.Get()))) return failure("Visual.SetContent", hr);
        if (clientW != W || clientH != H) {
            D2D_MATRIX_3X2_F mat{};
            mat._11 = float(clientW) / W;
            mat._22 = float(clientH) / H;
            if (FAILED(hr = visual->SetTransform(mat))) return failure("client transform", hr);
        }
        return status() == Status::Current || failure("client changed during setup", E_ABORT);
    }

    bool pace() {
        DWORD maxwait = DWORD(std::ceil(periodMs * 2.0)) + 3;
        // A missing latency signal does not imply that Present is failing.
        // The old four waits varied with refresh rate. Keep submitting without
        // blocking the owner, and bound the whole outage by elapsed time.
        const bool live = visible && submitted;
        const Q before = clockQ();
        DWORD wait;
#ifdef PERF_TEST_FAULTS
        if (live && fault::On(fault::kLatency)) {
            Sleep(maxwait);
            wait = WAIT_TIMEOUT;
        } else
#endif
        wait = WaitForSingleObject(latency, live ? maxwait : 0);
        Q now = clockQ();
        if (live && wait == WAIT_TIMEOUT) {
            if (!missedSince) missedSince = before;
            if ((now - missedSince) * 1000 >= freq * 550)
                return failure("latency timeout", DXGI_ERROR_WAIT_TIMEOUT);
        } else if (wait != WAIT_OBJECT_0 && wait != WAIT_TIMEOUT)
            return failure("latency wait", E_HANDLE);
        else
            missedSince = 0;
        if (next && (!visible || !submitted || now + period / 3 < next) && !delayTo(next))
            return failure("pacing timer", E_HANDLE);
        Q done = clockQ();
        if (!next || done >= next + period || done + period / 2 < next)
            next = done + period;
        else
            next += period;
        auto hr = dev->GetDeviceRemovedReason();
        return SUCCEEDED(hr) || failure("secondary device lost", hr);
    }

    HRESULT present() {
        gpu_trace::PresentBegin(gpu_trace::Role::Display);
        HRESULT hr = fault::On(fault::kOccluded) ? DXGI_STATUS_OCCLUDED :
                     fault::On(fault::kTransientPresent) ? E_FAIL : SubmitDisplay(swap.Get());
        gpu_trace::PresentEnd(gpu_trace::Role::Display, hr);
        if (hr == S_OK)
            submitted = true;
        else if (hr != DXGI_ERROR_WAS_STILL_DRAWING && hr != DXGI_STATUS_OCCLUDED)
            failure("secondary Present", hr);
        return hr;
    }

    bool show(bool on) {
        if (visible == on) return true;
        if (on && !submitted) return failure("empty root", E_UNEXPECTED);
        HRESULT hr = target->SetRoot(on ? visual.Get() : nullptr);
        if (SUCCEEDED(hr)) hr = dcomp->Commit();
        if (FAILED(hr)) {
            target->SetRoot(nullptr);
            dcomp->Commit();
            return failure("DComp root commit", hr);
        }
        gpu_trace::Step(on ? "display.show" : "display.hide");
        visible = on;
        if (!on) {
            submitted = false;
            next = 0;
            missedSince = 0;
        }
        return true;
    }
};
} // namespace perf::galaxy
