#include "perf_picture.hpp"
#include "perf_device_trace.hpp"
#include "perf_name_wide.hpp"
#include "perf_gpu_trace.hpp"
#include "perf_gpu_watch.hpp"
#include "perf_galaxy.hpp"
#include "perf_scene.hpp"
#include "perf_state.hpp"
#include "perf_fault.hpp"
#include "perf_render.hpp"
#include "perf_retry.hpp"
#include "perf_tweaks.hpp"
#include "scene/recorder.hpp"
#include "scene/player.hpp"
#include "scene/imgui.hpp"
#include "perf_hooks.hpp"
#include "scene/icon_capture.hpp"
#include "stellaris_sdk.hpp"

#include <d3d11_4.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <new>
#include <system_error>
#include <vector>

namespace perf::scene {
std::atomic<bool> serializeCreates{};
std::atomic<bool> recording{false}, pause_idle{false};
double Now() {
    static const double period = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1. / (double)f.QuadPart; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * period;
}
namespace {
using Address = uintptr_t;
Address g_base = 0;
unsigned shaderEpoch = 1;
template <typename T> T& At(Address p, ptrdiff_t offset = 0) { return *(T*)(p + offset); }

constexpr int kTapes = 3;          // one is written, one waits, one is shown
constexpr int kMovingHz = 30;      // frames a second asked of the main thread while the view is touched or moves
constexpr int kMovingMs = 600;     // and for so long after
constexpr int kReads = 4, kReadFrames = 60;   // so many calls that cannot wait, in so many frames in a row: not for us

std::atomic<bool> g_on{false}, g_failed{false}, g_drain{false}, g_drained{false};
std::atomic<int> g_hz{10};
std::atomic<uint64_t> g_shown{0};   // pictures
uint64_t g_frames = 0, g_direct = 0;   // the game's thread
int g_entered = 0;
constexpr ULONGLONG kSpareMemory = 1ull << 30;   // so much the system must still have to give when a frame begins

bool Short() {   // asked before a frame needs memory: in the middle of one there is no way back to the engine
    MEMORYSTATUSEX s{sizeof s};
    return fault::On(fault::kShort) || GlobalMemoryStatusEx(&s) && s.ullAvailPageFile < kSpareMemory;
}

void Fail(const char* what, unsigned code = 0) {
    if (retry::DeviceLost(HRESULT(code))) gpu_trace::Lost(gpu_trace::Role::Scene, what, HRESULT(code));
    if (g_failed.exchange(true)) return;
    state::systemDisplay.Fail(retry::DeviceLost(HRESULT(code)) ? "device lost" : what);
    if (code) Log("scene_thread: %s (%08X); the engine draws until the option is switched off and on again", what, code);
    else Log("scene_thread: %s; the engine draws until the option is switched off and on again", what);
}

// Temporary stops may come from either thread. Only the game thread sets the
// deadline, after End has joined the scene thread (or before it ever started).
std::atomic<const char*> g_pending{nullptr};   // first reason, always a string literal
unsigned g_code = 0;                           // only that writer; read after join
std::atomic<bool> g_reset{false};              // requested by Configure
std::atomic<unsigned> g_delay{0};              // snapshot for Stats
retry::Backoff g_retry;
retry::WindowGate g_view;
constexpr char kInvisible[] = "the window is hidden";
void PauseWindow(bool occluded) {
    g_retry.Interrupt();
    if (g_view.Pause(occluded)) {
        state::systemDisplay.Pause(occluded);
        Log("scene_thread: paused, window not visible");
    }
}
const char* g_reason = nullptr;
uint64_t g_seen = 0;

void Suspend(const char* what, HRESULT hr = S_OK) {
    if (retry::Permanent(hr)) return Fail(what, (unsigned)hr);
    const char* empty = nullptr;
    if (g_pending.compare_exchange_strong(empty, what)) g_code = (unsigned)hr;
}
void Stopped() {
    g_retry.Interrupt();
    const char* what = g_pending.exchange(nullptr);
    if (!what || g_failed || g_reset || !g_on || g_drain) return;
    if (what == kInvisible || g_code == unsigned(DXGI_STATUS_OCCLUDED))
        return PauseWindow(g_code == unsigned(DXGI_STATUS_OCCLUDED));
    g_view.NewFailure();
    const unsigned delay = g_retry.Fail(GetTickCount64());
    state::systemDisplay.Fail(what,delay);
    g_delay = delay;
    if (g_reason && !strcmp(g_reason, what)) return;
    g_reason = what;
    if (g_code) Log("scene_thread: %s (%08X); the engine draws, retry in %u s", what, g_code, delay);
    else Log("scene_thread: %s; the engine draws, retry in %u s", what, delay);
}
void Progress() {
    const auto shown = g_shown.load(std::memory_order_relaxed);
    if (shown == g_seen) return;
    g_seen = shown;
    const auto now = GetTickCount64();
    const bool resumed = g_view.Presented(now);
    if (g_retry.Success(now) || resumed) {
        state::systemDisplay.Resume();
        Log("scene_thread: recovered, presenting again");
    }
    if (!g_retry.Delay()) g_delay = 0, g_reason = nullptr;
}

// ---------------------------------------------------------------- the scene thread

class Renderer final : public Host {
public:
    ID3D11DeviceContext1* real = nullptr;
    ID3D11Device* device = nullptr;      // held by the context
    IDXGISwapChain* chain = nullptr;     // the engine's, good while ours is in its place
    IDXGISwapChain1* chain1 = nullptr;   // the same, held while pictures are shown
    Recorder* recorder = nullptr;

private:
    HANDLE wake = nullptr;
    std::thread thread;
    std::mutex m;
    std::condition_variable changed;
    std::deque<Tape*> ready;
    std::vector<std::unique_ptr<Tape>> all;
    std::vector<Tape*> spare;
    Tape* partial = nullptr;             // the main thread wants the context, once this has been played
    bool lent = false, stop = false, parked = true;
    std::unique_ptr<Shown> shown;
    size_t at_ = 0;                      // the command being played
    bool broken = false;                 // the frame shown could not be matched with the last: played for what it leaves, not shown
    uint64_t stalled = 0;                // repeated not-ready responses, not time waiting in a call

    // ---- other plug-ins at IDXGISwapChain::Present
    // They hook the function itself (the MCP bridge, overlays, recorders), take its caller for the game's main thread and
    // work there: with the engine, or with the context. So the scene thread shows its pictures with Present1, and for every
    // frame the game hands over the main thread calls Present once as a mere test (DXGI_PRESENT_TEST shows nothing). That
    // is never done while a picture is being drawn: `picture` is held for each. The main thread does not wait for it, but
    // tries again with every pass of the main loop, and only when the next frame is ready it has to.
    Picture picture;
    bool mine = false, owed = false;     // main thread: it holds `picture`; the call for the last frame is still to be made
    void Test() {
#ifdef PERF_TEST_FAULTS
        gpu_watch::PresentScope ignore;
#endif
        owed = false;
        gpu_trace::Step(gpu_trace::Track::Device, "main.test.begin");
        const HRESULT hr = chain->Present(0, DXGI_PRESENT_TEST);
        gpu_trace::Step(gpu_trace::Track::Device, "main.test.end", hr);
        ++told_n;
        if (retry::DeviceLost(hr)) gpu_trace::Lost(gpu_trace::Role::Scene, "test", hr, device);
    }
    struct Loose {   // around the main thread's waits for the scene thread, which may come from within such a hook
        Renderer& r;
        const bool had;
        explicit Loose(Renderer& r) : r(r), had(r.mine) { if (had) r.mine = false, r.picture.unlock(); }
        ~Loose() { if (had) r.picture.lock(), r.mine = true; }
    };

public:
    uint64_t told_n = 0, waited_n = 0;
    double waited = 0;                   // seconds
    void Owe() { owed = true; }
    void Tell(bool must) {
        if (!owed) return;
        if (mine) return Test();         // a hook that draws frames of its own (a save being loaded)
        if (!picture.try_lock()) {
            if (!must) return;
            const double from = Now();
            gpu_trace::Step(gpu_trace::Track::Device, "main.wait.picture");
            picture.lock();
            waited += Now() - from, ++waited_n;
        }
        mine = true;
        Test();
        mine = false;
        picture.unlock();
    }

    // ---- main thread
    Tape* Take() {
        Loose loose(*this);
        std::unique_lock<std::mutex> l(m);
        if (spare.empty() && all.size() >= kTapes) changed.wait(l, [&] { return !spare.empty(); });
        if (spare.empty()) all.push_back(std::make_unique<Tape>()), spare.push_back(all.back().get());
        Tape* t = spare.back();
        spare.pop_back();
        return t;
    }
    std::vector<const char*> told;
    void Note(const char* what) override {
        gpu_trace::Step(gpu_trace::Track::Borrow, what, 0, recorder->tape->serial);
        ++g_direct;
        if (std::find(told.begin(), told.end(), what) != told.end()) return;
        told.push_back(what);
        Log("scene_thread: made at once instead of recorded: %s", what);
    }
    void Cannot(const char* what) override { Fail(what); }
    int depth = 0;
    void Sync() override {
        if (depth++) return;
        gpu_trace::Step(gpu_trace::Track::Borrow, "sync.request", 0, recorder->tape->serial);
        Loose loose(*this);
        std::unique_lock<std::mutex> l(m);
        partial = recorder->tape;
        SetEvent(wake);
        changed.wait(l, [&] { return lent || parked; });
        gpu_trace::Step(gpu_trace::Track::Borrow, "sync.granted", 0, recorder->tape->serial);
    }
    void SyncDone() override {
        if (--depth) return;
        std::lock_guard<std::mutex> l(m);
        gpu_trace::Step(gpu_trace::Track::Borrow, "sync.return");
        lent = false, partial = nullptr;
        changed.notify_all();
    }
    void Gone() override;
    bool enterCreate() {
        if (mine || depth) return false; // already exclusive or in a synchronous borrow
        picture.lock();
        mine = true;
        return true;
    }
    void leaveCreate() {
        mine = false;
        picture.unlock();
    }
    bool firstSubmit{}, firstPlay{};
    void Submit(Tape* t) {
        Loose loose(*this);
        std::unique_lock<std::mutex> l(m);
        changed.wait(l, [&] { return ready.empty() || parked; });
        if (firstSubmit) {
            firstSubmit = false;
            gpu_trace::Step("scene.first.submit", 0, t->serial);
        }
        gpu_trace::Step(gpu_trace::Track::Submit, "scene.submit", 0, t->serial);
        ready.push_back(t);
        SetEvent(wake);
    }
    bool WakeReady() {
        if (!wake) wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        return wake != nullptr;
    }
    void Discard() {
        if (shown) shown->fleet.Drop(), shown->moves.pool.Stop();
        shown.reset();
        spare.clear(), all.clear();
        if (wake) CloseHandle(wake), wake = nullptr;
    }
    void Start() {
        gpu_trace::Step("scene.start");
        firstSubmit = firstPlay = true;
        parked = false, stop = false, broken = false;
        stalled = 0;
        shown = std::make_unique<Shown>();
        shown->moves.pool.Start(5);
        thread = std::thread([this] { Run(); });
        SetThreadPriority(thread.native_handle(), THREAD_PRIORITY_ABOVE_NORMAL);
    }
    void End() {   // everything handed over is played; then the context is the main thread's again, and the memory the system's
        Loose loose(*this);
        {
            std::lock_guard<std::mutex> l(m);
            stop = true;
            SetEvent(wake);
        }
        thread.join();
        gpu_trace::Step("scene.joined");
        Discard();
    }

private:
    // ---- scene thread
    void Give(Tape* t) {
        if (!t) return;
        t->Clear();
        std::lock_guard<std::mutex> l(m);
        spare.push_back(t);
        changed.notify_all();
    }
    double Beat() const {   // as often as the display shows a picture, wherever the window is now
        DXGI_SWAP_CHAIN_DESC d{};
        MONITORINFOEXW i{};
        i.cbSize = sizeof i;
        DEVMODEW mode{};
        mode.dmSize = sizeof mode;
        int hz = 60;
        if (SUCCEEDED(chain->GetDesc(&d)) && GetMonitorInfoW(MonitorFromWindow(d.OutputWindow, MONITOR_DEFAULTTONEAREST), &i) && EnumDisplaySettingsW(i.szDevice, ENUM_CURRENT_SETTINGS, &mode))
            hz = std::clamp((int)mode.dmDisplayFrequency, 60, 500);
        return 1. / hz;
    }
    void Run() {
        gpu_trace::Step("scene.worker.on");
        SetThreadDescription(GetCurrentThread(), L"stellaris_perf scene");
        HANDLE tick = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!tick) tick = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (!tick) Suspend("the display timer is unavailable", HRESULT_FROM_WIN32(GetLastError()));
        double period = Beat(), looked = Now(), next = looked;
        bool fresh = false;   // a new frame is in place and not shown yet: before anything else can be taken it has to be played once
        const auto until_next = [&](int handles) {
            HANDLE both[2] = {wake, tick};
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)std::max(1., (next - Now()) * 1e7);
            if ((handles == 2 && !SetWaitableTimer(tick, &due, 0, nullptr, nullptr, FALSE)) ||
                WaitForMultipleObjects(handles, both, FALSE, 200) == WAIT_FAILED) {
                Suspend("the display timer failed", HRESULT_FROM_WIN32(GetLastError()));
                Sleep(1);   // only this worker, without a lock, until the owner drains it
            }
        };
        for (;;) {
            if (Now() - looked > 2) period = Beat(), looked = Now();
            if (fresh) {   // it waits for the beat, unless the main thread waits for it
                bool hurry;
                { std::lock_guard<std::mutex> l(m); hurry = partial || stop; }
                const double now = Now();
                if (!hurry && !g_pending && !g_failed && now < next - .0003) { until_next(2); continue; }
                Show(true), fresh = false;
                next += period;
                if (next < now + period * .25) next = now + period;
                continue;
            }
            Tape* t = nullptr;
            {
                std::unique_lock<std::mutex> l(m);
                if (!ready.empty()) t = ready.front(), ready.pop_front(), changed.notify_all();
                else if (partial && !lent) {
                    Tape* p = partial;
                    l.unlock();
                    {
                        Picture::Draw g(picture);
                        const Turn turn = shown->Next(*p, true, true);
                        Guard(*p, turn.from, p->cmds.size(), turn.how);
                    }
                    l.lock();
                    p->played = p->cmds.size();
                    lent = true;
                    changed.notify_all();
                    changed.wait(l, [&] { return !lent; });
                    continue;
                } else if (stop) break;
            }
            if (t) {   // matched with what is shown in the time left before the next beat
                Install(t, Now());
                fresh = true;
                continue;
            }
            const double now = Now();
            const bool repeat = shown->tape && !g_pending && !g_failed;
            if (repeat && now >= next) {
                Show(false);
                next += period;
                if (next < now) next = now + period;
                continue;
            }
            until_next(repeat ? 2 : 1);
        }
        gpu_trace::Step("scene.worker.off");
        if (tick) CloseHandle(tick);
        std::lock_guard<std::mutex> l(m);
        parked = true;
        changed.notify_all();
    }

    void Install(Tape* t, double now) {
        Shown& s = *shown;
        const double alpha = s.Alpha(now);
        if (s.last_arrival) {
            const double gap = std::clamp(now - s.last_arrival, 1. / 240, .4);
            s.span = s.span * .6 + gap * .4;
            if (gap > s.span) s.span = gap * .5 + s.span * .5;
        }
        s.moves.jump = 400 * (float)std::clamp(s.last_arrival ? now - s.last_arrival : 0, .15, 1.);
        s.last_arrival = now;
        if (!broken) broken = !Match(*t, (float)alpha);   // the frames still on their way after a failure have nothing to be matched with
        if (broken) for (Cmd& c : t->cmds) {   // as the engine wrote it
            if (c.op == kWrite) c.stage &= ~(kCameraIn | kBodiesIn);
            else if (c.op >= kCraftHulls) c.op = kNothing;
        }
        Tape* old = s.tape;
        s.tape = t, s.installed = now;
        Give(old);   // the state the new frame begins with names objects the old one held: they are held by the new one, too
    }

    void MatchAll(Tape& t, float alpha) {
        Shown& s = *shown;
        if (fault::On(fault::kMatch)) RaiseException(0xE0000002, 0, 0, nullptr);
        s.moves.Next(t, alpha);
        s.fleet.Next(t.crafts, alpha, s.moves.jump, s.moves.pool);
        s.path.Next(t.camera, alpha);
        s.pins.Next(t, alpha, s.path.Moving());
        for (Cmd& c : t.cmds) if (c.op == kWrite) s.path.Mark(c);
        if (s.path.Moving()) tiled::Plan(t);
    }
    bool Match(Tape& t, float alpha) {
        __try {
            MatchAll(t, alpha);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Fail("an exception while a frame was matched with the last", GetExceptionCode());
            return false;
        }
    }

    void Show(bool fresh) {
        Picture::Draw g(picture);
        Shown& s = *shown;
        Tape& t = *s.tape;
        s.moves.alpha = (float)s.Alpha(Now());
        s.path.At(s.moves.alpha);
        s.pins.At(s.path.now, s.moves.alpha, s.path.exact);
        const Turn turn = s.Next(t, fresh, false);
        Guard(t, turn.from, t.cmds.size(), turn.how);   // from the start even where a part was played already: with one camera for all of it
        t.played = t.cmds.size();
        // Keep playing incoming work (including partial frames) right through
        // End: only repeats and presentation cease on a temporary failure.
        if (!t.present || broken || g_pending || g_failed) return;
        gpu_trace::PresentBegin(gpu_trace::Role::Scene, t.serial);
        const DXGI_PRESENT_PARAMETERS whole{};
        HRESULT hr = fault::On(fault::kOccluded) ? DXGI_STATUS_OCCLUDED :
                     fault::On(fault::kLatency) ? DXGI_ERROR_WAIT_TIMEOUT :
                     fault::On(fault::kTransientPresent) ? E_FAIL : chain1->Present1(t.vsync ? 1 : 0, 0, &whole);
        gpu_trace::PresentEnd(gpu_trace::Role::Scene, hr);
        if (retry::DeviceLost(hr)) gpu_trace::Lost(gpu_trace::Role::Scene, "Present1", hr, device);
        if (fault::On(fault::kPresent)) hr = DXGI_ERROR_DEVICE_REMOVED;
        if (hr != S_OK) {
            if (hr == DXGI_ERROR_WAIT_TIMEOUT || hr == DXGI_ERROR_WAS_STILL_DRAWING) {
                const uint64_t now = GetTickCount64();
                if (!stalled) stalled = now;
                if (now - stalled < retry::kTimeoutMs) return;   // no sleep, try on the next beat
            }
            const HRESULT removed = device->GetDeviceRemovedReason();
            if (FAILED(removed)) return Fail("the display device was lost", (unsigned)removed);
            return Suspend("the picture cannot be shown", hr);   // Stopped handles occlusion separately
        }
        stalled = 0;
        g_shown.fetch_add(1, std::memory_order_relaxed);
    }

    // ---- playing
    void Guard(Tape& t, size_t from, size_t to, How how) {
        if (firstPlay && from < to) {
            firstPlay = false;
            gpu_trace::Step("scene.first.play", 0, t.serial);
        }
        shown->fleet.Begin();
        if (from >= to) return;
        gpu_trace::PlayBegin(t.serial, from);
        auto& counts = shown->counts;
        counts = {};
        counts.commands = to - from;
        for (at_ = from; at_ < to; ++at_) {   // what comes after it is played all the same: it may fill a texture the engine needs later
            __try {
                if (fault::On(fault::kPlay) && at_ == from) RaiseException(0xE0000001, 0, 0, nullptr);
                Play(t, at_, to, how);
                break;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                const long code = static_cast<long>(GetExceptionCode());
                if (!counts.error) counts.error = code, counts.errorAt = at_;
                gpu_trace::Cursor(at_);
                gpu_trace::Step(gpu_trace::Track::Play, "play.fault", code, at_);
                Fail("an exception while a frame was played", code);
            }
        }
        gpu_trace::Frame(t.serial, counts);
        gpu_trace::PlayEnd(t.serial, to - 1, counts.error);
    }
public:
    void Play(Tape& t, size_t from, size_t to, How how) { scene::Play(t, from, to, how, real, device, shown.get(), at_); }
};
Renderer& g_renderer = *new Renderer;   // never destroyed: its thread may still run when the process ends
ID3D11Multithread* g_threads = nullptr;   // the device's own lock: on only while the scene thread draws
BOOL g_threads_before = FALSE;
Address g_slot_context = 0, g_slot_chain = 0;   // where the engine has its two pointers
Address g_game = 0;              // whose pictures are shown: the engine makes a new CInGameIdler for every save it loads
ULONGLONG g_moving_until = 0;
float g_last_view[16];
int g_reads = 0;
bool g_exclusive = false;        // somebody made it exclusive full screen: until the main loop's next pass
HWND g_window = nullptr;         // only while recording

// No secondary device here. Use the local memory budget when the driver's
// adapter exposes it; do not make DXGI 1.4 a requirement for scene_thread.
bool Pressure(bool first) {
    if (fault::On(fault::kPressure)) return true;
    static ULONGLONG check = 0;
    const ULONGLONG now = GetTickCount64();
    if (!first && now < check) return false;
    check = now + 2000;
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIAdapter> card;
    ComPtr<IDXGIAdapter3> adapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO q{};
    if (FAILED(g_renderer.device->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(dx->GetAdapter(&card)) ||
        FAILED(card.As(&adapter)) || FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &q)))
        return false;
    gpu_trace::Sample(q.CurrentUsage, q.Budget, now);
    return q.Budget && q.Budget <= q.CurrentUsage + (64ull << 20);
}

Address PlayersCamera() {
    const Address idler = At<Address>(g_base, sdk::glob::g_CurrentInGameIdler);
    return idler ? idler + sdk::rt::CInGameIdler_camera : 0;
}
void ReadCamera(Camera& c) {
    const Address p = PlayersCamera();
    if (!p) return;
    memcpy(c.view, (void*)p, 64), memcpy(c.proj, (void*)(p + sdk::rt::SceneCamera_projection), 64), memcpy(c.vp, (void*)(p + sdk::rt::Galaxy_vpOffset), 64);
    memcpy(c.inv_view, (void*)(p + sdk::rt::SceneCamera_inverseView), 64), memcpy(c.position, (void*)(p + sdk::rt::FlightCamera_position), 12);
    c.system = At<int>(p, sdk::rt::SceneCamera_system);
    c.good = true;
}

// ---------------------------------------------------------------- what the engine presents with

class Chain final : public IDXGISwapChain1 {
public:
    IDXGISwapChain1* real = nullptr;
    Count count;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDXGIObject) || id == __uuidof(IDXGIDeviceSubObject) || id == __uuidof(IDXGISwapChain) || id == __uuidof(IDXGISwapChain1)) return *out = this, AddRef(), S_OK;
        return real->QueryInterface(id, out);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return count.Add(); }
    ULONG STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID g, UINT n, const void* p) override { return real->SetPrivateData(g, n, p); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID g, const IUnknown* p) override { return real->SetPrivateDataInterface(g, p); }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID g, UINT* n, void* p) override { return real->GetPrivateData(g, n, p); }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID id, void** p) override { return real->GetParent(id, p); }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID id, void** p) override { return real->GetDevice(id, p); }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT i, REFIID id, void** p) override { return real->GetBuffer(i, id, p); }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL* b, IDXGIOutput** o) override { return real->GetFullscreenState(b, o); }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC* d) override { return real->GetDesc(d); }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput** o) override { return real->GetContainingOutput(o); }
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS* s) override { return real->GetFrameStatistics(s); }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT* n) override { return real->GetLastPresentCount(n); }
    HRESULT STDMETHODCALLTYPE Present(UINT interval, UINT flags) override;
    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL b, IDXGIOutput* o) override;
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags) override;
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC* d) override;
    HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_SWAP_CHAIN_DESC1* d) override { return real->GetDesc1(d); }
    HRESULT STDMETHODCALLTYPE GetFullscreenDesc(DXGI_SWAP_CHAIN_FULLSCREEN_DESC* d) override { return real->GetFullscreenDesc(d); }
    HRESULT STDMETHODCALLTYPE GetHwnd(HWND* w) override { return real->GetHwnd(w); }
    HRESULT STDMETHODCALLTYPE GetCoreWindow(REFIID id, void** p) override { return real->GetCoreWindow(id, p); }
    HRESULT STDMETHODCALLTYPE Present1(UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* p) override;
    BOOL STDMETHODCALLTYPE IsTemporaryMonoSupported() override { return real->IsTemporaryMonoSupported(); }
    HRESULT STDMETHODCALLTYPE GetRestrictToOutput(IDXGIOutput** o) override { return real->GetRestrictToOutput(o); }
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(const DXGI_RGBA* c) override { return real->SetBackgroundColor(c); }
    HRESULT STDMETHODCALLTYPE GetBackgroundColor(DXGI_RGBA* c) override { return real->GetBackgroundColor(c); }
    HRESULT STDMETHODCALLTYPE SetRotation(DXGI_MODE_ROTATION r) override { return real->SetRotation(r); }
    HRESULT STDMETHODCALLTYPE GetRotation(DXGI_MODE_ROTATION* r) override { return real->GetRotation(r); }
};
Chain* g_chain = nullptr;        // as the recorder: made once, never destroyed
Recorder* g_recorder = nullptr;
icons::Index g_icons;
Address pendingIcons = 0; // game thread only; never a member of Tape
float iconWidth = 0, iconHeight = 0;

// ImGui initializes from renderer->immediate, not the per-context
// wrapper that the scene recorder takes over. Never patch a COM table.
using BackendCall = void (*)();
using GetPointer = Address (*)();
BackendCall backendInit{}, backendShutdown{};
imgui::Draw backendDraw{};
Address imguiBase{};
bool imguiReady{};
std::atomic<unsigned> uiCalls{};

imgui::Context** BackendSlot() noexcept {
    __try {
        if (!reinterpret_cast<GetPointer>(imguiBase + sdk::fn::ImGui_current)()) return nullptr;
        const auto io = reinterpret_cast<GetPointer>(imguiBase + sdk::fn::ImGui_io)();
        if (!io || At<Address>(io, sdk::rt::ImGui_name) != imguiBase + sdk::rt::ImGui_dx11Name) return nullptr;
        const auto bd = At<Address>(io, sdk::rt::ImGui_backend);
        if (!bd || At<void*>(bd, sdk::rt::ImGui_device) != g_renderer.device) return nullptr;
        return reinterpret_cast<imgui::Context**>(bd + sdk::rt::ImGui_context);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool ImGuiOwner() noexcept {
    return g_recorder && g_recorder->owner == GetCurrentThreadId();
}
void OnImGuiInit() {
    if (Recording() && !ImGuiOwner()) return Fail("ImGui initialization outside the recording thread");
    backendInit();
    if (!Recording() || !ImGuiOwner()) return;
    ++gpu_trace::imgui.startedInside;
    imgui::Normalize(BackendSlot(), *g_recorder);
}
void OnImGuiShutdown() {
    if (Recording() && !ImGuiOwner()) return Fail("ImGui shutdown outside the recording thread");
    if (ImGuiOwner()) {
        imgui::Restore(); // also invalidate a live borrow before the backend is freed
        imgui::Normalize(BackendSlot(), *g_recorder);
    }
    backendShutdown();
}
void OnImGuiDraw(void* data) {
    auto& totals = gpu_trace::imgui;
    ++totals.frames;
    if (!Recording()) return backendDraw(data);
    if (!ImGuiOwner() || !g_recorder->tape) return Fail("ImGui draw outside its recording scope");
    if (imgui::inside) return backendDraw(data);
    auto** slot = BackendSlot();
    auto& r = *g_recorder;
    imgui::Normalize(slot, r);
    if (!slot || *slot != r.real || r.foreign.load()) {
        // Never guess a backend layout. Lend the context for this call;
        // Fail hands it back to the game at the next safe point.
        Fail("unrecognized ImGui DX11 context");
        ++r.tape->direct;
        g_renderer.Sync();
        __try { backendDraw(data); }
        __finally { g_renderer.SyncDone(); }
        return;
    }
    ++totals.swapped;
    totals.draws.fetch_add(imgui::Invoke(slot, r, backendDraw, data), std::memory_order_relaxed);
}

// Non-resident builds must not free trampolines with a backend call
// still in flight. There is no per-frame call while ImGui is inactive.
void InitEntry() {
    ++uiCalls;
    __try { OnImGuiInit(); }
    __finally { --uiCalls; }
}
void ShutdownEntry() {
    ++uiCalls;
    __try { OnImGuiShutdown(); }
    __finally { --uiCalls; }
}
void DrawEntry(void* data) {
    ++uiCalls;
    __try { OnImGuiDraw(data); }
    __finally { --uiCalls; }
}

bool UiCode(Address rva, size_t n, uint32_t expected) noexcept {
    __try {
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(imguiBase);
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(imguiBase + dos->e_lfanew);
        const auto size = nt->OptionalHeader.SizeOfImage;
        if (nt->FileHeader.TimeDateStamp != sdk::kExeTimestamp || !n || !rva || rva>=size || n>size-rva) return false;
        uint32_t h = 2166136261u;
        auto* b = reinterpret_cast<const uint8_t*>(imguiBase+rva);
        for (size_t i=0; i<n; ++i) h = (h ^ b[i])*16777619u;
        return h == expected;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template<class T>
bool UiHook(Address rva, T entry, T& original) {
    auto* p = reinterpret_cast<void*>(imguiBase+rva);
    return MH_CreateHook(p, reinterpret_cast<void*>(entry), reinterpret_cast<void**>(&original)) == MH_OK &&
           EnableHook(p) == MH_OK;
}


void NewTape() {
    Tape* t = g_renderer.Take();
    t->serial = ++g_frames;
    t->cmds.reserve(4096);
    g_recorder->tape = t;
    g_recorder->screenView = nullptr;
    pendingIcons = 0;
    t->icons.revision = iconRevision.load();
    gpu_trace::Step(gpu_trace::Track::Submit, "record.start", 0, t->serial);
    g_recorder->WriteState();   // names, and so holds, what is still bound from the frame before
}
// Writes the engine's own pointer back where ours still stands. The memory is the renderer's: when the engine gives that up
// it lets go of our object first (Gone), so it is there; should it ever not be, that must not end the game.
void Back(Address slot, void* ours, void* its) {
    __try { if (At<void*>(slot) == ours) At<void*>(slot) = its; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool InPlace() {
    __try { return At<void*>(g_slot_context) == (ID3D11DeviceContext*)g_recorder && At<void*>(g_slot_chain) == (IDXGISwapChain*)g_chain; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The engine never tells DXGI to leave Alt+Enter alone (IDXGIFactory::MakeWindowAssociation), so DXGI switches to exclusive full
// screen by itself while the window's thread takes the key from its queue. A thread that presents in the meantime can bring
// both to a stop: the engine has its display back before DXGI sees the key.
void Off(const char* why);
HHOOK g_keys = nullptr;
// Discrete input can request a change of view. In a running tick the
// camera often changes only *inside* the next allowed RenderFrame. Do
// not wait for the old view's idle source timer before processing it.
bool sourceDue = false;
LRESULT CALLBACK Keys(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && recording) {
        const MSG& m = *(const MSG*)l;
        if (w == PM_REMOVE && m.hwnd == g_window &&
            ((m.message == WM_KEYDOWN && !(m.lParam & (1u << 30))) ||
             m.message == WM_LBUTTONDOWN || m.message == WM_LBUTTONUP)) {
            sourceDue = true;
            render::Forget();
        }
        if (m.message == WM_SYSKEYDOWN && m.lParam & 1 << 29 && (m.wParam == VK_RETURN || fault::On(fault::kAltKey) && m.wParam == VK_F24) && GetCurrentThreadId() == g_recorder->owner) Off("Alt+Enter");
    }
    return CallNextHookEx(nullptr, code, w, l);
}
void Off(const char* why) {
    if (!recording || !g_recorder->mapped.empty()) return;   // in the middle of something: next time
    imgui::Restore();
    if (imguiReady && ImGuiOwner()) imgui::Normalize(BackendSlot(), *g_recorder);
    Tape* t = g_recorder->tape;
    gpu_trace::Step("scene.off", 0, t->serial);
    Tape rest;   // the engine goes on where the recording ends; written first, while the frame still holds what it names
    g_recorder->tape = &rest;
    g_recorder->WriteState();
    g_recorder->tape = nullptr;
    recording = false;
    Back(g_slot_context, (ID3D11DeviceContext*)g_recorder, (ID3D11DeviceContext*)g_renderer.real);
    Back(g_slot_chain, (IDXGISwapChain*)g_chain, g_renderer.chain);
    if (g_keys) UnhookWindowsHookEx(g_keys), g_keys = nullptr;
    g_game = 0, g_window = nullptr, render::Forget();
    g_renderer.Submit(t);
    g_renderer.End();
    device_trace::Stop();
#ifdef PERF_TEST_FAULTS
    gpu_watch::Stop();
#endif
    gpu_trace::Step(gpu_trace::Track::Device, "main.restore", 0, rest.cmds.size());
    g_renderer.Play(rest, 0, rest.cmds.size(), kFirst);
    g_threads->SetMultithreadProtected(g_threads_before);
    g_renderer.chain1->Release(), g_renderer.chain1 = nullptr;
    ++shaderEpoch;
    galaxy::AfterScene();
    gpu_trace::Memory("scene.leave", g_renderer.device);
    Stopped();
    if (why) Log("scene_thread: the engine draws again (%s)", why);
}
bool Refuse(const char* what, HRESULT hr = E_NOINTERFACE) {
    if (retry::DeviceLost(hr)) gpu_trace::Lost(gpu_trace::Role::Scene, what, hr);
    if (!retry::Permanent(hr)) return Suspend(what, hr), false;
    static bool told = false;
    if (!told) told = true, Log("scene_thread: unavailable, %s", what);
    g_failed = true;
    state::systemDisplay.Fail(retry::DeviceLost(hr) ? "device lost" : what);
    return false;
}
// Our two objects take the places of the engine's context and swap chain, for as long as a system is in view.
bool Attach(DXGI_SWAP_CHAIN_DESC& desc) {
    const Address idler = At<Address>(g_base, sdk::glob::g_CurrentInGameIdler);
    const Address graphics = At<Address>(idler, sdk::rt::CGameIdler_graphics), renderer = graphics ? At<Address>(graphics, sdk::rt::CGraphics_renderer) : 0;
    const Address context = renderer ? At<Address>(renderer, sdk::rt::Galaxy_contexts) : 0;
    if (!context) return false;
    auto* chain = At<IDXGISwapChain*>(renderer, sdk::rt::Galaxy_swapChain);
    auto* d3d = At<ID3D11DeviceContext*>(context, sdk::rt::Galaxy_contextAt);
    if (At<int>(renderer, sdk::rt::Galaxy_contextCount) != 1 || !chain || !d3d) return Refuse("the renderer has not one context and one swap chain");
    HRESULT status = chain->GetDesc(&desc);
    if (FAILED(status)) {
        const auto now = GetTickCount64();
        g_view.Later(now);
        if (g_retry.Ready(now)) Suspend("cannot find the window", status);
        return false;
    }
    status = g_view.Check(g_retry, GetTickCount64(), desc.OutputWindow, chain);
    if (status != S_OK) {
        if (status == DXGI_STATUS_OCCLUDED) PauseWindow(false);
        else if (FAILED(status)) Suspend("cannot test visibility", status);
        return false;
    }
    if (Short()) return Suspend("the system is short of memory"), false;
    if (d3d != g_renderer.real) {
        ID3D11DeviceContext1* one = nullptr;
        ID3D11Multithread* threads = nullptr;
        HRESULT hr = d3d->QueryInterface(IID_PPV_ARGS(&one));
        if (FAILED(hr)) return Refuse("no Direct3D 11.1", hr);
        ID3D11Device* device = nullptr;
        one->GetDevice(&device), device->Release();
        if (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) return one->Release(), Refuse("the device is for one thread only");
        if (FAILED(hr = d3d->QueryInterface(IID_PPV_ARGS(&threads)))) return one->Release(), Refuse("the device is for one thread only", hr);
        if (!g_recorder) {
            try {
                auto recorder = std::make_unique<Recorder>(one, &g_renderer);
                g_chain = new Chain;
                g_renderer.recorder = g_recorder = recorder.release();
            } catch (const std::bad_alloc&) {
                threads->Release();
                one->Release();
                return Suspend("cannot allocate scene wrappers"), false;
            }
        }
        if (g_threads) g_threads->Release();
        if (g_renderer.real) g_renderer.real->Release();
        g_threads = threads, g_renderer.real = one, g_renderer.device = device;
        gpu_trace::SetDevice(gpu_trace::Role::Scene, device);
        g_recorder->real = one;
    }
    g_renderer.chain = chain;
    g_slot_context = context + sdk::rt::Galaxy_contextAt, g_slot_chain = renderer + sdk::rt::Galaxy_swapChain;
    return true;
}
void On() {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (!imguiReady) return void(Refuse("ImGui hook or layout unavailable"));
    if (!Attach(desc)) return;
    BOOL exclusive = FALSE;   // there the window's thread and the presenting one can wait for each other
    HRESULT hr = g_renderer.chain->GetFullscreenState(&exclusive, nullptr);
    if (FAILED(hr)) return Suspend("cannot check full screen", hr);
    if (exclusive) {
        static bool told = false;
        if (!told) told = true, Log("scene_thread: exclusive full screen, the engine draws");
        return;
    }
    if (Pressure(true)) return Suspend("local VRAM pressure");
    const DWORD window = GetWindowThreadProcessId(desc.OutputWindow, nullptr);
    if (!window) return Suspend("cannot find the window");
    if (window != GetCurrentThreadId()) return void(Refuse("the window belongs to another thread"));
    g_view.Starting(GetTickCount64());
    if (FAILED(hr = g_renderer.chain->QueryInterface(IID_PPV_ARGS(&g_renderer.chain1)))) return void(Refuse("the swap chain has no Present1", hr));
    g_keys = SetWindowsHookExW(WH_GETMESSAGE, &Keys, nullptr, window);
    if (!g_keys) {
        hr = HRESULT_FROM_WIN32(GetLastError());
        g_renderer.chain1->Release(), g_renderer.chain1 = nullptr;
        return Suspend("cannot guard Alt+Enter", hr);
    }
    if (!galaxy::BeforeScene()) {
        UnhookWindowsHookEx(g_keys);
        g_keys = nullptr;
        g_renderer.chain1->Release(), g_renderer.chain1 = nullptr;
        return Suspend("another thread owns map capture");
    }
    ++shaderEpoch;
    g_chain->real = g_renderer.chain1;
    g_window = desc.OutputWindow;
    sourceDue = false;
    g_game = At<Address>(g_base, sdk::glob::g_CurrentInGameIdler);
    g_threads_before = g_threads->SetMultithreadProtected(TRUE);
    gpu_trace::Step("scene.on");
    gpu_trace::Step(gpu_trace::Track::Device, "main.read.state");
    g_recorder->ReadState();
    g_recorder->owner = GetCurrentThreadId();
    g_recorder->screen = nullptr;
    // Acquire identity while we still own the chain exclusively. Failure
    // disables only the icons for this activation. Never retry from a draw.
    ID3D11Texture2D* surface = nullptr;
    if (SUCCEEDED(g_renderer.chain->GetBuffer(0, IID_PPV_ARGS(&surface))) && surface) {
        D3D11_TEXTURE2D_DESC size{};
        surface->GetDesc(&size);
        iconWidth = float(size.Width);
        iconHeight = float(size.Height);
        g_recorder->screen = surface;
        surface->Release();
    }
    g_recorder->foreign = false;
    g_recorder->added.clear();
    g_reads = 0, g_exclusive = false;
    g_seen = g_shown.load(std::memory_order_relaxed);
    // Nothing has reached the engine slots at this point. On startup
    // failure discard only unpublished work; never use this for a live tape.
    auto cancel = [] {
        recording = false;
        device_trace::Stop();
#ifdef PERF_TEST_FAULTS
        gpu_watch::Stop();
#endif
        g_recorder->tape = nullptr;
        g_renderer.Discard();
        UnhookWindowsHookEx(g_keys);
        g_keys = nullptr;
        g_game = 0;
        g_window = nullptr;
        g_threads->SetMultithreadProtected(g_threads_before);
        g_renderer.chain1->Release();
        g_renderer.chain1 = nullptr;
        galaxy::AfterScene();
        Suspend("cannot allocate the scene recorder or start its thread");
    };
    if (!g_renderer.WakeReady()) return cancel();
#ifdef PERF_TEST_FAULTS
    gpu_watch::Start(g_renderer.real, &g_renderer.depth);
#endif
    // A loader may have fetched a method address before Stop. Only a
    // process-lifetime build may publish a forwarding table to such callers.
    const bool traced = name_ids::wide::Retained() &&
        !(g_renderer.device->GetCreationFlags() & D3D11_CREATE_DEVICE_DEBUG) &&
        device_trace::Start(g_renderer.device);
    gpu_trace::Step(traced ? "device.trace.active" : "device.trace.unavailable");
    recording = true;
    try {
        NewTape();
        g_renderer.Start();
    } catch (const std::bad_alloc&) {
        return cancel();
    } catch (const std::system_error&) {
        return cancel();
    }
    At<void*>(g_slot_context) = (ID3D11DeviceContext*)g_recorder, At<void*>(g_slot_chain) = (IDXGISwapChain*)g_chain;
    gpu_trace::Memory("scene.enter", g_renderer.device);
    if (!traced && serializeCreates.load()) Log("scene_create_serial: inactive; no device observer");
    if (!g_entered++) Log("scene_thread: the inside of systems is drawn on its own thread");
}

// The engine lets go of its context or its swap chain: the thread ends first, and the engine's reference is given up as it would be.
void Renderer::Gone() { Off("it closes its display"); }
ULONG Chain::Release() {
    if (!count.Last()) return (ULONG)(1 + count.more);
    IDXGISwapChain* its = g_renderer.chain;
    Off("it closes its display");
    return its->Release();
}
HRESULT Chain::Present1(UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    return !recording || GetCurrentThreadId() != g_recorder->owner ? real->Present1(interval, flags, p) : Present(interval, flags);
}
HRESULT Chain::Present(UINT interval, UINT flags) {
    if (!recording || GetCurrentThreadId() != g_recorder->owner) return g_renderer.chain->Present(interval, flags);
    g_renderer.Tell(true);   // for the frame before, if it could not be done yet
    if (!recording) return S_OK;   // a hook ended it
    Tape* t = g_recorder->tape;
    if (!(flags & DXGI_PRESENT_TEST)) sourceDue = false;
    ReadCamera(t->camera);
    if ((t->icons.revision & 1) || t->icons.revision != iconRevision.load()) t->icons.bad = true;
    t->present = !(flags & DXGI_PRESENT_TEST), t->vsync = interval != 0;
    float most = 0;
    for (int i = 0; i < 16; ++i) most = std::max(most, std::abs(t->camera.view[i] - g_last_view[i]) / std::max(1.f, std::abs(t->camera.view[i])));
    memcpy(g_last_view, t->camera.view, 64);
    if (most > 1e-5f) g_moving_until = GetTickCount64() + kMovingMs;
    g_reads = t->direct > kReads ? g_reads + 1 : 0;
    if (g_reads > kReadFrames) Fail("something reads back from the graphics card all the time");
    if (retry::Hidden(g_window)) Suspend(kInvisible);
    else if (Short()) Suspend("the system is short of memory");
    else if (Pressure(false)) Suspend("local VRAM pressure");
    BOOL exclusive = FALSE;
    const HRESULT hr = real->GetFullscreenState(&exclusive, nullptr);
    if (FAILED(hr)) Suspend("cannot check full screen", hr);
    else if (exclusive) g_exclusive = true;
    g_renderer.Submit(t);
    NewTape();
    g_renderer.Owe();
    g_renderer.Tell(false);
    return S_OK;
}
HRESULT Chain::SetFullscreenState(BOOL b, IDXGIOutput* o) { Off("full screen"); return g_renderer.chain->SetFullscreenState(b, o); }
HRESULT Chain::ResizeBuffers(UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags) { Off("size"); return g_renderer.chain->ResizeBuffers(n, w, h, f, flags); }
HRESULT Chain::ResizeTarget(const DXGI_MODE_DESC* d) { Off("size"); return g_renderer.chain->ResizeTarget(d); }
}  // namespace

void InstallImGui(uintptr_t base) {
    imguiBase = base;
    imguiReady =
        UiCode(sdk::fn::ImGui_init, sdk::rt::ImGui_init_bytes, sdk::rt::ImGui_init_fingerprint) &&
        UiCode(sdk::fn::ImGui_shutdown, sdk::rt::ImGui_shutdown_bytes, sdk::rt::ImGui_shutdown_fingerprint) &&
        UiCode(sdk::fn::ImGui_draw, sdk::rt::ImGui_draw_bytes, sdk::rt::ImGui_draw_fingerprint) &&
        UiCode(sdk::fn::ImGui_current, sdk::rt::ImGui_current_bytes, sdk::rt::ImGui_current_fingerprint) &&
        UiCode(sdk::fn::ImGui_io, sdk::rt::ImGui_io_bytes, sdk::rt::ImGui_io_fingerprint) &&
        UiHook(sdk::fn::ImGui_init, InitEntry, backendInit) &&
        UiHook(sdk::fn::ImGui_shutdown, ShutdownEntry, backendShutdown) &&
        UiHook(sdk::fn::ImGui_draw, DrawEntry, backendDraw);
    if (!imguiReady) Log("scene_thread: cannot verify or install ImGui redirection, keeping native rendering");
}

void Configure(uintptr_t base, bool on, bool idle, int hz, bool serialize) {
    serializeCreates.store(on && serialize, std::memory_order_relaxed);
    if (!on) g_reset = true;   // reset both kinds of stop on the game thread, after Off
    g_hz = hz, pause_idle = idle, g_base = base, g_on = on;
}
bool Wanted() { return g_on.load(std::memory_order_relaxed); }
void* Real(void* p) {
    if (!g_recorder) return p;
    if (p == (void*)(ID3D11DeviceContext*)g_recorder) return (ID3D11DeviceContext*)g_renderer.real;
    if (p == (void*)(IDXGISwapChain*)g_chain) return g_renderer.chain;
    return p;
}

void OnAppUpdate() {
    const bool on = g_on.load(std::memory_order_relaxed);
    if (g_drain) { Off("unload"); g_drained = !recording; return; }
    if (g_reset.load(std::memory_order_relaxed) && !recording && g_reset.exchange(false)) {
        g_failed = false;
        g_retry.Reset();
        state::systemDisplay.Reset();
        g_view.Reset();
        g_delay = 0, g_reason = nullptr;
    }
    if (!on && !recording) return;
    const Address camera = PlayersCamera();
    const bool inside = camera && At<Address>(g_base, sdk::glob::g_CurrentGameState) && At<int>(camera, sdk::rt::SceneCamera_system) != -1;
    if (recording) {
#ifdef PERF_TEST_FAULTS
        if (fault::On(fault::kForeign)) std::thread([] { g_recorder->SetPredication(nullptr, FALSE); }).join();
#endif
        if (g_recorder->foreign) Fail("another thread uses the engine's context");
        const char* why = !on || g_reset ? "option" : At<Address>(g_base, sdk::glob::g_CurrentInGameIdler) != g_game ? "another game" : g_exclusive ? "exclusive full screen" : !InPlace() ? "it has another display" : nullptr;
        const bool leave = why || g_failed || g_pending || !inside;
        g_renderer.Tell(leave);
        if (leave) Off(why);
        else if ((g_view.First() || g_retry.Delay()) && recording) Progress();
    } else if (inside && !g_failed && g_view.PollDue(GetTickCount64())) {
        On();
        if (!recording) Stopped();
    }
}
bool Drain() {
    g_drain = true;
    if (!g_base) g_drained = true;
    for (int i = 0; i < 300 && !g_drained; ++i) Sleep(10);
    if (!g_drained) return false;
    gpu_trace::SetDevice(gpu_trace::Role::Scene, nullptr);
    const auto disable = [](Address rva) {
        const auto rc = MH_DisableHook(reinterpret_cast<void*>(imguiBase+rva));
        return rc == MH_OK || rc == MH_ERROR_DISABLED;
    };
    if ((backendInit && !disable(sdk::fn::ImGui_init)) ||
        (backendDraw && !disable(sdk::fn::ImGui_draw)) ||
        (backendShutdown && !disable(sdk::fn::ImGui_shutdown))) return false;
    for (int i=0; i<300 && uiCalls.load(); ++i) Sleep(10);
    return uiCalls.load() == 0;
}
void Rewritten(unsigned& last, bool exhaust, void* shader) noexcept {
    if (last == shaderEpoch) return;
    last = shaderEpoch;
    const auto kind = exhaust ? 2u : 1u;
    if (recording && GetCurrentThreadId() == g_recorder->owner && g_recorder->tape) {
        auto& cmds = g_recorder->tape->cmds;
        if (!cmds.empty() && cmds.back().op == kShader && cmds.back().p == shader) {
            cmds.back().a = kind; // unused for kShader; trace the bind at actual playback
            return;
        }
    }
    gpu_trace::Step(gpu_trace::Track::Shader, exhaust ? "shader.exhaust.direct" : "shader.mesh.direct");
}
bool BeginColumns() noexcept {
    if (!recording || GetCurrentThreadId() != g_recorder->owner || !g_recorder->tape) return false;
    g_icons.columns.Begin();
    return true;
}
void Column(uintptr_t sorted) noexcept {
    if (sorted) g_icons.columns.Add(sorted);
    else g_icons.columns.failed = true;
}
void IconRoots(uintptr_t manager) noexcept {
    if (!recording || GetCurrentThreadId() != g_recorder->owner || !g_recorder->tape) return;
    if (!g_recorder->screen) return;
    // PostCameraUpdate runs even when a main-loop pass will not render.
    // Just keep its most recent manager, not a traversal per opportunity.
    pendingIcons = manager;
}
uint16_t IconGroup(uintptr_t object) noexcept {
    if (!recording || GetCurrentThreadId() != g_recorder->owner || !g_recorder->tape) return 0;
    auto& t = *g_recorder->tape;
    if (pendingIcons) {
        // First real UI primitive of this source. The borrowed manager belongs
        // to this game; don't follow it across teardown or a second layout.
        const auto manager = pendingIcons;
        pendingIcons = 0;
        if (At<Address>(g_base, sdk::glob::g_CurrentInGameIdler) != g_game || t.icons.tagged)
            t.icons.bad = true;
        else {
            t.icons.w = iconWidth;
            t.icons.h = iconHeight;
            g_icons.Capture(g_base, manager, t);
        }
    }
    return g_icons.Find(object, t);
}
bool PlayerCamera(void* camera) {
    const Address p = PlayersCamera(), c = (Address)camera;
    const auto same = [&](ptrdiff_t at, size_t n) { return !memcmp((void*)(c + at), (void*)(p + at), n); };
    return p && (c == p || same(sdk::rt::FlightCamera_position, 12) && same(sdk::rt::Galaxy_vpOffset, 64));
}
uint64_t Frame() { return recording && g_recorder->tape ? g_recorder->tape->serial : 0; }
static Cmd* LastWrite(void* data) {   // the command of the Map that gave `data`
    if (!recording || !g_recorder->tape || g_recorder->tape->cmds.empty() || GetCurrentThreadId() != g_recorder->owner) return nullptr;
    Cmd& c = g_recorder->tape->cmds.back();
    return c.op == kWrite && c.q == data ? &c : nullptr;
}
void Used(void* data, size_t bytes) {
    Cmd* c = LastWrite(data);
    if (!c || bytes >= c->a || g_recorder->added.count((ID3D11Resource*)c->p)) return;
    const uint32_t n = (uint32_t)std::max<size_t>(bytes, 16);
    g_recorder->tape->memory.Shrink(data, c->a, n), c->a = n;
}
void Strip(void* data, uint64_t key, int start, int n) {
    Cmd* c = LastWrite(data);
    if (!c) return;
    Tape& t = *g_recorder->tape;
    if (!(c->stage & kBodiesIn)) c->stage |= kBodiesIn, c->e = (uint32_t)t.bodies.size(), t.bodies.push_back({data, (int)t.pieces.size(), 0, nullptr, kStrips});
    t.pieces.push_back({key, start, n}), ++t.bodies.back().stride;
}
uint64_t* Keys(void* data, int n, int stride, Kind kind) {
    Used(data, (size_t)n * stride);
    Cmd* c = LastWrite(data);
    if (!c) return nullptr;
    Tape& t = *g_recorder->tape;
    c->stage |= kBodiesIn, c->e = (uint32_t)t.bodies.size();
    auto* keys = (uint64_t*)t.memory.Get((size_t)n * 8);
    t.bodies.push_back({data, n, stride, keys, kind});
    return keys;
}
}  // namespace perf::scene
namespace perf::device_trace {
bool EnterCreate(const void* caller) noexcept {
    if (!scene::serializeCreates.load(std::memory_order_relaxed) ||
        !scene::recording.load(std::memory_order_acquire) ||
        GetCurrentThreadId() != scene::g_recorder->owner) return false;
    // No loader lock, and in particular no picture lock beneath D3D's
    // internal locks if the runtime re-enters a public method.
    MEMORY_BASIC_INFORMATION site{}, here{};
    if (!VirtualQuery(caller, &site, sizeof site) || site.Type != MEM_IMAGE) return false;
    if (site.AllocationBase != reinterpret_cast<void*>(scene::g_base) &&
        (!VirtualQuery(&scene::g_base, &here, sizeof here) || site.AllocationBase != here.AllocationBase))
        return false;
    return scene::g_renderer.enterCreate();
}
void LeaveCreate() noexcept { scene::g_renderer.leaveCreate(); }
} // namespace perf::device_trace
namespace perf::fleet {
using namespace scene;
static Tape* Now() { return recording && g_recorder->tape ? g_recorder->tape : nullptr; }
void Carry(Frame* f) {
    Tape* t = Now();
    if (!t || t->crafts == f) return;
    f->refs.fetch_add(1);
    if (t->crafts) t->crafts->refs.fetch_sub(1);
    t->crafts = f;
}
void See(const Look& look) { if (Tape* t = Now()) t->looks[look.view & 7] = look; }
void Hulls(int view, int cls, int level, int stages, uint32_t indices, bool instanced) {
    Tape* t = Now();
    if (!t) return;
    g_recorder->Put(kCraftHulls).a = (uint32_t)t->craft_draws.size();
    t->craft_draws.push_back({view & 7, cls, level, stages, indices, instanced});
}
void Records(void* buffer, int view, const std::vector<int>& first, int room, uint32_t bytes) {
    Tape* t = Now();
    if (!t) return;
    Cmd& c = g_recorder->Put(kCraftRecords);
    c.b = bytes;
    c.a = (uint32_t)t->flame_sets.size(), c.p = g_recorder->Keep((ID3D11Buffer*)buffer);
    t->flame_sets.push_back({view & 7, first, room});
}
void FlameDraw(int view, int set, uint32_t indices) {
    Tape* t = Now();
    if (!t) return;
    Cmd& c = g_recorder->Put(kCraftFlames);
    c.a = indices, c.b = (uint32_t)view, c.c = (uint32_t)set;
}
void Trails() { if (Now()) g_recorder->Put(kCraftTrails); }
}  // namespace perf::fleet
namespace perf::scene {
bool Leaving() noexcept {
    // Inspect the live idler, never a saved camera from the previous game.
    // Called by the engine thread only, while it still owns the recorder.
    const auto idler = At<Address>(g_base, sdk::glob::g_CurrentInGameIdler);
    return !idler || idler != g_game ||
           At<int>(idler + sdk::rt::CInGameIdler_camera, sdk::rt::SceneCamera_system) == -1;
}
// The first message can be removed *inside* the frame which is to
// process it. Wake on the existing input timestamp, not a second pump.
// The 600 ms moving window absorbs subsequent samples of the same input.
static constexpr bool WakeOnInput(int hz, ULONGLONG now, ULONGLONG movingUntil, DWORD age) noexcept {
    return hz < kMovingHz && now >= movingUntil && age < 100; // at most one idle 10 Hz period
}
static_assert(WakeOnInput(10, 600, 600, 0) && WakeOnInput(20, 600, 0, 99));
static_assert(!WakeOnInput(10, 600, 601, 0) && !WakeOnInput(10, 600, 0, 100));
static_assert(!WakeOnInput(kMovingHz, 600, 0, 0) && !WakeOnInput(60, 600, 0, 0));

int EffectiveRate(int native) noexcept {
    if (!recording.load(std::memory_order_relaxed) || sourceDue || Leaving()) return native;
    const int hz = g_hz.load(std::memory_order_relaxed);
    const ULONGLONG t = GetTickCount64();
    static ULONGLONG asked = 0;
    if (t != asked) {
        asked = t;
        DWORD pid = 0;
        LASTINPUTINFO last{sizeof last};
        const HWND w = GetForegroundWindow();
        if (w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId() && GetLastInputInfo(&last)) {
            const DWORD age = DWORD(t) - last.dwTime;
            if (age < kMovingMs) {
                const bool wake = WakeOnInput(hz, t, g_moving_until, age);
                g_moving_until = std::max(g_moving_until, t + kMovingMs - age);
                if (wake) {
                    sourceDue = true;  // through the next real Present, including the second rate check
                    return native;
                }
            }
        }
    }
    return t < g_moving_until ? std::max(hz, kMovingHz) : hz;
}
std::string Stats() {
    char b[512];
    snprintf(b, sizeof b, "scene_thread=%d(recording=%d systems=%d frames=%llu shown=%llu direct=%llu failed=%d told=%llu late=%llu/%.1fms retry=%u) append(cross=%llu split=%llu early=%llu) imgui(frames=%llu draws=%llu swapped=%llu started_inside=%llu)", (int)g_on.load(), (int)recording.load(), g_entered, (unsigned long long)g_frames,
             (unsigned long long)g_shown.load(), (unsigned long long)g_direct, (int)g_failed.load(), (unsigned long long)g_renderer.told_n, (unsigned long long)g_renderer.waited_n, g_renderer.waited * 1000, g_failed ? 0u : g_delay.load(),
             (unsigned long long)gpu_trace::appendCross.total.load(std::memory_order_relaxed),
             (unsigned long long)gpu_trace::appendSplit.total.load(std::memory_order_relaxed),
             (unsigned long long)gpu_trace::appendEarly.total.load(std::memory_order_relaxed),
             (unsigned long long)gpu_trace::imgui.frames.load(std::memory_order_relaxed),
             (unsigned long long)gpu_trace::imgui.draws.load(std::memory_order_relaxed),
             (unsigned long long)gpu_trace::imgui.swapped.load(std::memory_order_relaxed),
             (unsigned long long)gpu_trace::imgui.startedInside.load(std::memory_order_relaxed));
    return b;
}
}  // namespace perf::scene
