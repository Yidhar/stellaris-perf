#include "perf_state.hpp"
#include "perf_trails.hpp"
#include "perf_scene.hpp"
#include "perf_fleet.hpp"
#include "perf_flock.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include "MinHook.h"

#include <d3d11.h>
#include <intrin.h>
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
struct TrailSiteState {
    void* native;
    void* skip_to;
    volatile long skip;
    volatile long changes;
};
TrailSiteState TrailSite{};
static_assert(offsetof(TrailSiteState, skip) == 16 && offsetof(TrailSiteState, changes) == 20);
void TrailUploadSite();
}

namespace perf::trails {
namespace {

using Address = uintptr_t;
uintptr_t g_base = 0;
template <typename T>
T& At(Address p, ptrdiff_t offset = 0) { return *(T*)(p + offset); }

struct Vertex { uint32_t word[5]; };
static_assert(sizeof(Vertex) == sdk::rt::ViewCraft_vertexStride);

struct Total {
    std::atomic<uint64_t> frames{0}, kept{0}, crafts{0}, vertices{0}, draws{0}, fallbacks{0}, restored{0}, bare{0}, rests{0}, cycles{0}, longest{0};
    std::atomic<uint64_t> checked{0}, mismatches{0}, triangles{0}, buffers{0}, buffer_mismatches{0};
    std::atomic<uint64_t> pictures{0}, pixels{0}, picture_mismatches{0}, reuses{0}, reuse_mismatches{0};
    std::atomic<int> megabytes{0};
};
Total g_total;
void Add(std::atomic<uint64_t>& to, uint64_t n) { to.store(to.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }

std::atomic<int> g_mode{0};
std::atomic<bool> g_stale{false};   // crafts may have moved without their own buffers being written
bool g_ready = false;
void (*g_draw)(Address);

constexpr int kStride = (int)sdk::rt::ViewCraft_vertexStride, kMaxVertices = (int)sdk::rt::ViewCraft_vertexCount;
constexpr ptrdiff_t kCount = sdk::rt::ViewCraft_trail + sdk::rt::ViewTrail_count, kVertices = sdk::rt::ViewCraft_trail + sdk::rt::ViewTrail_vertices,
                    kBuffer = sdk::rt::ViewCraft_trail + sdk::rt::ViewTrail_buffer;

// ---- the joined strips

constexpr int kChunk = 8 << 20;
constexpr int kRoom = kChunk / (int)sizeof(Vertex);
struct Chunk { ID3D11Buffer* buffer; int vertices; };
std::vector<Chunk> g_chunks;
size_t g_used = 0;
ID3D11DeviceContext* g_context = nullptr;   // whose device made the chunks; compared only
struct Seen { Address craft; int count; };
std::vector<Seen> g_seen;   // what the chunks hold
long g_seen_changes = 0;
bool g_whole = false;
int g_empty = 0;

void Drop() {
    for (Chunk& c : g_chunks) c.buffer->Release();
    g_chunks.clear();
    g_used = 0, g_whole = false, g_context = nullptr;
    g_total.megabytes = 0;
}

#ifdef PERF_TRAIL_FAULTS   // a test build only: the next buffers are not to be had, or cannot be written
std::atomic<int> g_fail_create{0}, g_fail_map{0};
bool Fault(std::atomic<int>& n) { return n.load() > 0 && n.fetch_sub(1) > 0; }
#endif

// Joins strips so that each keeps its triangles and their winding: the last vertex and the next strip's first one are
// repeated, which adds only triangles with two equal corners, and every strip starts at an even place.
struct Joiner {
    ID3D11DeviceContext* context;
    Vertex* out = nullptr;   // write-combined memory: written front to back, never read
    int at = 0;
    Vertex last{};
    std::vector<Vertex>* copy = nullptr;   // checks: the same stream in ordinary memory, with the chunks' starts
    std::vector<size_t>* starts = nullptr;

    bool Next() {
        if (!Close()) return false;
        if (g_used == g_chunks.size()) {
            ID3D11Device* device = nullptr;
            context->GetDevice(&device);
            if (!device) return false;
            D3D11_BUFFER_DESC d{(UINT)kChunk, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
            ID3D11Buffer* b = nullptr;
#ifdef PERF_TRAIL_FAULTS
            const HRESULT hr = Fault(g_fail_create) ? E_OUTOFMEMORY : device->CreateBuffer(&d, nullptr, &b);
#else
            const HRESULT hr = device->CreateBuffer(&d, nullptr, &b);
#endif
            device->Release();
            if (FAILED(hr) || !b) return false;
            g_chunks.push_back({b, 0});
            g_total.megabytes = (int)(g_chunks.size() * (kChunk >> 20));
        }
        D3D11_MAPPED_SUBRESOURCE m;
#ifdef PERF_TRAIL_FAULTS
        if (Fault(g_fail_map)) return false;
#endif
        if (FAILED(context->Map(g_chunks[g_used].buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
        out = (Vertex*)m.pData;
        at = 0;
        if (starts) starts->push_back(copy->size());
        return true;
    }
    bool Close() {
        if (!out) return true;
        scene::Used(out, (size_t)at * sizeof(Vertex));
        context->Unmap(g_chunks[g_used].buffer, 0);
        g_chunks[g_used].vertices = at;
        ++g_used;
        out = nullptr;
        return true;
    }
    void Put(const Vertex* v, int n) {
        memcpy(out + at, v, (size_t)n * sizeof(Vertex));
        at += n;
        if (copy) copy->insert(copy->end(), v, v + n);
    }
    bool Strip(const Vertex* v, int n, Address craft) {
        if (!out || at + n + 3 > kRoom) {
            if (!Next()) return false;
        } else {
            Put(&last, 1);
            if (!(at & 1)) Put(&last, 1);
            Put(v, 1);
        }
        scene::Strip(out, craft, at, n);
        Put(v, n);
        last = v[n - 1];
        return true;
    }
};

struct List {
    Address* data;
    int count;
    Address craft(int i) const { return data[i]; }
};
List Crafts(Address manager) { return {At<Address*>(manager, sdk::rt::ViewCrafts_list), At<int>(manager, sdk::rt::ViewCrafts_count)}; }
int Count(Address craft) { return At<int>(craft, kCount); }
const Vertex* Vertices(Address craft) { return (const Vertex*)(craft + kVertices); }

constexpr int kAhead = 16, kAheadVertices = 6;
void Prefetch(const List& l, int i) {
    if (i + kAhead < l.count) _mm_prefetch((const char*)(l.craft(i + kAhead) + kCount), _MM_HINT_T0);
    if (i + kAheadVertices < l.count) {
        const Address c = l.craft(i + kAheadVertices);
        const int bytes = Count(c) * (int)sizeof(Vertex);
        for (int b = 0; b < bytes + 63 && b < (int)(kMaxVertices * sizeof(Vertex)); b += 64) _mm_prefetch((const char*)Vertices(c) + b, _MM_HINT_T0);
    }
}

bool SameAsSeen(const List& l) {
    if (!g_whole || g_seen_changes != TrailSite.changes || (int)g_seen.size() != l.count) return false;
    for (int i = 0; i < l.count; ++i) {
        if (i + kAhead < l.count) _mm_prefetch((const char*)(l.craft(i + kAhead) + kCount), _MM_HINT_T0);
        if (g_seen[i].craft != l.craft(i) || g_seen[i].count != Count(l.craft(i))) return false;
    }
    return true;
}

bool Build(const List& l, ID3D11DeviceContext* context, std::vector<Vertex>* copy = nullptr, std::vector<size_t>* starts = nullptr) {
    if (scene::Real(context) != g_context) Drop(), g_context = (ID3D11DeviceContext*)scene::Real(context);
    g_whole = false, g_used = 0;
    g_seen.resize(l.count);
    Joiner j{context};
    j.copy = copy, j.starts = starts;
    uint64_t crafts = 0, vertices = 0;
    bool ok = true;
    for (int i = 0; ok && i < l.count; ++i) {
        Prefetch(l, i);
        const Address c = l.craft(i);
        const int n = Count(c);
        g_seen[i] = {c, n};
        if (n < 3) continue;   // no triangle
        if (n > kMaxVertices) { ok = false; break; }
        ok = j.Strip(Vertices(c), n, c);
        ++crafts, vertices += n;
    }
    j.Close();
    if (!ok) return false;
    g_seen_changes = TrailSite.changes, g_whole = !scene::Recording();   // played, they hold places between two frames
    Add(g_total.crafts, crafts), Add(g_total.vertices, vertices);
    return true;
}

// ---- the engine's calls, through its own table

template <typename F>
F Table(Address slot) { return (F)At<Address>(g_base + slot); }
Address Context() {
    const Address renderer = At<Address>(At<Address>(g_base + sdk::glob::View_DeviceRegistryRoot), sdk::rt::ViewRegistry_owner);
    return Table<Address (*)(Address)>(sdk::glob::View_ContextSlot)(At<Address>(renderer, sdk::rt::ViewRenderer_context));
}
bool Backend() {
    const auto is = [](Address slot, Address fn) { return At<Address>(g_base + slot) == g_base + fn; };
    return is(sdk::glob::View_SetVertexBuffersSlot, sdk::fn::View_SetVertexBuffers) && is(sdk::glob::View_SetTopologySlot, sdk::fn::View_SetTopology) &&
           is(sdk::glob::View_DrawSlot, sdk::fn::Galaxy_draw) && is(sdk::glob::View_UploadSlot, sdk::fn::View_BufferUpload);
}
void Submit(Address context) {
    const auto bind = Table<void (*)(Address, int, const Address*, int, const int*, const int*)>(sdk::glob::View_SetVertexBuffersSlot);
    const auto topology = Table<void (*)(Address, int)>(sdk::glob::View_SetTopologySlot);
    const auto draw = Table<void (*)(Address, int, int)>(sdk::glob::View_DrawSlot);
    uint8_t object[sdk::rt::ViewBuffer_size] = {};   // the engine's buffer object, as far as binding reads it
    const Address b = (Address)object;
    At<int>(b, sdk::rt::ViewBuffer_stride) = kStride;
    At<int>(b, sdk::rt::ViewBuffer_count) = kMaxVertices;
    for (size_t i = 0; i < g_used; ++i) {
        if (g_chunks[i].vertices < 3) continue;
        At<ID3D11Buffer*>(b, sdk::rt::ViewBuffer_current) = g_chunks[i].buffer;
        bind(context, 1, &b, 0, nullptr, nullptr);
        topology(context, sdk::rt::ViewTrail_topology);
        draw(context, g_chunks[i].vertices, 0);
        Add(g_total.draws, 1);
    }
}
// Everything the engine binds before its loop, and none of the loop.
void Bind(Address manager) {
    int& n = At<int>(manager, sdk::rt::ViewCrafts_count);
    const int keep = n;
    n = 0;
    g_draw(manager);
    n = keep;
}
// The crafts' own buffers again hold what the engine would have written.
void Restore(const List& l) {
    const auto upload = Table<void (*)(Address, Address, const void*, int, int, int)>(sdk::glob::View_UploadSlot);
    const Address context = Context();
    for (int i = 0; i < l.count; ++i) {
        const Address c = l.craft(i);
        if (Count(c) <= 0) continue;
        upload(context, At<Address>(c, kBuffer), Vertices(c), Count(c), 0, 0);
    }
    Add(g_total.restored, l.count);
}

#include "perf_trail_check.inc"

#ifdef PERF_TRAIL_FAULTS
void FaultPrepare() {
    if (g_fail_create > 0) Drop();                       // so that one has to be created
    if (g_fail_map > 0) g_whole = false;                 // so that one has to be written
}
// After a failure: the crafts' own buffers hold the strips, and the engine's picture from them is the joined one's.
void FaultCheck(Address manager, const List& l, Address context, ID3D11DeviceContext* d3d) {
    const int create = g_fail_create.exchange(0), map = g_fail_map.exchange(0);
    ID3D11Device* device = nullptr;
    d3d->GetDevice(&device);
    CheckBuffers(l, d3d, device);
    if (Build(l, d3d)) CheckPicture(manager, context, d3d, device);
    g_whole = false;
    device->Release();
    g_fail_create = create, g_fail_map = map;
}
#else
void FaultPrepare() {}
void FaultCheck(Address, const List&, Address, ID3D11DeviceContext*) {}
#endif

void Skip(bool on) { InterlockedExchange(&TrailSite.skip, on); }

// A buffer could not be had: the engine's way, with its uploads, for a while. Restoring all crafts each frame would be
// far slower than what the engine does.
constexpr uint64_t kRestMs = 10'000;
constexpr int kFailures = 3;
int g_failures = 0;
uint64_t g_resting = 0;

std::atomic<uint64_t> g_calls{0};
std::atomic<bool> g_inside{false};
struct Inside {
    Inside() { g_inside.store(true, std::memory_order_relaxed), Add(g_calls, 1); }
    ~Inside() { g_inside.store(false, std::memory_order_release); }
};

void DrawDetour(Address manager) {
    const Inside inside;
    if (flock::Resident()) {   // the scene thread has them; Resident() gives them back when that has ended
        Skip(true);
        if (At<char>(g_base + sdk::glob::View_TrailsEnabled)) Bind(manager), fleet::Trails();
        else g_draw(manager);
        return;
    }
    const List l = Crafts(manager);
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (!Backend()) {   // another renderer: nothing here fits it
        static bool told = false;
        if (!told) told = true, Log("craft_trail_batch: not the DirectX 11 renderer, left alone");
        g_stale.store(false), Skip(false);
        return g_draw(manager);
    }
    if (mode != 1) {
        Skip(false);
        if (g_stale.load(std::memory_order_relaxed)) Restore(l), g_stale.store(false, std::memory_order_release);
        if (g_resting) state::Clear(state::Id::TrailRest);
        g_resting = 0, g_failures = 0;
        if (mode == 2 && At<char>(g_base + sdk::glob::View_TrailsEnabled)) Check(manager, l);
        else g_checking = false, Drop();
        return g_draw(manager);
    }
    if (g_resting) {
        if (GetTickCount64() < g_resting) return g_draw(manager);
        state::Clear(state::Id::TrailRest);
        g_resting = 0, g_failures = kFailures - 1;
    }
    g_checking = false;
    g_stale.store(true, std::memory_order_relaxed);
    Skip(true);
    if (!At<char>(g_base + sdk::glob::View_TrailsEnabled)) return g_draw(manager);
    const uint64_t start = __rdtsc();
    Bind(manager);
    const Address context = Context();
    ID3D11DeviceContext* const d3d = At<ID3D11DeviceContext*>(context, sdk::rt::ViewContext_d3d);
    FaultPrepare();
    if (d3d == g_context && !scene::Recording() && SameAsSeen(l)) Add(g_total.kept, 1);
    else if (!Build(l, d3d)) {
        Add(g_total.fallbacks, 1);
        Restore(l);
        if (++g_failures >= kFailures) {
            g_stale.store(false), Skip(false);
            g_resting = GetTickCount64() + kRestMs;
            state::Note(state::Id::TrailRest, state::Level::Waiting, "trail_buffer_retry_10s");
            Add(g_total.rests, 1);
        }
        FaultCheck(manager, l, context, d3d);
        return g_draw(manager);
    }
    g_failures = 0;
    Submit(context);
    if (g_used) g_empty = 0;
    else if (!g_chunks.empty() && ++g_empty > 600) Drop(), g_empty = 0;
    const uint64_t t = __rdtsc() - start;
    Add(g_total.frames, 1), Add(g_total.cycles, t);
    if (t > g_total.longest.load(std::memory_order_relaxed)) g_total.longest.store(t, std::memory_order_relaxed);
}

// ---- a craft's own buffer object

// As its constructor leaves it, but without the three buffers: the engine's upload adds one where it is missing, its
// destructor releases what there is.
Address Bare(Address context, int count, int stride) {
    const Address b = ((Address(*)(size_t))(g_base + sdk::kRvaEngineAlloc))(sdk::rt::ViewBuffer_size);
    memset((void*)b, 0, sdk::rt::ViewBuffer_size);
    for (int k = 0; k < (int)sdk::rt::ViewBuffer_arrays; ++k) At<Address>(b, k * sdk::rt::ViewBuffer_arraySize) = g_base + sdk::glob::View_BufferArrayVtable;
    At<int>(b, sdk::rt::ViewBuffer_stride) = stride;
    At<int>(b, sdk::rt::ViewBuffer_count) = count;
    At<char>(b, sdk::rt::ViewBuffer_dynamic) = 1;
    At<Address>(b, sdk::rt::ViewBuffer_frame) = At<Address>(context, sdk::rt::ViewContext_frame);
    return b;
}
Address (*g_make)(Address context, Address data, int count, int stride, char dynamic, Address name);
Address MakeDetour(Address context, Address data, int count, int stride, char dynamic, Address name) {
    if ((Address)_ReturnAddress() == g_base + sdk::glob::View_CraftMakeReturn && g_mode.load(std::memory_order_relaxed) == 1 && !data &&
        count == kMaxVertices && stride == kStride && dynamic) {
        Add(g_total.bare, 1);
        return Bare(context, count, stride);
    }
    return g_make(context, data, count, stride, dynamic, name);
}

struct Hook { Address rva; void* detour; void** original; };
const Hook kHooks[] = {{sdk::fn::View_TrailDraw, (void*)&DrawDetour, (void**)&g_draw},
                       {sdk::glob::View_TrailUploadSite, (void*)&TrailUploadSite, &TrailSite.native},
                       {sdk::fn::View_MakeVertexBuffer, (void*)&MakeDetour, (void**)&g_make}};

// The engine code this relies on, byte for byte: what is hooked, and what is taken for granted without a hook.
const struct { const char* name; Address rva; ptrdiff_t bytes; int64_t fingerprint; } kCode[] = {
    {"TrailDraw", sdk::fn::View_TrailDraw, sdk::rt::View_TrailDraw_bytes, sdk::rt::View_TrailDraw_fingerprint},
    {"TrailUpdate", sdk::fn::View_TrailUpdate, sdk::rt::View_TrailUpdate_bytes, sdk::rt::View_TrailUpdate_fingerprint},
    {"CraftFrame", sdk::fn::View_CraftFrame, sdk::rt::View_CraftFrame_bytes, sdk::rt::View_CraftFrame_fingerprint},
    {"CraftCtor", sdk::fn::View_CraftCtor, sdk::rt::View_CraftCtor_bytes, sdk::rt::View_CraftCtor_fingerprint},
    {"CraftDtor", sdk::fn::View_CraftDtor, sdk::rt::View_CraftDtor_bytes, sdk::rt::View_CraftDtor_fingerprint},
    {"SetVertexBuffers", sdk::fn::View_SetVertexBuffers, sdk::rt::View_SetVertexBuffers_bytes, sdk::rt::View_SetVertexBuffers_fingerprint},
    {"SetTopology", sdk::fn::View_SetTopology, sdk::rt::View_SetTopology_bytes, sdk::rt::View_SetTopology_fingerprint},
    {"DrawVertices", sdk::fn::Galaxy_draw, sdk::rt::View_DrawVertices_bytes, sdk::rt::View_DrawVertices_fingerprint},
    {"BufferUpload", sdk::fn::View_BufferUpload, sdk::rt::View_BufferUpload_bytes, sdk::rt::View_BufferUpload_fingerprint},
    {"MakeVertexBuffer", sdk::fn::View_MakeVertexBuffer, sdk::rt::View_MakeVertexBuffer_bytes, sdk::rt::View_MakeVertexBuffer_fingerprint},
    {"FreeVertexBuffer", sdk::fn::View_FreeVertexBuffer, sdk::rt::View_FreeVertexBuffer_bytes, sdk::rt::View_FreeVertexBuffer_fingerprint},
};
bool Same() {
    bool same = true;
    for (const auto& c : kCode) {
        uint32_t h = 2166136261u;
        const auto* p = (const uint8_t*)(g_base + c.rva);
        for (ptrdiff_t i = 0; i < c.bytes; ++i) h = (h ^ p[i]) * 16777619u;
        if (h == (uint32_t)c.fingerprint) continue;
        Log("craft trails: %s differs", c.name);
        same = false;
    }
    return same;
}

}  // namespace

void Install(uintptr_t base) {
    g_base = base;
    TrailSite.skip_to = (void*)(base + sdk::glob::View_TrailUploadDone);
    g_ready = Same();
    for (const Hook& h : kHooks) g_ready = g_ready && MH_CreateHook((void*)(base + h.rva), h.detour, h.original) == MH_OK;
    state::Check(state::Id::Trail, g_ready);
    Log("craft_trail_batch: %s", g_ready ? "engine code verified" : "unavailable (engine code differs or a hook failed)");
}

void Apply(int mode) {
    if (mode < 0 || mode > 2 || !g_ready) mode = 0;
    if (mode == g_mode.load()) return;
    if (!mode) {
        Drain();
        // A view with no subsequent draw cannot prove that the craft buffers
        // were restored. Keep the detours installed in their engine-path mode
        // rather than tearing them down while stale buffers may still exist.
        if (g_stale.load(std::memory_order_acquire)) {
            Log("craft_trail_batch: no draw completed; hooks remain installed for safe fallback");
            g_mode.store(0);
            return;
        }
    }
    bool hooked = true;
    for (const Hook& h : kHooks)
        hooked = (mode ? MH_QueueEnableHook((void*)(g_base + h.rva))
                       : MH_QueueDisableHook((void*)(g_base + h.rva))) == MH_OK && hooked;
    hooked = MH_ApplyQueued() == MH_OK && hooked;
    if (!hooked) {
        if (mode) for (const Hook& h : kHooks) MH_DisableHook((void*)(g_base + h.rva));
        g_ready = false;
        ::perf::state::Note(::perf::state::Id::Trail, ::perf::state::Level::Locked, "hook_switch");
        Log("craft_trail_batch: a hook could not be switched, left off");
        return;
    }
    g_mode.store(mode);   // the next draw does the rest, on the game's thread
}

void Drain() {
    g_mode.store(0);
    uint64_t seen = g_calls.load(), since = GetTickCount64();
    const uint64_t start = since;
    // no draw for two seconds: another view, or a window that is not drawn
    while (g_stale.load(std::memory_order_acquire) && GetTickCount64() - start < 30'000) {
        Sleep(5);
        const uint64_t now = g_calls.load();
        if (now != seen || g_inside.load(std::memory_order_acquire)) seen = now, since = GetTickCount64();
        else if (GetTickCount64() - since > 2'000) break;
    }
    for (int i = 0; i < 2'000 && g_inside.load(std::memory_order_acquire); ++i) Sleep(5);
}
bool Batched() { return g_ready && g_mode.load(std::memory_order_relaxed) == 1; }
void Touched() {
    InterlockedIncrement(&TrailSite.changes);
    g_stale.store(true, std::memory_order_relaxed);
}
void Shutdown() { Drop(); }
void Release() { Drop(); }

std::string Stats(double ms_per_cycle) {
    const Total& t = g_total;
    char buf[800];
    snprintf(buf, sizeof buf,
             "craft_trail_batch=%d(frames=%llu kept=%llu crafts=%llu vertices=%llu draws=%llu ms=%.1f longest=%.2f mb=%d bare=%llu restored=%llu fallbacks=%llu"
             " rests=%llu checked=%llu triangles=%llu mismatches=%llu buffers=%llu buffer_mismatches=%llu pictures=%llu pixels=%llu picture_mismatches=%llu"
             " reuses=%llu reuse_mismatches=%llu)",
             g_ready ? g_mode.load() : -1, t.frames.load(), t.kept.load(), t.crafts.load(), t.vertices.load(), t.draws.load(), t.cycles.load() * ms_per_cycle,
             t.longest.load() * ms_per_cycle, t.megabytes.load(), t.bare.load(), t.restored.load(), t.fallbacks.load(), t.rests.load(), t.checked.load(),
             t.triangles.load(), t.mismatches.load(), t.buffers.load(), t.buffer_mismatches.load(), t.pictures.load(), t.pixels.load(),
             t.picture_mismatches.load(), t.reuses.load(), t.reuse_mismatches.load());
    return buf;
}

}  // namespace perf::trails

#ifdef PERF_TRAIL_FAULTS
extern "C" __declspec(dllexport) void PerfTrailFault(int create, int map) {
    if (create < 0) {   // what happens before the plugin is unloaded, with the game going on
        CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD {
            const uint64_t start = GetTickCount64();
            perf::trails::Drain();
            perf::Log("craft trails: drained in %llu ms, stale=%d", GetTickCount64() - start, (int)perf::trails::g_stale.load());
            return 0;
        }, nullptr, 0, nullptr));
        return;
    }
    perf::trails::g_fail_create = create, perf::trails::g_fail_map = map;
}
#endif
