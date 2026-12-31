#include "perf_gpu_trace.hpp"
#include "perf_gpu_handoff.hpp"
#include "perf_fault.hpp"
#include "perf_galaxy.hpp"
#include "perf_tweaks.hpp"
#include "perf_scene.hpp"
#include "perf_retry.hpp"
#include "perf_state.hpp"
#include <system_error>
#include "galaxy/capture.hpp"
#include "galaxy/world.hpp"
#include "galaxy/pins.hpp"
#include "galaxy/engine.hpp"
#include "galaxy/pose.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <intrin.h>
#include <new>
#include <vector>

namespace perf::galaxy {
namespace {
using engine::Read;
using U = uint32_t;
constexpr int MaxRoots = (AW / CX) * (AH / CY);
constexpr int PageSize = 32;
constexpr int MaxObjects = 40000;
enum Reason : int {
    NotMap = 1,
    WorldFailed = 2,
    BadOrder = 4,
    UnknownIcon = 8,
    Layout = 16,
    Full = 32,
    UnsafeUi = 128,
    NoPose = 256,
    Duplicate = 512,
    BadPosition = 1024,
    Device = 2048,
    InvalidGraph = 4096,
    Window = 32768,
    WrongState = 131072
};
Address image;
std::atomic<DWORD> owner{};
ContextGate gate;
std::atomic<bool> live{};
thread_local bool observing = false;

// Source frames cost the simulation's thread several ms each, and between two of them the display fills in. So while
// nobody touches the map the configured rate may be low (10 Hz); while the player does something, or the camera is
// still moving, it is at least kMovingHz: the time between two source frames is also the lag of the camera.
constexpr ULONGLONG kRestMs = 600;
ULONGLONG movingUntil{}, inputChecked{};
float lastView[16]{};
// Once per finished source frame: has the map's camera moved?
void Watch(const float* view) noexcept {
    float most = 0;
    for (int i = 0; i < 16; ++i)
        most = std::max(most, std::abs(view[i] - lastView[i]) / std::max(1.f, std::abs(view[i])));
    std::memcpy(lastView, view, sizeof lastView);
    if (most > 1e-5f)
        movingUntil = GetTickCount64() + kRestMs;
}
int CurrentRate(HWND window) noexcept {
    const int hz = RequestedRate();
    if (hz >= kMovingHz)
        return hz;
    const auto tick = GetTickCount64();
    if (tick != inputChecked) {  // the refresh test asks many times per millisecond
        inputChecked = tick;
        // Only the time of the last input is read, and it counts only while the game has the focus.
        LASTINPUTINFO last{sizeof last};
        if (GetForegroundWindow() == window && GetLastInputInfo(&last)) {
            const DWORD age = DWORD(tick) - last.dwTime;
            if (age < kRestMs)
                movingUntil = std::max(movingUntil, tick + (kRestMs - age));
        }
    }
    return tick < movingUntil ? kMovingHz : hz;
}

struct Anchor {
    Root root{};
    bool valid = false;
};
struct Node {
    Address ptr;
    int anchor;
};
struct Entry {
    Address key;
    int index;
    U generation;
};

WorldHistory history;
struct Scene {
    WorldIssue issue{};
    Address manager{};
    float matrix[16]{};
    double clock{}, cameraAt{};
    bool fresh{}, pose{};
    unsigned pins{};
    bool sky{}, overlay{}, prefix{};
    int hud{}, last = -2, groups{}, tiles{}, bad{};
    double work{}, wait{};
};

// Allocated on first use. No graphics resources in static destructors.
// One owner for all of this state: the engine's native presentation thread.
struct Capture {
    Shared shared;
    std::unique_ptr<Gpu> gpu;
    IDXGISwapChain* chain = nullptr; // weak; only the owner's current wrapper can call GetBuffer
    Address game{}, idler{};
    uint64_t revision{};
    U pending{};
    int writing = -1;
    Reading readings[Ring]{};
    Scene scene;
    std::vector<Anchor> anchors;
    std::vector<Node> work;
    static constexpr U mask = 65535;
    std::array<Entry, mask + 1> graph{};
    U generation{};
    // Per pool, hence also per game. This is a width hint only, not a
    // content cache. A full table cannot evict a correctness check.
    struct WideKey { U type, id; };
    std::array<WideKey, 32> wider{};
    size_t learned{};
    bool wide(const Root& r) const {
        for (size_t i = 0; i < learned; ++i)
            if (wider[i].type == r.type && wider[i].id == r.id) return true;
        return false;
    }
    void learn(const Frame& f, int index) {
        if (index < 0 || learned == wider.size()) return;
        for (const auto& r : f.roots) {
            if (r.slot != index || r.wide || wide(r)) continue;
            wider[learned++] = {r.type, r.id};
            Log("galaxy: right edge type=%u id=%u, reserving 448x144 on next capture", r.type, r.id);
            break;
        }
    }
    int priorReason = -1;
    unsigned deviceRejects{};
    RejectRun misses;
    WorldKey key{};
    bool sawVisible{};
    ULONGLONG parkedUntil{};
    double lastPoll = 0.;
    unsigned previousRate = 0;

    void invalidate() {
        if (shared.valid.exchange(false) || pending)
            ++shared.epoch;
    }
    void abort() {
        if (writing >= 0) {
            gpu_trace::Step(gpu_trace::Track::Capture, "capture.abort", 0, writing);
            gpu->Reset();
            shared.slots[writing].state.store(0, std::memory_order_release);
            writing = -1;
        }
    }
    void retire() {
        invalidate();
        shared.rate = 0;
        if (gpu && !shared.stop) gpu_trace::Memory("release.before", gpu->DeviceForTrace());
        shared.stop = true;
        abort();
    }
    void report(Reading& r) {
        if (r.reason) {
            ++shared.failures;
            if (r.reason != priorReason && r.reason != WorldFailed)
                Log("galaxy: native fallback reason=%d groups=%d hud=%d pins=%u", r.reason, r.groups, r.hud,
                    scene.pins);
        }
        priorReason = r.reason;
        if (Profiling())
            ReportMain(r);
    }
    void poll() {
        if (!gate.Available() || !pending || shared.stop || shared.fatal)
            return;
        double t = now();
        if (t - lastPoll < .5)
            return;
        lastPoll = t;
        for (int i = 0; i < Ring; i++)
            if (pending & (1u << i)) {
                double start = Profiling() ? now() : 0.;
                int extend = -1;
                int rc = gpu->Poll(i, extend);
                auto& r = readings[i];
                if (start)
                    r.wait += now() - start;
                if (rc < 0)
                    continue;
                pending &= ~(1u << i);
                auto& slot = shared.slots[i];
                if (rc == Device && !shared.fatal) shared.fail("invalid GPU metadata", false);
                const bool current = slot.data.epoch == shared.epoch.load() && Requested() && !shared.fatal;
                if (current && !rc) {
                    shared.valid = true;
                    slot.state.store(2, std::memory_order_release);
                } else {
                    slot.state.store(0, std::memory_order_release);
                    if (current && rc) {
                        if (rc == 65536) learn(slot.data, extend);
                        invalidate();
                    }
                }
                gpu_trace::Step(gpu_trace::Track::Capture, !current ? "capture.revoked" : rc ? "capture.gpu.reject" : "capture.ready",
                                rc, slot.serial);
                r.reason = rc;
                report(r);
            }
    }
    int find(Address key) const {
        if (!key || !generation)
            return -1;
        U k = U((key >> 4) * 2654435761u) & mask;
        for (U i = 0; i <= mask; ++i, k = (k + 1) & mask) {
            const auto& e = graph[k];
            if (e.generation != generation)
                return -1;
            if (e.key == key)
                return e.index;
        }
        return -1;
    }
    bool add(Address key, int value) {
        U k = U((key >> 4) * 2654435761u) & mask;
        for (U i = 0; i <= mask; ++i, k = (k + 1) & mask) {
            auto& e = graph[k];
            if (e.generation != generation) {
                e = {key, value, generation};
                return true;
            }
            if (e.key == key) {
                if (e.index != value)
                    scene.bad |= Duplicate;
                return false;
            }
        }
        scene.bad |= InvalidGraph;
        return false;
    }
    bool identity(Address icon, Root& r) {
        const auto update = Read<Address>(Read<Address>(icon), engine::iconSlot) - image;
        ptrdiff_t key, check;
        Address db;
        if (update == sdk::fn::Galaxy_rootUpdate) {
            r.type = System;
            key = engine::starID;
            check = engine::systemRef;
            db = engine::systemDB;
        } else if (update == sdk::fn::Galaxy_fleetUpdate) {
            r.type = Fleet;
            key = engine::fleetID;
            check = engine::fleetRef;
            db = engine::fleetDB;
        } else if (update == sdk::fn::Galaxy_stormUpdate) {
            r.type = Storm;
            key = engine::stormID;
            check = engine::stormRef;
            db = engine::stormDB;
        } else
            return false;
        auto table = Read<Address>(image, db);
        r.id = Read<U>(icon, key);
        U slot = r.id & engine::idMask;
        if (!table || slot == engine::idMask || slot >= Read<U>(table, engine::slotCapacity))
            return false;
        auto list = Read<Address>(table, engine::slotTable);
        if (!list)
            return false;
        auto object = Read<Address>(list, slot * engine::slotSize + engine::slotObject);
        return object && Read<U>(object, check) == r.id;
    }
    void index() {
        auto p = scene.manager;
        if (!p) {
            scene.bad |= NoPose;
            return;
        }
        auto n = Read<U>(p, engine::iconsN);
        auto icons = Read<Address>(p, engine::iconsArray);
        if (n > 20000 || (n && !icons)) {
            scene.bad |= InvalidGraph;
            return;
        }
        if (!++generation) {
            graph.fill({});
            ++generation;
        }
        anchors.clear();
        work.clear();
        for (U i = 0; i < n; i++) {
            auto icon = Read<Address>(icons, i * sizeof(Address));
            if (!icon) {
                scene.bad |= InvalidGraph;
                return;
            }
            if (!Read<uint8_t>(icon, engine::iconVisible))
                continue;
            auto gui = Read<Address>(icon, engine::iconRoot);
            if (!gui)
                continue;
            auto vt = Read<Address>(gui);
            if (!vt || Read<Address>(vt, engine::GuiSlot) != image + sdk::fn::Galaxy_GuiGet) {
                scene.bad |= UnknownIcon;
                return;
            }
            auto object = Read<Address>(gui, engine::GuiObject);
            if (!object)
                continue;
            auto& a = anchors.emplace_back();
            auto& r = a.root;
            r.slot = -1;
            a.valid = identity(icon, r);
            float world[3], target[2];
            int local[2];
            std::memcpy(world, (void*)(icon + engine::iconWorld), sizeof world);
            std::memcpy(target, (void*)(icon + engine::iconTarget), sizeof target);
            std::memcpy(local, (void*)(icon + engine::iconLocal), sizeof local);
            r.x = world[0];
            r.y = world[1];
            r.z = world[2];
            if (!(std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.z) && std::abs(target[0]) < 450000 &&
                  std::abs(target[1]) < 450000 && std::abs(int64_t(local[0])) < 450000 &&
                  std::abs(int64_t(local[1])) < 450000)) {
                a.valid = false;
            } else {
                r.u = int(target[0]) + local[0];
                r.v = int(target[1]) + local[1];
            }
            work.push_back({object, int(anchors.size() - 1)});
        }
        const size_t roots = work.size();
        for (size_t i = 0; i < work.size(); ++i) {
            if (work.size() >= MaxObjects) {
                scene.bad |= InvalidGraph;
                return;
            }
            auto [x, k] = work[i];
            if (i + 10 < work.size()) {
                Address ahead = work[i + 10].ptr;
                _mm_prefetch((const char*)ahead, _MM_HINT_T0);
                _mm_prefetch((const char*)(ahead + engine::sibling), _MM_HINT_T0);
                _mm_prefetch((const char*)(ahead + engine::showByte), _MM_HINT_T0);
            }
            const auto vt = Read<Address>(x);
            if (!vt) {
                scene.bad |= InvalidGraph;
                return;
            }
            // The next top-level sibling would belong to a different island.
            if (i >= roots)
                if (auto next = Read<Address>(x, engine::sibling))
                    work.push_back({next, k});
            auto child = Read<Address>(x, sdk::rt::CGraphicalObject_first_child);
            if (Read<Address>(vt, engine::showSlot) == image + sdk::fn::Galaxy_showFn &&
                !Read<uint8_t>(x, engine::showByte)) {
                if (!child)
                    continue;
                if (Read<Address>(vt, engine::branchSlot) == image + sdk::fn::Galaxy_branchFn &&
                    !Read<uint8_t>(x, engine::branchByte))
                    continue;
            }
            if (add(x, k) && child)
                work.push_back({child, k});
        }
    }

    void draw(Address self, Address caller, const Draw& d) {
        auto& s = scene;
        if (!gate.Available() || s.bad || writing < 0)
            return;
        auto* raw = Read<void*>(self, engine::contextAt);
        // A recorder is never a producer, even if it wraps the same context.
        if (!gpu->Matches(fault::On(fault::kOldCapture) ? scene::Real(raw) : raw)) {
            s.bad |= Device;
            return;
        }
        if (!s.overlay) {
            Pass pass = Pass::Other;
            if (caller == sdk::site::Galaxy_skySite)
                pass = Pass::Sky;
            else if (caller == sdk::site::Galaxy_regionSite)
                pass = Pass::Region;
            else if (caller == sdk::site::Galaxy_nebulaSite)
                pass = Pass::Nebula;
            else if (caller == sdk::site::Galaxy_dustSite)
                pass = Pass::Dust;
            else if (caller == sdk::site::Galaxy_waySite)
                pass = Pass::Way;
            else if (caller == sdk::site::Galaxy_stormSite)
                pass = Pass::Storm;
            else if (caller == sdk::site::Galaxy_textSite)
                pass = Pass::Text;
            else if (caller == sdk::site::Galaxy_pinSite) {
                ++s.pins;
                return;
            } else if (caller == sdk::site::Galaxy_lowRestoreSite)
                pass = Pass::LowRestore;
            else if (caller == sdk::site::Galaxy_restoreSite)
                pass = Pass::Restore;
            if (pass == Pass::Other)
                return;
            if (pass == Pass::Sky)
                s.sky = true;
            if (!gpu->World(writing, pass, d, chain, s.issue)) {
                gpu_trace::Step(gpu_trace::Track::Capture, "capture.world.reject", s.issue.hr, s.issue.key());
                s.bad |= WorldFailed;
                return;
            }
            if (pass == Pass::Restore) {
                s.overlay = true;
                if (!s.sky || !s.pins) {
                    s.bad |= NotMap;
                    return;
                }
                if (!s.pose || !s.fresh) {
                    s.bad |= NoPose;
                    return;
                }
                index();
            }
            return;
        }
        if (!gpu->OnBackBuffer())
            return; // portrait render targets, not screen UI
        int i = find(widget);
        if (i < 0) {
            ++s.hud;
            s.last = -1;
            if (!gpu->Ui(d, -1, 0, 0))
                s.bad |= UnsafeUi;
            return;
        }
        auto& a = anchors[i];
        if (!a.valid) {
            s.bad |= UnknownIcon;
            return;
        }
        auto& r = a.root;
        if ((s.groups && s.last == -1) || (r.count && s.last != i)) {
            s.bad |= BadOrder;
            return;
        }
        if (!r.count) {
            r.wide = wide(r);
            if (r.wide && (s.tiles + 1) % (AW / CX) == 0) ++s.tiles; // never straddle a row
            if (s.tiles + (r.wide ? 2 : 1) > MaxRoots) {
                s.bad |= Full;
                return;
            }
            if (!s.groups && s.hud) {
                if (!gpu->Prefix(writing)) {
                    s.bad |= UnsafeUi;
                    return;
                }
                s.prefix = true;
            }
            if (s.tiles && !(s.tiles % PageSize) && !gpu->Flush(writing, s.tiles - PageSize, PageSize)) {
                s.bad |= Device;
                return;
            }
            r.slot = s.tiles;
            s.tiles += r.wide ? 2 : 1;
            ++s.groups;
        }
        s.last = i;
        ++r.count;
        r.text += isText;
        if (!gpu->Ui(d, r.slot, r.u, r.v, r.wide))
            s.bad |= UnsafeUi;
    }
    void begin() {
        if (!gate.Available()) return;
        poll();
        if (!shared.ready || shared.fatal || shared.stop)
            return;
        shared.profile = Profiling();
        shared.rate = CurrentRate(shared.window);
        const auto t = shared.profile ? now() : 0.;
        for (int i = 0; i < Ring; i++) {
            int k = int((serial + i) % Ring);
            int empty = 0;
            if (shared.slots[k].state.compare_exchange_strong(empty, 1)) {
                writing = k;
                break;
            }
        }
        const auto wait = t ? now() - t : 0.;
        if (writing < 0) {
            ++shared.miss;
            if (t)
                ReportMain({now(), 0., wait, 0, shared.rate, -1, int(shared.visible), 0, 0});
            return;
        }
        scene = {};
        scene.wait = wait;
        gpu_trace::Step(gpu_trace::Track::Capture, "capture.begin", 0, writing);
        if (!gpu->Begin(writing))
            scene.bad |= Device;
    }
    static uint64_t serial;
    void seal() {
        if (!gate.Available() || writing < 0)
            return;
        auto& s = scene;
        auto& slot = shared.slots[writing];
        auto& frame = slot.data;
        const bool timed = shared.profile;
        double t = timed ? now() : 0.;
        if (!s.bad) {
            if (!s.overlay || !s.pins)
                s.bad |= NotMap;
            if (!s.hud || !s.pose || !Pose::validPlane(s.matrix))
                s.bad |= NoPose;
        }
        frame.roots.clear();
        if (!s.bad) {
            for (auto& a : anchors)
                if (a.root.slot >= 0)
                    frame.roots.push_back(a.root);
            std::sort(frame.roots.begin(), frame.roots.end(),
                      [](const Root& a, const Root& b) { return a.slot < b.slot; });
            frame.under = s.prefix;
            frame.clockMs = s.clock;
            Watch(s.matrix);
            frame.readyMs = s.cameraAt;
            std::memcpy(frame.vp, s.matrix, sizeof frame.vp);
            if (frame.roots.size() != size_t(s.groups) || !gpu->Seal(writing, s.tiles))
                s.bad |= Device;
        }
        frame.seq = slot.serial = ++serial;
        frame.epoch = shared.epoch;
        const double end = timed ? now() : 0.;
        auto& row = readings[writing];
        row = {end,   s.work + end - t,    s.wait + end - t, serial, shared.rate,
               s.bad, int(shared.visible), s.groups,         s.hud};
        gpu_trace::Step(gpu_trace::Track::Capture, s.bad ? "capture.reject" : "capture.sealed", s.bad, serial);
        gpu->Reset();
        // A rejected graph is a per-frame fallback, not proof of device
        // removal. Persistent capture failures need a fresh producer.
        const auto& w = s.issue;
        if (w.miss != Miss::None && history.first(w)) {
            const auto& d = w.desc;
            Log("galaxy: world reject reason=2 pass=%s cause=%s hr=%08lX detail=%d "
                "target=%ux%u format=%u mips=%u array=%u samples=%u/%u expected=%dx%d graphics=%d",
                w.stage(), w.cause(), static_cast<unsigned long>(w.hr), w.detail, d.Width, d.Height,
                unsigned(d.Format), d.MipLevels, d.ArraySize, d.SampleDesc.Count, d.SampleDesc.Quality,
                W, H, key.graphics);
        }
        if (misses.record(w.miss == Miss::None ? 0 : w.key()) && !shared.fatal) {
            history.failed = key;
            history.cooling = true;
            shared.fail("repeated world rejection", true);
        }
        if (!(s.bad & Device)) deviceRejects = 0;
        else if (++deviceRejects >= 4 && !shared.fatal) shared.fail("repeated capture rejection", true);
        if (s.bad) {
            invalidate();
            report(row);
            slot.state.store(0, std::memory_order_release);
        } else
            pending |= 1u << writing;
        writing = -1;
    }
};
uint64_t Capture::serial = 0;

Capture* instance = nullptr; // destroyed only between frames on this same thread
uint64_t seenRevision{};
double cameraClock{};
unsigned stableFrames{}, lastWidth{}, lastHeight{}, restartCount{};
IDXGISwapChain* priorChain{};
bool latched{}, wasRequested{};
retry::Backoff recovery;
retry::WindowGate visibility;
void pauseWindow(bool occluded) {
    recovery.Interrupt();
    restartCount = 0;
    if (visibility.Pause(occluded)) {
        state::galaxyDisplay.Pause(occluded);
        Log("galaxy: paused, window not visible");
    }
}
char previousFault[192]{};
thread_local bool markedMap{};

// Report transitions, not a message per frame while the same view is up.
const char* lastNative{};
void Native(const char* reason) {
    if (!lastNative || std::strcmp(reason, lastNative) != 0) {
        Log("galaxy: native reason=%s", reason);
        lastNative = reason;
    }
}
constexpr ULONGLONG ParkMs = 3000, ExtraParkMs = 5000;
constexpr ULONGLONG TransitionMs = 1000;
ULONGLONG nativeUntil{};
bool away{};

// Invalidate the consumer epoch but retain all sealed slots. Their GPU
// events must be collected on the next map, never while the scene plays.
// abort() drops references to an unpublished slot; it issues no GPU work.
void park(Capture& c, ULONGLONG tick) noexcept {
    if (c.parkedUntil) return;
    recovery.Interrupt();
    c.parkedUntil = tick + ParkMs;
    c.shared.valid = false;
    c.shared.rate = 0;
    ++c.shared.epoch;
    c.sawVisible = false;
    c.abort();
}

// Beyond three seconds keep only a working pool with ample headroom.
// The adapter is polled at its normal cadence, never the parked context.
bool expired(Capture& c, ULONGLONG tick) {
    if (!c.gpu->WithinBudget()) return true;
    if (tick < c.parkedUntil) return false;
    return !c.shared.shown.load() || !c.gpu->SpareBudget() || tick - c.parkedUntil >= ExtraParkMs;
}

struct Source {
    IDXGISwapChain* chain;
    Address game, idler;
    UINT count;
};
Source inspect(Address renderer) {
    return {(IDXGISwapChain*)scene::Real(engine::Read<void*>(renderer, engine::swapChain)),
            engine::Read<Address>(image, sdk::glob::g_CurrentGameState),
            engine::Read<Address>(image, sdk::glob::g_CurrentInGameIdler),
            engine::Read<UINT>(renderer, engine::contextCount)};
}
bool same(const Capture& c, const Source& s) {
    return s.count == 1 && s.game && s.idler && c.chain == s.chain && c.game == s.game && c.idler == s.idler &&
           c.revision == Revision() && !c.shared.recreate && !c.shared.fatal && Requested();
}
WorldKey identify(const Source& s, const DXGI_SWAP_CHAIN_DESC& d) {
    const auto settings = Read<Address>(image, sdk::glob::CSettings_pInstance);
    return {s.game, s.idler, Address(s.chain), d.BufferDesc.Width, d.BufferDesc.Height, UINT(d.BufferDesc.Format),
            d.SampleDesc.Count, d.SampleDesc.Quality,
            settings ? Read<int>(settings, sdk::ent::CSettings::gfx_quality) : -1};
}
void schedule(const char* cause, bool transient) {
    if (latched) return;
    if (!transient) {
        latched = true;
        state::galaxyDisplay.Fail(cause);
        ReportFailure(cause);
        return;
    }
    auto old = recovery.Delay();
    restartCount = 0;
    visibility.NewFailure();
    const unsigned delay = recovery.Fail(GetTickCount64());
    state::galaxyDisplay.Fail(cause,delay);
    if (old != delay || std::strcmp(previousFault, cause) != 0) {
        Log("galaxy: native (%s); retry in %u s", cause, delay);
        std::snprintf(previousFault, sizeof previousFault, "%s", cause);
    }
}
void stop() {
    recovery.Interrupt();
    stableFrames = 0;
    if (!instance)
        return;
    auto& sh = instance->shared;
    instance->retire();
    if (sh.worker.joinable()) {
        if (!sh.exited.load(std::memory_order_acquire))
            return;
        sh.worker.join();
    }
    // A retiring display can take several native frames to exit. Read its
    // diagnostic once after it is gone; never charge multiple failures.
    if (Requested() && instance->revision == Revision()) {
        if (sh.permanent) schedule(sh.reason, false);
        else if (sh.invisible) pauseWindow(sh.occluded);
        else if (sh.fatal) schedule(sh.reason, true);
    }
    if (!sh.fatal || sh.count.load())
        Log("galaxy: stopped displays=%d rejected=%d no_slot=%d busy=%d", sh.count.load(), sh.failures.load(),
            sh.miss.load(), sh.busy.load());
    // Hold only the device across teardown, not the chain or any of the pool textures.
    ComPtr<ID3D11Device> device = instance->gpu ? instance->gpu->DeviceForTrace() : nullptr;
    pins::Release();
    delete instance;
    instance = nullptr;
    gpu_trace::Memory("release.after", device.Get());
    live = false;
}
void failure(const char* reason, bool transient) {
    if (instance) instance->shared.fail(reason, transient);
    else {
        live = false;
        schedule(reason, transient);
    }
    stop();
}
void startup(const Source& s, const DXGI_SWAP_CHAIN_DESC& desc) {
    live = true;
    instance = new Capture;
    auto& c = *instance;
    c.chain = s.chain;
    c.game = s.game;
    c.idler = s.idler;
    c.revision = Revision();
    c.shared.window = desc.OutputWindow;
    c.key = identify(s, desc);
    c.shared.rate = RequestedRate();
    c.shared.profile = Profiling();
    c.work.reserve(MaxObjects + 2);
    c.anchors.reserve(2048);
    for (auto& f : c.shared.slots)
        f.data.roots.reserve(MaxRoots);
    c.gpu = Gpu::Create(c.shared, s.chain);
    if (!c.gpu) {
        if (!c.shared.fatal) c.shared.fail("cannot create producer", false);
        stop();
        return;
    }
    c.shared.worker = std::thread(&Shared::dispatch, &c.shared);
    Log("galaxy: started at %dx%d hz=%d, owner=%lu", W, H, RequestedRate(), (unsigned long)owner.load());
}
void afterPresent(Address renderer, bool ok) {
    if (owner.load() != GetCurrentThreadId())
        return;
    const bool hint = markedMap;
    markedMap = false;
    if (seenRevision != Revision()) {
        seenRevision = Revision();
        history.cooling = false;
        lastNative = nullptr;
        away = false;
        nativeUntil = 0;
        latched = false;
        previousFault[0] = 0;
        recovery.Reset();
        state::galaxyDisplay.Reset();
        visibility.Reset();
        restartCount = 0;
        stableFrames = 0;
    }
    if (!Requested()) {
        observing = false;
        if (!instance && wasRequested)
            Log("galaxy: stopped (native)");
        wasRequested = false;
        stop();
        return;
    }
    if (!ok) {
        auto* chain = inspect(renderer).chain;
        ComPtr<ID3D11Device> device;
        if (chain && SUCCEEDED(chain->GetDevice(IID_PPV_ARGS(&device)))) {
            const auto code = device->GetDeviceRemovedReason();
            if (FAILED(code))
                gpu_trace::Lost(gpu_trace::Role::Capture, "native present", code, device.Get());
        }
    }
    if (!gate.Available()) {
        observing = false;
        Native("system");
        // Even on standby retire a stale or over-budget display. inspect()
        // compares identities only; WithinBudget uses the DXGI adapter.
        if (instance && (instance->shared.stop || !same(*instance, inspect(renderer)) ||
                         expired(*instance, GetTickCount64())))
            stop();
        return;
    }
    observing = true;
    wasRequested = true;
    if (instance && (instance->shared.stop || instance->shared.fatal || instance->shared.recreate)) {
        stop();
        return;
    }
    if (latched || (!instance && !visibility.PollDue(GetTickCount64()))) return;
    Source s = inspect(renderer);
    if (instance && !same(*instance, s)) {
        Native("scene");
        stop();
        return;
    }
    if (!s.chain || !s.game || !s.idler) {
        Native("scene");
        stop();
        return;
    }
    // A minimized map may stop emitting map pins. Keep observing edges
    // while cooling down, but never probe the chain owned by scene playback.
    const bool noMap = !instance && !hint;
    if (!instance && (scene::Recording() || (noMap && recovery.Ready(GetTickCount64())))) {
        Native("system");
        stableFrames = 0;
        away = true;
        return;
    }
    DXGI_SWAP_CHAIN_DESC desc{};
    DWORD pid = 0;
    BOOL fs = TRUE;
    if (s.count != 1 || FAILED(s.chain->GetDesc(&desc)) || !desc.Windowed || !desc.OutputWindow ||
        !GetWindowThreadProcessId(desc.OutputWindow, &pid) || pid != GetCurrentProcessId()) {
        Native("window");
        if (instance) failure("window unavailable", true);
        else {
            visibility.Later(GetTickCount64());
            stop();
        }
        return;
    }
    if (!instance && history.cooling && history.changed(identify(s, desc))) {
        // A timer for a rejected pass does not apply to a different world.
        recovery.Reset();
        visibility.Reset();
        state::galaxyDisplay.Reset();
        stableFrames = restartCount = 0;
    }
    const HRESULT status = instance ? (retry::Hidden(desc.OutputWindow) ? DXGI_STATUS_OCCLUDED : S_OK) :
        visibility.Check(recovery, GetTickCount64(), desc.OutputWindow, s.chain);
    if (status != S_OK) {
        if (status == DXGI_STATUS_OCCLUDED) {
            pauseWindow(false);
            stop();
        } else if (FAILED(status)) failure("cannot test visibility", !retry::Permanent(status));
        return;
    }
    if (noMap) {
        stableFrames = 0;
        away = true;
        return;
    }
    if (!ok) {
        ComPtr<ID3D11Device> device;
        const bool removed = SUCCEEDED(s.chain->GetDevice(IID_PPV_ARGS(&device))) &&
                             FAILED(device->GetDeviceRemovedReason());
        failure(removed ? "native device lost" : "native presentation failed", !removed);
        return;
    }
    if (FAILED(s.chain->GetFullscreenState(&fs, nullptr)) || fs) {
        Native("window");
        if (instance) failure("window unavailable", true);
        else stop();
        return;
    }
    ComPtr<ID3D11Texture2D> bb;
    const HRESULT buffer = s.chain->GetBuffer(0, IID_PPV_ARGS(&bb));
    if (FAILED(buffer)) {
        failure("back buffer unavailable", !retry::Permanent(buffer));
        return;
    }
    D3D11_TEXTURE2D_DESC d{};
    bb->GetDesc(&d);
    if (d.Width < 640 || d.Height < 360 || d.Width > 7680 || d.Height > 4320) {
        Native("size");
        if (instance) failure("temporary back buffer size", true);
        else stop();
        return;
    }
    if (d.Format != DXGI_FORMAT_R8G8B8A8_UNORM) {
        failure("unsupported back buffer", false);
        return;
    }
    // Only an ordinary change of view on the *same* device and game may
    // keep a pool. Never pin a swap-chain buffer between engine frames.
    if (instance && (int(d.Width) != W || int(d.Height) != H || desc.OutputWindow != instance->shared.window)) {
        Native("size");
        stop();
        return;
    }
    if (!hint) {
        Native("system");
        away = true;
        stableFrames = 0;
        auto& c = *instance;
        const auto tick = GetTickCount64();
        park(c, tick);
        // Even in standby, drain revoked GPU events and check pressure.
        // Input identities and slot data from this epoch are never reused.
        c.poll();
        if (c.shared.fatal || expired(c, tick))
            stop();
        return;
    }
    if (away) {
        // Keep the user's original source cadence through the camera
        // transition. Otherwise 30 Hz alone imposes a 33 ms gap here.
        nativeUntil = GetTickCount64() + TransitionMs;
        away = false;
        Native("warmup");
    }
    if (!instance) {
        Native("warmup");
        if (priorChain != s.chain || d.Width != lastWidth || d.Height != lastHeight) {
            priorChain = s.chain;
            lastWidth = d.Width;
            lastHeight = d.Height;
            stableFrames = 0;
        }
        if (++stableFrames < 4)
            return;
        if (++restartCount > 2) {
            restartCount = 0;
            failure("unstable display", true);
            return;
        }
        W = int(d.Width);
        H = int(d.Height);
        visibility.Starting(GetTickCount64());
        history.cooling = false;
        startup(s, desc);
        return;
    }
    auto& c = *instance;
    auto& sh = c.shared;
    c.parkedUntil = 0;
    const bool showing = sh.visible && sh.valid;
    if (showing) {
        history.cooling = false;
        lastNative = nullptr;
        if (visibility.First() || recovery.Delay()) {
            const auto tick = GetTickCount64();
            const bool resumed = visibility.Presented(tick);
            if (recovery.Success(tick) || resumed) {
                state::galaxyDisplay.Resume();
                Log("galaxy: recovered, presenting again");
                previousFault[0] = 0;
            }
        }
        if (!c.sawVisible || c.previousRate != unsigned(RequestedRate())) {
            Log("galaxy: visible=1 hz=%d displays=%d", RequestedRate(), sh.count.load());
            c.previousRate = unsigned(RequestedRate());
        }
        restartCount = 0;
    }
    if (!showing) recovery.Interrupt();
    c.sawVisible = showing;
    c.begin();
}
} // namespace

bool BeforeScene() noexcept {
    if (fault::On(fault::kOldCapture)) return true;
    return gate.Take(owner.load(), GetCurrentThreadId(), [] {
        markedMap = observing = false;
        if (instance) {
            stableFrames = 0;
            away = true;
            park(*instance, GetTickCount64());
        }
        gpu_trace::Step("capture.yield");
    });
}
void AfterScene() noexcept {
    gpu_trace::Step("capture.return");
    gate.Return();
}

void CaptureStart(Address base) noexcept {
    image = base;
    owner = 0;
    stableFrames = restartCount = 0;
    latched = wasRequested = false;
    cameraClock = 0;
}
bool IsOwner() noexcept {
    return observing && gate.Available() && Requested() && owner.load(std::memory_order_relaxed) == GetCurrentThreadId();
}
bool Drained() noexcept {
    return !live.load(std::memory_order_acquire);
}

void SourcePresent(Address renderer) noexcept {
    DWORD me = GetCurrentThreadId(), empty = 0;
    if (!owner.load())
        owner.compare_exchange_strong(empty, me);
    if (owner.load() != me)
        return;
    observing = false;
    if (!gate.Available() || !instance)
        return;
    try {
        if (!same(*instance, inspect(renderer)))
            instance->retire();
        else
            instance->seal();
    } catch (const std::bad_alloc&) {
        failure("seal allocation", true);
    } catch (...) {
        failure("seal exception", false);
    }
}
void SourceReturned(Address renderer, bool ok) noexcept {
    try {
        afterPresent(renderer, ok);
    } catch (const std::bad_alloc&) {
        failure("capture allocation", true);
    } catch (const std::system_error&) {
        failure("display thread creation", true);
    } catch (...) {
        failure("capture initialization", false);
    }
}
bool pins::Accept(void* context) {
    if (!instance || instance->writing < 0 || !instance->sawVisible) return false;
    // A scene recorder must not be bypassed, even on a transition frame.
    if (!gate.Available() || scene::Recording() || scene::Real(context) != context ||
        !instance->shared.valid || !instance->shared.visible || instance->shared.stop || instance->shared.fatal ||
        instance->revision != Revision() ||
        instance->game != Read<Address>(image, sdk::glob::g_CurrentGameState) ||
        instance->idler != Read<Address>(image, sdk::glob::g_CurrentInGameIdler)) return false;
    auto& s = instance->scene;
    return s.pins == 1 && !s.overlay && s.sky && !s.bad && instance->gpu->Matches(context);
}
void pins::Credit(unsigned n) {
    instance->scene.pins += n;
}
void Camera(Address self, float dt) noexcept {
    if (!instance || instance->writing < 0 || !self)
        return;
    auto& s = instance->scene;
    __try {
        const float cap = engine::Read<float>(image, engine::deltaCapRva);
        if (!std::isfinite(dt) || dt < 0 || !std::isfinite(cap) || cap <= 0) {
            s.bad |= NoPose;
            return;
        }
        cameraClock += std::min(dt, cap) * 1000.;
        s.clock = cameraClock;
        std::memcpy(s.matrix, (void*)(self + engine::vpOffset), sizeof s.matrix);
        s.pose = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        s.bad |= NoPose;
    }
}
void Icons(Address manager) noexcept {
    if (instance && instance->writing >= 0) {
        auto& s = instance->scene;
        s.manager = manager;
        s.fresh = manager != 0;
        s.cameraAt = now();
    }
}
static void DrawChecked(Capture* c, Address self, Address pc, const Draw& draw) {
    __try {
        c->draw(self, pc, draw);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        c->scene.bad |= InvalidGraph;
    }
}
void CaptureDraw(Address self, Address pc, const Draw& d) noexcept {
    if (!gate.Available()) return;
    if (pc == sdk::site::Galaxy_pinSite)
        markedMap = true;
    if (!instance || instance->writing < 0)
        return;
    auto& c = *instance;
    auto start = c.shared.profile ? now() : 0.;
    try {
        DrawChecked(&c, self, pc, d);
    } catch (const std::bad_alloc&) {
        c.shared.fail("capture draw allocation", true);
        c.scene.bad |= InvalidGraph;
    } catch (...) {
        c.scene.bad |= InvalidGraph;
    }
    if (start)
        c.scene.work += now() - start;
}
int PollAndGetRate(int native) noexcept {
    if (!IsOwner() || !instance)
        return native;
    auto& c = *instance;
    const auto idler = Read<Address>(image, sdk::glob::g_CurrentInGameIdler);
    if (!idler || idler != c.idler ||
        Read<int>(idler + sdk::rt::CInGameIdler_camera, sdk::rt::SceneCamera_system) != -1)
        return native;
    c.poll();
    return c.shared.valid && c.shared.visible && !c.shared.stop && !c.shared.fatal &&
                   GetTickCount64() >= nativeUntil
               ? CurrentRate(c.shared.window)
               : native;
}
} // namespace perf::galaxy
