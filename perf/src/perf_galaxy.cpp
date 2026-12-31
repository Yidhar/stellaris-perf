#include "perf_galaxy.hpp"
#include "perf_render.hpp"
#include "perf_scene.hpp"
#include "perf_tweaks.hpp"
#include "galaxy/capture.hpp"
#include "galaxy/compositor.hpp"
#include "galaxy/engine.hpp"
#include "galaxy/preparation.hpp"
#include "MinHook.h"
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace perf::galaxy {

std::atomic<bool> polling{};
namespace {
std::atomic<bool> requested{}, profile{}, trackIcons{};
std::atomic<int> rate{30};
std::atomic<uint64_t> revision{};
Address image;
std::atomic<unsigned> presents{};
bool installed, active, blocked;
ShaderStartup shaders;

using PresentFn = bool (*)(void*);
using UpdateFn = void (*)(Address, Address, Address, Address, Address, float);
using PostFn = void (*)(Address, float);
using PrimitiveFn = Address (*)(Address, Address, Address, Address, Address, Address, Address);
using DrawFn = void (*)(Address, int, unsigned);
using IndexedFn = void (*)(Address, int, unsigned, int);

PresentFn present;
UpdateFn update;
PostFn post;
PrimitiveFn primitives[5];
DrawFn draw, instanced, dispatch;
IndexedFn indexed;

// Hook the engine's DX11 wrappers, not any DXGI/COM vtable. The original
// engine call presents exactly once, including any pre-existing overlay chain.
// A DirectComposition swap chain never goes through this engine wrapper.
bool OnPresent(void* renderer) {
    static thread_local bool inside = false;
    if (inside || !polling.load(std::memory_order_relaxed))
        return present(renderer);
    inside = true;
    presents.fetch_add(1);
    const auto object = reinterpret_cast<Address>(renderer);
    SourcePresent(object);
    const bool ok = present(renderer);
    SourceReturned(object, ok);
    presents.fetch_sub(1);
    inside = false;
    return ok;
}

void OnUpdate(Address self, Address b, Address c, Address d, Address e, float step) {
    const bool camera = IsOwner() && Address(_ReturnAddress()) == image + sdk::site::Galaxy_updateSite;
    update(self, b, c, d, e, step);
    if (camera)
        Camera(self, step);
}
// Stack entries are ephemeral. Observe only the outer main-thread layout,
// immediately after the engine has sorted and positioned the member rows.
using PlaceFn = void (*)(Address);
PlaceFn place;
thread_local bool collect;
void OnPlace(Address stack) {
    place(stack);
    if (collect) scene::Column(stack);
}
void OnPost(Address owner, float dt) {
    const bool was = collect;
    if (was) scene::Column(0); // nested layouts have ambiguous ownership
    collect = !was && trackIcons.load(std::memory_order_relaxed) && scene::Recording() && scene::BeginColumns();
    __try { post(owner, dt); }
    __finally { collect = was; }
    if (IsOwner())
        Icons(owner);
    else if (trackIcons.load(std::memory_order_relaxed) && scene::Recording())
        scene::IconRoots(owner);
}

template <int Kind> Address Primitive(Address self, Address b, Address c, Address d, Address e, Address f, Address g) {
    auto fn = primitives[Kind];
    if (!IsOwner()) {
        if (!trackIcons.load(std::memory_order_relaxed) || !scene::Recording())
            return fn(self, b, c, d, e, f, g);
        const auto previous = scene::iconTag;
        scene::iconTag = scene::IconGroup(self);
        Address result;
        __try { result = fn(self, b, c, d, e, f, g); }
        __finally { scene::iconTag = previous; }
        return result;
    }
    const auto previous = widget;
    const bool text = isText;
    widget = self;
    isText = Kind == 1;
    auto result = fn(self, b, c, d, e, f, g);
    widget = previous;
    isText = text;
    return result;
}
UINT Count(Address object, int count, ptrdiff_t field) {
    return count > 0 ? UINT(count) : engine::Read<UINT>(object, field);
}
void OnDraw(Address self, int n, unsigned start) {
    draw(self, n, start);
    if (IsOwner())
        CaptureDraw(self, Address(_ReturnAddress()) - image,
                    {DrawKind::Plain, Count(self, n, engine::vertexCount), start, 1});
}
void OnIndexed(Address self, int n, unsigned unused, int baseVertex) {
    indexed(self, n, unused, baseVertex);
    if (IsOwner())
        CaptureDraw(self, Address(_ReturnAddress()) - image,
                    {DrawKind::Indexed, Count(self, n, engine::indexCount), UINT(baseVertex), 1});
}
void OnDispatch(Address self, int n, unsigned instances) {
    auto old = instancedSite;
    instancedSite = Address(_ReturnAddress()) - image;
    dispatch(self, n, instances);
    instancedSite = old;
}
void OnInstanced(Address self, int n, unsigned instances) {
    instanced(self, n, instances);
    if (IsOwner()) {
        auto pc = Address(_ReturnAddress()) - image;
        if (pc == sdk::site::Galaxy_instancedReturn)
            pc = instancedSite;
        CaptureDraw(self, pc, {DrawKind::Instanced, Count(self, n, engine::indexCount), 0, instances});
    }
}
struct Hook {
    Address rva;
    void* detour;
    void** original;
};
template <class T> Hook Link(Address rva, T hook, T* original) {
    return {rva, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(original)};
}
const Hook hooks[]{
    Link(sdk::fn::Galaxy_present, OnPresent, &present),
    Link(sdk::fn::Galaxy_updateRva, OnUpdate, &update),
    Link(sdk::fn::Galaxy_postCameraIp, OnPost, &post),
    Link(sdk::fn::Galaxy_draw, OnDraw, &draw),
    Link(sdk::fn::Galaxy_drawIndexed, OnIndexed, &indexed),
    Link(sdk::fn::Galaxy_instancedDispatch, OnDispatch, &dispatch),
    Link(sdk::fn::Galaxy_drawInstanced, OnInstanced, &instanced),
    Link(sdk::fn::Galaxy_primIp, Primitive<0>, &primitives[0]),
    Link(sdk::fn::Galaxy_textPrimIp, Primitive<1>, &primitives[1]),
    Link(sdk::fn::Galaxy_portraitAIp, Primitive<2>, &primitives[2]),
    Link(sdk::fn::Galaxy_portraitBIp, Primitive<3>, &primitives[3]),
    Link(sdk::fn::Galaxy_panelIp, Primitive<4>, &primitives[4]),
};

// A signature mismatch on the optional stack observer must NOT take
// down the galaxy compositor or smoothing of unstacked icons.
bool columnInstalled;
bool CodeMatches(Address rva, ptrdiff_t len, uint32_t expected) {
    __try {
        auto p = reinterpret_cast<const uint8_t*>(image + rva);
        uint32_t hash = 2166136261u;
        for (ptrdiff_t i=0; i<len; ++i) hash = (hash ^ p[i]) * 16777619u;
        return len && rva && hash == expected;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Shield, armour and health are progress sprites. Their *instance*
// receives the same window transform as ordinary graphics. The shared
// sprite type that emits the draw would not identify the owning icon.
using SpecialFn = void (*)(Address, Address, Address, Address, float, unsigned short, Address);
SpecialFn special[2];
bool specialInstalled;
template <int Kind>
void Special(Address self, Address gui, Address context, Address transform, float alpha, unsigned short flags, Address texture) {
    auto fn = special[Kind];
    if (!trackIcons.load(std::memory_order_relaxed) || !scene::Recording())
        return fn(self, gui, context, transform, alpha, flags, texture);
    const auto previous = scene::iconTag;
    scene::iconTag = scene::IconGroup(self);
    __try { fn(self, gui, context, transform, alpha, flags, texture); }
    __finally { scene::iconTag = previous; }
}
const Hook extras[] = {
    Link(sdk::fn::Galaxy_progressIp, Special<0>, &special[0]),
    Link(sdk::fn::Galaxy_frameIp, Special<1>, &special[1])
};
bool PrepareSpecial() {
    if (!CodeMatches(sdk::fn::Galaxy_progressIp, sdk::rt::Galaxy_progressIp_bytes, sdk::rt::Galaxy_progressIp_fingerprint) ||
        !CodeMatches(sdk::fn::Galaxy_frameIp, sdk::rt::Galaxy_frameIp_bytes, sdk::rt::Galaxy_frameIp_fingerprint)) return false;
    unsigned used = 0;
    for (const auto& h : extras) {
        if (MH_CreateHook(reinterpret_cast<void*>(image+h.rva), h.detour, h.original) != MH_OK) {
            while (used) MH_RemoveHook(reinterpret_cast<void*>(image+extras[--used].rva));
            return false;
        }
        ++used;
    }
    return true;
}

const char* Verify() {
    __try {
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
        if (nt->FileHeader.TimeDateStamp != sdk::kExeTimestamp)
            return "executable timestamp";
        auto size = nt->OptionalHeader.SizeOfImage;
        for (const auto& sig : engine::signatures) {
            if (!sig.length || sig.anchor >= size || sig.length > sig.anchor ||
                (!sig.preceding && sig.length > size - sig.anchor))
                return sig.name;
            auto* bytes = reinterpret_cast<const uint8_t*>(image + sig.anchor - (sig.preceding ? sig.length : 0));
            uint32_t hash = 2166136261u;
            for (size_t i = 0; i < sig.length; ++i)
                hash = (hash ^ bytes[i]) * 16777619u;
            if (hash != sig.hash)
                return sig.name;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "inaccessible code";
    }
    return nullptr;
}

bool Switch(bool on) {
    if (active == on)
        return true;
    if (on) {
        if (auto why = Verify()) {
            ReportFailure(why);
            return false;
        }
        if (!installed) {
            size_t n = 0;
            for (const auto& h : hooks) {
                if (MH_CreateHook(reinterpret_cast<void*>(image + h.rva), h.detour, h.original) != MH_OK) {
                    while (n)
                        MH_RemoveHook(reinterpret_cast<void*>(image + hooks[--n].rva));
                    ReportFailure("failed to prepare private capture hooks");
                    return false;
                }
                ++n;
            }
            specialInstalled = PrepareSpecial();
            if (!specialInstalled) Log("scene_icon_smooth: progress/animated sprite hooks unavailable, keeping native UI");
            columnInstalled = specialInstalled && CodeMatches(sdk::fn::Galaxy_stackPlace,
                sdk::rt::Galaxy_stackPlace_bytes, sdk::rt::Galaxy_stackPlace_fingerprint) &&
                MH_CreateHook(reinterpret_cast<void*>(image + sdk::fn::Galaxy_stackPlace),
                              reinterpret_cast<void*>(OnPlace), reinterpret_cast<void**>(&place)) == MH_OK;
            if (!columnInstalled) Log("scene_icon_smooth: no verified stack placement; stacked icons stay native");
            installed = true;
        }
    }
    bool ok = true;
    for (const auto& h : hooks) {
        auto* p = reinterpret_cast<void*>(image + h.rva);
        if ((on ? MH_QueueEnableHook(p) : MH_QueueDisableHook(p)) != MH_OK)
            ok = false;
    }
    if (specialInstalled) for (const auto& h : extras) {
        auto* p = reinterpret_cast<void*>(image + h.rva);
        if ((on ? MH_QueueEnableHook(p) : MH_QueueDisableHook(p)) != MH_OK) ok=false;
    }
    auto* column = reinterpret_cast<void*>(image + sdk::fn::Galaxy_stackPlace);
    if (columnInstalled && (on ? MH_QueueEnableHook(column) : MH_QueueDisableHook(column)) != MH_OK)
        ok = false;
    if (!ok || MH_ApplyQueued() != MH_OK) {
        if (columnInstalled) MH_QueueDisableHook(column);
        if (specialInstalled) for (const auto& h : extras)
            MH_QueueDisableHook(reinterpret_cast<void*>(image+h.rva));
        for (const auto& h : hooks)
            MH_QueueDisableHook(reinterpret_cast<void*>(image + h.rva));
        MH_ApplyQueued();
        ReportFailure("failed to switch private capture hooks");
        return false;
    }
    active = on;
    return true;
}

// Each queue has exactly one producer. The INI worker, never a render
// callback, performs file I/O. A full queue drops diagnostics, not frames.
struct Trace {
    static constexpr unsigned mask = 4095;
    Reading rows[mask + 1];
    std::atomic<unsigned> head{}, tail{}, lost{};
    void push(const Reading& r) noexcept {
        unsigned pos = head.load(std::memory_order_relaxed);
        if (pos - tail.load(std::memory_order_acquire) > mask) {
            ++lost;
            return;
        }
        rows[pos & mask] = r;
        head.store(pos + 1, std::memory_order_release);
    }
    void write(FILE* f, const char* kind) {
        unsigned pos = tail.load(std::memory_order_relaxed);
        const auto end = head.load(std::memory_order_acquire);
        while (pos != end) {
            const auto& r = rows[pos++ & mask];
            if (f)
                fprintf(f, "%s,%.5f,%llu,%d,%d,%d,%d,%d,%.6f,%.6f\n", kind, r.time, (unsigned long long)r.seq, r.rate,
                        r.reason, r.visible, r.groups, r.hud, r.work, r.wait);
        }
        tail.store(end, std::memory_order_release);
    }
};
Trace mainQueue, displayQueue;
bool newFile = true;
void Flush() {
    if (mainQueue.head == mainQueue.tail && displayQueue.head == displayQueue.tail)
        return;
    auto dir = LogDirectory();
    FILE* f = dir.empty() ? nullptr : _wfopen((dir + L"\\galaxy.csv").c_str(), newFile ? L"wb" : L"ab");
    if (f && newFile) {
        fputs("kind,t,seq,hz,reason,visible,groups,hud,work,wait\n", f);
        newFile = false;
    }
    mainQueue.write(f, "main");
    displayQueue.write(f, "display");
    if (f)
        fclose(f);
    unsigned lost = mainQueue.lost.exchange(0) + displayQueue.lost.exchange(0);
    if (lost)
        Log("galaxy: skipped %u diagnostic samples", lost);
}
} // namespace

bool Requested() noexcept {
    return requested.load(std::memory_order_acquire);
}
int RequestedRate() noexcept {
    return rate.load(std::memory_order_relaxed);
}
bool Profiling() noexcept {
    return profile.load(std::memory_order_relaxed);
}
uint64_t Revision() noexcept {
    return revision.load();
}
void ReportMain(const Reading& r) noexcept {
    mainQueue.push(r);
}
void ReportPresent(double before, double after, int reason, uint64_t seq, int hz) noexcept {
    displayQueue.push({before, after - before, 0., seq, hz, reason, 1, 0, 0});
}
void ReportFailure(const char* text) noexcept {
    Log("galaxy: disabled for exe %08X: %s", sdk::kExeTimestamp, text);
}
void Configure(uintptr_t base, bool on, int hz, bool diagnostics) {
    rate = hz;
    profile = diagnostics;
    if (!on) shaders.cancel(); // also while a retry is pending and Requested() is false
    if (on == Requested())
        return;
    if (on) {
        if (blocked)
            return;
        if (!render::RateInstalled()) {
            state::Note(state::Id::GalaxyHook, state::Level::Locked, "native rate check unavailable");
            ReportFailure("native rate check unavailable");
            blocked = true;
            return;
        }
        const auto ms = GetTickCount64();
        const unsigned failures = shaders.retry.failures();
        if (!shaders.prepare(base, ms, PrepareCompute, Composer::prepare)) {
            if (shaders.permanent) {
                blocked = true;
                ReportFailure(state::Read(state::Id::GalaxyShader).reason);
            } else if (shaders.retry.failures() != failures) {
                if (shaders.retry.exhausted())
                    ReportFailure("shader memory retries exhausted; toggle galaxy_decouple to retry");
                else
                    Log("galaxy: %s; retry in %llu s", state::Read(state::Id::GalaxyShader).reason,
                        (unsigned long long)((shaders.retry.until() - ms) / 1000));
            }
            return;
        }
        if (failures) Log("galaxy: shader preparation recovered");
        image = base;
        if (!active) {
            CaptureStart(image);
            if (!Switch(true)) {
                state::Note(state::Id::GalaxyHook, state::Level::Locked, "capture signature or hook unavailable");
                blocked = true;
                return;
            }
        }
        ++revision;
        requested = true;
        polling = true;
    } else {
        requested = false;
        ++revision;
    }
    Log("galaxy: requested=%d galaxy_keyframe_hz=%d profile=%d", on, hz, diagnostics);
}
// Shared GUI hooks only. Do not prepare a compositor, start polling or
// touch the galaxy rate when just the system icons are wanted.
void TrackIcons(uintptr_t base, bool on) {
    if (on && !active && !blocked) {
        image = base;
        CaptureStart(base);
        if (!Switch(true)) blocked = true;
    }
    const bool want = on && active && specialInstalled;
    if (want != trackIcons.load()) {
        // If an option changes between an icon's background and its text,
        // invalidate this whole tape. No dangling half-shifted island.
        ++scene::iconRevision;
        trackIcons.store(want);
        ++scene::iconRevision;
    }
}
void Service() {
    // SetUserSettings skips unchanged INI values. Service runs on the same
    // worker every two seconds, even when no map has ever been captured.
    if (shaders.pending && shaders.retry.due(GetTickCount64()))
        Configure(shaders.pending, true, RequestedRate(), Profiling());
    if (active && !Requested() && Drained()) {
        if (!trackIcons) Switch(false);
        polling = false;
    }
    Flush();
}
void Drain() {
    shaders.cancel();
    trackIcons = false;
    if (!active)
        return;
    requested = false;
    ++revision;
    // This function is run by the plug-in worker, not DllMain. Do not
    // release the module while its display thread or native detour is live.
    while (!Drained())
        Sleep(10);
    Switch(false);
    polling = false;
    while (presents.load() != 0)
        Sleep(1);
    Flush();
}
} // namespace perf::galaxy
