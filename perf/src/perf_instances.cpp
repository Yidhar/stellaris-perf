#include "perf_gpu_trace.hpp"
#include "scene/tiled.hpp"
#include "perf_instances.hpp"
#include "perf_exhaust.hpp"
#include "perf_fault.hpp"
#include "perf_instanced_shader.hpp"
#include "perf_mesh_retry.hpp"
#include "perf_pool.hpp"
#include "perf_scene.hpp"
#include "perf_fleet.hpp"
#include "perf_shader_cache.hpp"
#include "perf_turrets.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include "MinHook.h"

#include <d3d11_1.h>
#include <intrin.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace perf {
const ShaderCache& Shaders() {
    static const ShaderCache cache = [] {
        std::wstring dir = LogDirectory();   // <plugin folder>\logs
        const size_t cut = dir.find_last_of(L"\\/");
        return cut == std::wstring::npos ? ShaderCache() : ShaderCache(dir.substr(0, cut) + L"\\data\\shader_cache", PERF_VERSION);
    }();
    return cache;
}
}  // namespace perf

namespace perf::instances {
namespace {

using Address = uintptr_t;
using Count = unsigned long long;
Address g_base = 0;

template <typename T>
T& At(Address p, ptrdiff_t offset = 0) { return *(T*)(p + offset); }

constexpr int kItem = sdk::rt::MeshItem_size;
constexpr int kElement = 256;          // one object's constants in the large buffer: offsets are bound in steps of 256 bytes
constexpr int kExtra = kElement - 80;  // behind the matrix and the object's four values
constexpr int kInstances = 256;        // 64 KB, what a shader sees of a constant buffer
constexpr UINT kSmallBuffer = 1 << 20;   // a buffer up to this size is kept
constexpr int kLeast = 16;             // a shorter list is left to the engine
static_assert(sdk::rt::MeshConstants_size <= kElement && sdk::rt::MeshConstants_slot == 1 && sdk::rt::MeshList_size == 24);

// ---- the texts of the shaders, kept as the engine makes them

struct Text {
    std::string source;
    unsigned serial = 0;   // an address may be used again for another shader
};
std::mutex g_text_mutex;
std::unordered_map<void*, Text>* g_text = nullptr;
std::atomic<unsigned> g_text_serial{0};
using MakeShader = bool (*)(Address, Address, const char*, Address);
MakeShader g_make_vs, g_make_ps;

void Keep(Address program, ptrdiff_t offset, const char* s) {
    std::lock_guard<std::mutex> lock(g_text_mutex);
    void* shader = At<void*>(program, offset);
    if (!shader || !s) return;
    const unsigned serial = g_text_serial.fetch_add(1) + 1;
    (*g_text)[shader] = {strstr(s, "WorldMatrix") ? s : "", serial};   // the first of an object's constants; of others only that they came by
}
bool MakeVsHook(Address device, Address program, const char* s, Address x) {
    const bool made = g_make_vs(device, program, s, x);
    if (made) Keep(program, sdk::rt::MeshProgram_vertex, s), exhaust::ShaderText(At<void*>(program, sdk::rt::MeshProgram_vertex), s);
    return made;
}
bool MakePsHook(Address device, Address program, const char* s, Address x) {
    const bool made = g_make_ps(device, program, s, x);
    if (made) {
        Keep(program, sdk::rt::MeshProgram_pixel, s);
        if (s) scene::tiled::Tag(At<ID3D11PixelShader*>(program, sdk::rt::MeshProgram_pixel), s);
    }
    return made;
}
Text TextOf(Address shader) {
    std::lock_guard<std::mutex> lock(g_text_mutex);
    const auto i = g_text->find((void*)shader);
    return i != g_text->end() ? i->second : Text{};
}

// ---- a plugin that came late: some shaders were made before anyone read their texts. The engine makes them all again, once,
//      the way its console's `reloadfx all` does; it takes them from its own cache on the disk

enum { kInTime = 0, kLate = 1, kDone = 2 };
std::atomic<int> g_late{kInTime};
bool g_can_reload = false;

int Effects(Address& self, Address& device) {   // how many there are
    const Address at = At<Address>(g_base, sdk::glob::Mesh_Application), app = at ? At<Address>(at, 0) : 0;
    self = app ? At<Address>(app, sdk::rt::MeshApplication_effects) : 0, device = app ? At<Address>(app, sdk::rt::MeshApplication_device) : 0;
    return self && device ? At<int>(self, sdk::rt::MeshEffects_count) : 0;
}

// ---- state; all of it belongs to the game's thread unless it is atomic

using PassFn = void (*)(Address, Address, int, char, char);
using UploadFn = void (*)(Address, Address, const void*, int);
using BindFn = void (*)(Address, Address, int, int, int, int);
using StateFn = void (*)(Address, Address);
using TextureFn = void (*)(Address, int, Address, int, int, Address);
using VertexFn = void (*)(Address, int, Address, int, Address, Address);
using DrawFn = void (*)(Address, int, int, int);
PassFn g_pass;
UploadFn g_upload;
BindFn g_bind;
StateFn g_blend, g_depth, g_raster, g_set_program, g_index;
TextureFn g_texture;
VertexFn g_vertex;
DrawFn g_draw;

std::atomic<int> g_mode{0};
std::atomic<bool> g_inside{false}, g_stop{false};
std::atomic<bool> g_ready{false};
mesh_retry::Pass g_pass_owner;        // only changed by the settings worker
bool g_taken = false;   // our functions are in the engine's table

Address g_object_buffer = 0;           // the engine's constant buffer for one object
ID3D11Buffer* g_large = nullptr;
UINT g_large_bytes = 0;
ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;    // held through g_context1
ID3D11DeviceContext1* g_context1 = nullptr;
unsigned g_devices = 0;                // counts them: shaders belong to one
bool g_offsets = false;                // this device binds parts of a constant buffer
mesh_retry::Device g_device_probe;
int g_failures = 0;                    // in a row

enum State { kUnknown, kBuilding, kReady, kRefused, kRetryThread };
struct Program {
    unsigned traced{};
    std::atomic<int> state{kUnknown};
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    unsigned seen = ~0u;               // g_text_serial when the engine's shaders were last looked at
    Address engine_vs = 0, engine_ps = 0;
    unsigned vs_serial = 0, ps_serial = 0, device = 0;
    resource::Retry start;             // game thread; the compiler never touches this
};
std::unordered_map<Address, Program> g_programs;   // never shrinks: a compiling thread points into it
std::atomic<int> g_building{0};
mesh_retry::Starts g_starts_pending;

Address g_program = 0;                 // the engine's program in effect
Program* g_variant = nullptr;
bool g_ours = false;                   // our shaders are set instead of the program's
int g_first = 0, g_count = 0, g_stages = 0;   // the draws put together so far
int g_item = -1, g_item_stages = 0;    // what the engine bound last
int g_bound = -1, g_bound_stages = 0;
Address g_bound_context = 0;
struct Run { int first, count; uint32_t tag = 0; };   // tag: stands for all crafts of a class (perf_fleet.hpp)
int g_pass_index = 0;
uint32_t TagOf(Address item) {   // the engine leaves those four bytes as they come: only with an object of no size it is ours
    const uint32_t t = At<uint32_t>(item, sdk::rt::MeshItem_spare);
    if (!scene::Recording() || !fleet::Tagged(t)) return 0;
    const Count* w = &At<Count>(item, sdk::rt::MeshItem_world);
    return w[0] | w[1] | w[2] | w[3] | w[4] | w[5] ? 0 : t;
}
std::vector<Run> g_runs;
std::vector<unsigned char> g_leads, g_joins;
// Objects that stand for many turrets (perf_turrets.hpp) take several places in the buffer.
bool g_groups_here = false;            // this list has some
std::vector<turrets::Group> g_groups;  // per item; empty for an ordinary one
std::vector<int> g_starts;             // per item: its first place; one more at the end
std::vector<unsigned char> g_expanded;

struct Total {
    std::atomic<Count> passes{0}, objects{0}, calls{0}, merged{0}, single{0}, cycles{0}, fill{0}, fallbacks{0};
    std::atomic<Count> compared{0}, bytes{0}, painted{0}, different{0};
    std::atomic<int> ready{0}, refused{0}, cached{0}, compiled{0};
};
Total g_total;
void Add(std::atomic<Count>& a, Count n) { a.store(a.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }   // one writer

// ---- the constants and the neighbours

void Constants(Address item, unsigned char* o) {
    const Address mesh = At<Address>(item, sdk::rt::MeshItem_mesh), extra = At<Address>(mesh, sdk::rt::MeshObject_constants);
    memcpy(o, (void*)(item + sdk::rt::MeshItem_world), 64);
    memcpy(o + 64, (void*)(mesh + sdk::rt::MeshObject_values), 16);
    int n = extra ? At<int>(mesh, sdk::rt::MeshObject_constantBytes) : 0;
    n = n < 0 ? 0 : n > kExtra ? kExtra : n;
    if (n) memcpy(o + 80, (void*)extra, n);
    memset(o + 80 + n, 0, kExtra - n);
}

// The settings of the item's only part, or 0 when the item cannot stand in a joined draw: with more parts, those of one
// object come before the next object; without constants of its own the engine binds them for one stage only; bones have
// a buffer of their own.
Address PartOf(Address item) {
    const Address mesh = At<Address>(item, sdk::rt::MeshItem_mesh);
    const int level = At<int>(item, sdk::rt::MeshItem_level);
    if (level < 0 || level >= At<int>(mesh, sdk::rt::MeshObject_levelCount)) return 0;
    const Address levels = At<Address>(At<Address>(mesh, sdk::rt::MeshObject_asset), sdk::rt::MeshAsset_levels);
    if (!levels || At<int>(levels, level * sdk::rt::MeshLevel_size + sdk::rt::MeshLevel_count) != 1) return 0;
    if (!At<Address>(mesh, sdk::rt::MeshObject_constants) || At<Address>(mesh, sdk::rt::MeshObject_bones)) return 0;
    return At<Address>(At<Address>(mesh, sdk::rt::MeshObject_levels), level * sdk::rt::MeshLevel_size + sdk::rt::MeshLevel_parts);
}
// May b be drawn with the states the engine sets for a? Everything the pass reads of an item except the constants is equal
// (the generator of the SDK checks that the pass reads nothing else).
bool Alike(Address a, Address b) {
    if (TagOf(a) || TagOf(b)) return false;
    const Address pa = PartOf(a), pb = PartOf(b);
    if (!pa || !pb) return false;
    const Address x = At<Address>(a, sdk::rt::MeshItem_mesh), y = At<Address>(b, sdk::rt::MeshItem_mesh);
    const auto same = [&](auto type, ptrdiff_t offset) { return At<decltype(type)>(x, offset) == At<decltype(type)>(y, offset); };
    return At<int>(a, sdk::rt::MeshItem_level) == At<int>(b, sdk::rt::MeshItem_level) && same(Address{}, sdk::rt::MeshObject_asset) &&
           same((unsigned char)0, sdk::rt::MeshObject_alpha) && same(0, sdk::rt::MeshObject_textureSlot) &&
           !memcmp((void*)(x + sdk::rt::MeshObject_textures), (void*)(y + sdk::rt::MeshObject_textures), sdk::rt::MeshObject_textureCount * sizeof(void*)) &&
           (pa == pb || !memcmp((void*)pa, (void*)pb, sdk::rt::MeshPart_size));
}

// ---- all alike objects of a list together, while the scene thread draws
// In a list without alpha the order says nothing: the alike ones are put behind each other, wherever they stood, and one
// draw does for all of them. An object of several parts may join, too: every part is drawn for all, then the next.
bool g_grouped = false;                // this list is in our order
std::vector<unsigned char> g_ordered;  // its items
std::vector<Count> g_item_keys;
std::vector<int> g_item_group, g_group_at;
struct GroupSlot { Count key; int stamp, group; };
std::vector<GroupSlot> g_group_table(1 << 14);
int g_group_stamp = 0;

Count KeyOf(Address item) {   // of everything the pass reads of an item except the constants; 0: it joins nobody
    const Address mesh = At<Address>(item, sdk::rt::MeshItem_mesh), asset = At<Address>(mesh, sdk::rt::MeshObject_asset);
    const int level = At<int>(item, sdk::rt::MeshItem_level);
    if (level < 0 || level >= At<int>(mesh, sdk::rt::MeshObject_levelCount) || !At<Address>(mesh, sdk::rt::MeshObject_constants) || At<Address>(mesh, sdk::rt::MeshObject_bones)) return 0;
    const Address levels = At<Address>(asset, sdk::rt::MeshAsset_levels);
    if (!levels) return 0;
    const int parts = At<int>(levels, level * sdk::rt::MeshLevel_size + sdk::rt::MeshLevel_count);
    if (parts < 1 || parts > 64) return 0;
    Count h = 1469598103934665603ull;
    const auto mix = [&](Count v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 29; };
    mix(asset), mix((Count)level | (Count)At<unsigned char>(mesh, sdk::rt::MeshObject_alpha) << 32), mix((Count)At<int>(mesh, sdk::rt::MeshObject_textureSlot));
    for (int i = 0; i < sdk::rt::MeshObject_textureCount; ++i) mix(At<Address>(mesh, sdk::rt::MeshObject_textures + i * 8));
    const Address p = At<Address>(At<Address>(mesh, sdk::rt::MeshObject_levels), level * sdk::rt::MeshLevel_size + sdk::rt::MeshLevel_parts);
    static_assert(sdk::rt::MeshPart_size % 4 == 0);
    for (ptrdiff_t i = 0; i < parts * sdk::rt::MeshPart_size; i += 4) mix(At<uint32_t>(p, i));
    return h | 1;
}
bool AlikeWhole(Address a, Address b) {   // Alike, of several parts
    const Address x = At<Address>(a, sdk::rt::MeshItem_mesh), y = At<Address>(b, sdk::rt::MeshItem_mesh);
    const auto same = [&](auto type, ptrdiff_t offset) { return At<decltype(type)>(x, offset) == At<decltype(type)>(y, offset); };
    const int level = At<int>(a, sdk::rt::MeshItem_level);
    if (level != At<int>(b, sdk::rt::MeshItem_level) || !same(Address{}, sdk::rt::MeshObject_asset) || !same((unsigned char)0, sdk::rt::MeshObject_alpha) || !same(0, sdk::rt::MeshObject_textureSlot) ||
        memcmp((void*)(x + sdk::rt::MeshObject_textures), (void*)(y + sdk::rt::MeshObject_textures), sdk::rt::MeshObject_textureCount * sizeof(void*))) return false;
    const auto parts = [&](Address m) { return At<Address>(At<Address>(m, sdk::rt::MeshObject_levels), level * sdk::rt::MeshLevel_size + sdk::rt::MeshLevel_parts); };
    const int n = At<int>(At<Address>(At<Address>(x, sdk::rt::MeshObject_asset), sdk::rt::MeshAsset_levels), level * sdk::rt::MeshLevel_size + sdk::rt::MeshLevel_count);
    return parts(x) == parts(y) || !memcmp((void*)parts(x), (void*)parts(y), (size_t)n * sdk::rt::MeshPart_size);
}
// The items in our order, in memory of ours; 0: as they are.
Address Order(Address items, int n) {
    g_item_keys.resize(n + 1), g_item_group.resize(n), g_group_at.clear();
    if (!Threads().For(n, 512, [&](int from, int to, int) {
            for (int i = from; i < to; ++i) {
                if (i + 8 < to) {
                    const char* q = (const char*)At<Address>(items + (Address)(i + 8) * kItem, sdk::rt::MeshItem_mesh);
                    for (int k = 0x40; k <= 0x100; k += 0x40) _mm_prefetch(q + k, _MM_HINT_T0);
                }
                if (i + 4 < to) _mm_prefetch((const char*)At<Address>(At<Address>(items + (Address)(i + 4) * kItem, sdk::rt::MeshItem_mesh), sdk::rt::MeshObject_levels), _MM_HINT_T0);
                g_item_keys[i] = TagOf(items + (Address)i * kItem) ? 0 : KeyOf(items + (Address)i * kItem);
            }
        })) return 0;
    ++g_group_stamp;
    int groups = 0, last = -1;
    Count before = 0;
    for (int i = 0; i < n; ++i) {
        const Count key = g_item_keys[i];
        if (key && key == before) { g_item_group[i] = last, ++g_group_at[last]; continue; }
        int g = -1;
        if (key) {
            const size_t mask = g_group_table.size() - 1;
            size_t at = (key ^ key >> 31) & mask;
            while (g_group_table[at].stamp == g_group_stamp && g_group_table[at].key != key) at = (at + 1) & mask;
            GroupSlot& s = g_group_table[at];
            if (s.stamp != g_group_stamp) {
                if (groups > (int)mask / 2) return 0;
                s = {key, g_group_stamp, groups};
            } else g = s.group;
        }
        if (g < 0) g = groups++, g_group_at.push_back(0);
        g_item_group[i] = last = g, ++g_group_at[g], before = key;
    }
    if (groups == n) return 0;
    int at = 0;
    for (int& g : g_group_at) { const int m = g; g = at; at += m; }
    for (int i = 0; i < n; ++i) g_item_group[i] = g_group_at[g_item_group[i]]++;   // now: where it goes
    g_ordered.resize((size_t)n * kItem + 32);
    const Address to = ((Address)g_ordered.data() + 15) & ~(Address)15;
    if (!Threads().For(n, 1024, [&](int from, int end, int) {
            for (int i = from; i < end; ++i) memcpy((void*)(to + (Address)g_item_group[i] * kItem), (void*)(items + (Address)i * kItem), kItem);
        })) return 0;
    return to;
}

// ---- drawing

void BindItems(int first, int stages, int n) {
    if (n == 1 && first == g_bound && stages == g_bound_stages) return;
    const UINT at = (UINT)first * (kElement / 16), size = (UINT)n * (kElement / 16);
    if (stages & 2) g_context1->VSSetConstantBuffers1(sdk::rt::MeshConstants_slot, 1, &g_large, &at, &size);
    if (stages & 1) g_context1->PSSetConstantBuffers1(sdk::rt::MeshConstants_slot, 1, &g_large, &at, &size);
    g_bound = n == 1 ? first : -1, g_bound_stages = stages;
}
void EngineShaders() {
    if (!g_ours) return;
    g_context->VSSetShader((ID3D11VertexShader*)At<Address>(g_program, sdk::rt::MeshProgram_vertex), nullptr, 0);
    g_context->PSSetShader((ID3D11PixelShader*)At<Address>(g_program, sdk::rt::MeshProgram_pixel), nullptr, 0);
    g_ours = false;
}
void BindVariant() {
    g_context->VSSetShader(g_variant->vs, nullptr, 0);
    scene::Rewritten(g_variant->traced, false, g_variant->vs);
    g_context->PSSetShader(g_variant->ps, nullptr, 0);
    g_ours = true;
}
void Flush(Address c) {
    if (!g_count) return;
    const int n = g_count;
    g_count = 0;
    if (n > 1 && g_stages == 3 && g_variant && g_variant->state.load(std::memory_order_acquire) == kReady) {
        if (!g_ours) BindVariant();
        for (int i = 0; i < n; i += kInstances) {
            const int part = std::min(kInstances, n - i);
            BindItems(g_first + i, 3, part);
            g_context->DrawIndexedInstanced((UINT)At<int>(c, sdk::rt::Galaxy_indexCount), (UINT)part, 0, 0, 0);
            Add(g_total.calls, 1);
        }
        Add(g_total.merged, n);
        return;
    }
    EngineShaders();
    for (int i = 0; i < n; ++i) BindItems(g_first + i, g_stages, 1), g_draw(c, 0, 0, 0);
    Add(g_total.calls, n), Add(g_total.single, n);
}

void UploadHook(Address c, Address buffer, const void* data, int n) {
    if (buffer == g_object_buffer) return;   // already in the large buffer
    Flush(c);
    g_upload(c, buffer, data, n);
}
void BindHook(Address c, Address buffer, int stages, int slot, int a, int b) {
    if (buffer == g_object_buffer && (Address)_ReturnAddress() == g_base + sdk::glob::Mesh_BindReturn) {
        // the pass keeps the offset of the item it draws in its frame, which begins behind this call's return address
        g_item = (int)(At<Address>((Address)_AddressOfReturnAddress() + 8, sdk::rt::MeshPass_itemOffset) / kItem), g_item_stages = stages;
        return;
    }
    Flush(c);
    g_bind(c, buffer, stages, slot, a, b);
}
void BlendHook(Address c, Address s) { Flush(c), g_blend(c, s); }
void DepthHook(Address c, Address s) { Flush(c), g_depth(c, s); }
void RasterHook(Address c, Address s) { Flush(c), g_raster(c, s); }
void IndexHook(Address c, Address s) { Flush(c), g_index(c, s); }
void TextureHook(Address c, int n, Address t, int stages, int slot, Address samplers) { Flush(c), g_texture(c, n, t, stages, slot, samplers); }
void VertexHook(Address c, int n, Address a, int b, Address d, Address e) { Flush(c), g_vertex(c, n, a, b, d, e); }
void DrawHook(Address c, int, int, int) {
    const Run r = g_runs[g_item];
    g_bound_context = c;
    if (r.tag) {
        Flush(c);
        const bool ready = g_item_stages == 3 && g_variant && g_variant->state.load(std::memory_order_acquire) == kReady;
        if (!ready) EngineShaders();
        else if (!g_ours) BindVariant();
        fleet::Hulls(g_pass_index, (int)(r.tag >> 8 & 0xffff), (int)(r.tag & 0xff), g_item_stages, (uint32_t)At<int>(c, sdk::rt::Galaxy_indexCount), ready);
        g_bound = -1;   // the scene thread binds others there
        return;
    }
    if (g_count && r.first == g_first + g_count && g_item_stages == g_stages && g_count + r.count <= kInstances) {
        g_count += r.count;
        return;
    }
    Flush(c);
    g_first = r.first, g_count = r.count, g_stages = g_item_stages;
}

// ---- the shaders

struct Job {
    Program* to;
    std::string vs, ps;
    UINT flags;
    ID3D11Device* device;
};
template <typename Shader, typename Make>
bool MakeShaderFrom(const std::string& source, bool pixel, UINT flags, Shader** out, Make make, bool& cached, std::string& why) {
    if (fault::On(fault::kShader)) return why = "refused for the test", false;
    std::vector<uint8_t> code;
    if (Shaders().Load(source, pixel, flags, code) && SUCCEEDED(make(code.data(), code.size(), out))) return cached = true;
    gpu_trace::Step(gpu_trace::Track::Compile, pixel ? "mesh.compile.ps" : "mesh.compile.vs");
    ID3DBlob* b = shaders::build(source, pixel, flags, why);
    if (!b) return false;
    const HRESULT hr = make(b->GetBufferPointer(), b->GetBufferSize(), out);
    gpu_trace::Step(gpu_trace::Track::Compile, pixel ? "mesh.create.ps" : "mesh.create.vs", hr, b->GetBufferSize());
    const bool made = SUCCEEDED(hr);
    if (made) Shaders().Store(source, pixel, flags, b->GetBufferPointer(), b->GetBufferSize());
    else why = "the driver refused it";
    b->Release();
    return made;
}
DWORD WINAPI Build(void* p) {
    Job* j = (Job*)p;
    gpu_trace::Step(gpu_trace::Track::Compile, "mesh.pair.begin");
    std::string why;
    bool cached_vs = false, cached_ps = false;
    const ULONGLONG t = GetTickCount64();
    const bool ok = !g_stop &&
                    MakeShaderFrom(j->vs, false, j->flags, &j->to->vs, [&](const void* c, size_t n, ID3D11VertexShader** o) { return j->device->CreateVertexShader(c, n, nullptr, o); }, cached_vs, why) &&
                    !g_stop &&
                    MakeShaderFrom(j->ps, true, j->flags, &j->to->ps, [&](const void* c, size_t n, ID3D11PixelShader** o) { return j->device->CreatePixelShader(c, n, nullptr, o); }, cached_ps, why);
    gpu_trace::Step(gpu_trace::Track::Compile, "mesh.pair.end", ok ? S_OK : E_FAIL, cached_vs + 2u * cached_ps);
    (ok ? g_total.ready : g_total.refused)++;
    if (!ok && !g_stop) state::Note(state::Id::MeshPair, state::Level::Partial, "shader_build");
    if (ok) (cached_vs && cached_ps ? g_total.cached : g_total.compiled)++;
    Log("mesh_instances: shader pair %s after %llu ms%s%s", ok ? cached_vs && cached_ps ? "read from disk" : "compiled" : "stays the engine's", GetTickCount64() - t, why.empty() ? "" : ": ", why.c_str());
    if (ok) scene::tiled::Tag(j->to->ps, j->ps);
    j->to->state.store(ok ? kReady : kRefused, std::memory_order_release);
    j->device->Release();
    delete j;
    g_building.fetch_sub(1, std::memory_order_release);   // the last thing done with the plugin's data
    return 0;
}
void Forget(Program& q) {   // not while it is being built
    if (q.vs) q.vs->Release();
    if (q.ps) q.ps->Release();
    q.vs = nullptr, q.ps = nullptr;
    const int was = q.state.load(std::memory_order_relaxed);
    if (was == kReady) g_total.ready--;   // the statistics tell how it is now
    if (was == kRefused && --g_total.refused == 0) state::Clear(state::Id::MeshPair);
    g_starts_pending.finish(q.start);
    q.state.store(kUnknown, std::memory_order_relaxed);
}
void Prepare(Address program, Program& q) {
    if (g_building.load() >= 2 || g_stop) return;   // asked again by the next pass
    const Text v = TextOf(At<Address>(program, sdk::rt::MeshProgram_vertex)), p = TextOf(At<Address>(program, sdk::rt::MeshProgram_pixel));
    q.engine_vs = At<Address>(program, sdk::rt::MeshProgram_vertex), q.engine_ps = At<Address>(program, sdk::rt::MeshProgram_pixel);
    q.vs_serial = v.serial, q.ps_serial = p.serial, q.device = g_devices;
    if (!v.serial || !p.serial) Missed();
    if (v.source.empty() || p.source.empty()) {
        g_starts_pending.finish(q.start);
        q.state = kRefused;
        g_total.refused++;
        state::Note(state::Id::MeshPair, state::Level::Partial, v.serial && p.serial ? "shader_format" : "shader_text");
        Log("mesh_instances: a shader pair stays the engine's: %s", v.serial && p.serial ? "its text is of another form" : "its text was not seen");
        return;
    }
    q.state = kBuilding;
    g_building++;
    g_device->AddRef();
    Job* job = new Job{&q, v.source, p.source, (UINT)At<int>(g_base, sdk::glob::Mesh_CompileFlags), g_device};
    const HANDLE h = CreateThread(nullptr, 0, &Build, job, 0, nullptr);
    if (h) {
        g_starts_pending.finish(q.start);
        SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(h);
        return;
    }
    const auto error = GetLastError();
    g_device->Release();
    delete job;
    g_building--;
    const auto now = GetTickCount64();
    if (g_starts_pending.failed(q.start, now)) {
        q.state = kRetryThread;
        Log("mesh_instances: shader thread failed (%lu); retry %u in %llu ms on demand",
            error, q.start.failures(), q.start.until() - now);
    } else {
        q.state = kRefused;
        g_total.refused++;
        Log("mesh_instances: shader thread failed (%lu), retry limit for this pair", error);
    }
}
void ProgramHook(Address c, Address program) {
    Flush(c), EngineShaders();
    g_program = program, g_variant = program ? &g_programs[program] : nullptr;
    if (Program* q = g_variant) {
        const unsigned serial = g_text_serial.load(std::memory_order_acquire);
        const int state = q->state.load(std::memory_order_acquire);
        const Address vs = At<Address>(program, sdk::rt::MeshProgram_vertex), ps = At<Address>(program, sdk::rt::MeshProgram_pixel);
        if (state != kUnknown && (q->seen != serial || q->engine_vs != vs || q->engine_ps != ps || q->device != g_devices)) {
            // shaders were made since: are these still the ones the pair was built from?
            const bool same = q->engine_vs == vs && q->engine_ps == ps && q->device == g_devices && TextOf(vs).serial == q->vs_serial && TextOf(ps).serial == q->ps_serial;
            if (same) q->seen = serial;
            else if (state == kBuilding) g_variant = nullptr;   // built for others: looked at again when it is done
            else Forget(*q);
        }
        if (g_variant) {
            const auto s = q->state.load(std::memory_order_relaxed);
            if (s == kUnknown || (s == kRetryThread && q->start.due(GetTickCount64()))) {
                q->seen = serial;
                Prepare(program, *q);
            }
        }
    }
    g_set_program(c, program);
}

// ---- the pass

struct Entry {
    Address slot, engine;
    void* mine;
    void** original;
};
const Entry kTable[] = {
    {sdk::glob::Mesh_UploadSlot, sdk::fn::Mesh_Upload, (void*)&UploadHook, (void**)&g_upload},
    {sdk::glob::Mesh_BindSlot, sdk::fn::Mesh_BindConstants, (void*)&BindHook, (void**)&g_bind},
    {sdk::glob::Mesh_BlendSlot, sdk::fn::Mesh_SetBlend, (void*)&BlendHook, (void**)&g_blend},
    {sdk::glob::Mesh_DepthSlot, sdk::fn::Mesh_SetDepth, (void*)&DepthHook, (void**)&g_depth},
    {sdk::glob::Mesh_RasterSlot, sdk::fn::Mesh_SetRaster, (void*)&RasterHook, (void**)&g_raster},
    {sdk::glob::Mesh_ProgramSlot, sdk::fn::Mesh_SetProgram, (void*)&ProgramHook, (void**)&g_set_program},
    {sdk::glob::Mesh_IndexSlot, sdk::fn::Mesh_SetIndexBuffer, (void*)&IndexHook, (void**)&g_index},
    {sdk::glob::Mesh_TextureSlot, sdk::fn::Mesh_SetTextures, (void*)&TextureHook, (void**)&g_texture},
    {sdk::glob::Mesh_VertexSlot, sdk::fn::View_SetVertexBuffers, (void*)&VertexHook, (void**)&g_vertex},
    {sdk::glob::Mesh_DrawSlot, sdk::fn::Galaxy_drawIndexed, (void*)&DrawHook, (void**)&g_draw},
};
bool EngineTable() {   // the DX11 renderer, and nobody else's functions in it
    for (const Entry& e : kTable)
        if (At<Address>(g_base, e.slot) != g_base + e.engine) return false;
    return true;
}
struct Taken {
    Taken() { for (const Entry& e : kTable) At<void*>(g_base, e.slot) = e.mine; g_taken = true; }
    ~Taken() { for (const Entry& e : kTable) At<Address>(g_base, e.slot) = g_base + e.engine; g_taken = false; }
};

// The engine draws this pass. After many failures in a row it draws all of them for ten seconds, and then one is tried again.
constexpr int kGiveUp = 60;
ULONGLONG g_rest = 0;
bool Resting() { return g_failures >= kGiveUp && GetTickCount64() < g_rest; }
void Failed(const char* what) {
    Add(g_total.fallbacks, 1);
    if (g_failures++ == 0) Log("mesh_instances: %s; the engine draws", what);
    if (g_failures == kGiveUp) Log("mesh_instances: %d failures in a row, tried again every ten seconds from now on", kGiveUp);
    if (g_failures >= kGiveUp) {
        state::Note(state::Id::MeshRest, state::Level::Waiting, what);
        g_rest = GetTickCount64() + 10000;
    }
}
bool Device(Address self) {
    const auto of = (Address (*)(Address))(At<Address>(g_base, sdk::glob::View_ContextSlot));
    auto* c = (ID3D11DeviceContext*)((Address (*)(Address))(g_base + sdk::fn::Mesh_Context))(of(At<Address>(self, sdk::rt::ViewRenderer_context)));
    void* const real = c ? scene::Real(c) : nullptr;
    const bool new_generation = g_device_probe.change(real);
    if (c != g_context || new_generation) {
        if (g_context1) g_context1->Release();
        g_context1 = nullptr, g_offsets = false, g_device = nullptr, g_context = c;
        // A wrapper change requires a fresh Context1, not a new shader
        // generation or a fresh retry budget. A missing context is no probe.
        if (!real || new_generation) {
            if (g_large) g_large->Release();
            g_large = nullptr, g_large_bytes = 0;
        }
        if (new_generation) gpu_trace::Step(gpu_trace::Track::Device, "mesh.device", 0, ++g_devices);
    }
    if (!real) return false;
    if (!g_offsets) {
        const auto now = GetTickCount64();
        if (!g_device_probe.due(now)) return false;
        g_offsets = g_device_probe.probe(c, g_device, g_context1, now);
        if (g_offsets) Log("mesh_instances: the device binds constant buffers by offset");
        else if (g_device_probe.refused)
            Log("mesh_instances: device %s; native until the context changes",
                g_device_probe.retry.exhausted() ? "retry limit" : "has no usable constant buffer offsets");
        else Log("mesh_instances: device query failed; retry %u in %llu ms on demand",
                 g_device_probe.retry.failures(), g_device_probe.retry.until() - now);
    }
    return g_offsets && !fault::On(fault::kOffsets);
}
bool Room(UINT bytes) {
    if (fault::On(fault::kBuffer)) return false;
    // after a great battle the buffer would stay as large as it was, and every small pass would have all of it replaced
    static int spare = 0;
    spare = g_large_bytes > kSmallBuffer && bytes < g_large_bytes / 8 ? spare + 1 : 0;
    if (g_large && g_large_bytes >= bytes && spare < 1000) return true;
    if (g_large) g_large->Release(), g_large = nullptr;
    spare = 0;
    D3D11_BUFFER_DESC d{};
    d.ByteWidth = g_large_bytes = (bytes + bytes / 4 + 0xffff) & ~0xffffu;
    d.Usage = D3D11_USAGE_DYNAMIC, d.BindFlags = D3D11_BIND_CONSTANT_BUFFER, d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    const HRESULT hr = g_device->CreateBuffer(&d, nullptr, &g_large);
    gpu_trace::Step(gpu_trace::Track::Device, "mesh.constants", hr, d.ByteWidth);
    if (SUCCEEDED(hr)) return true;
    g_large = nullptr, g_large_bytes = 0;
    return false;
}

int Places(Address items, int n) {   // how many objects the list stands for
    g_groups_here = false;
    if (!turrets::Any()) return n;
    g_groups.assign(n, {});
    g_starts.resize((size_t)n + 1);
    int at = 0;
    for (int i = 0; i < n; ++i) {
        g_starts[i] = at;
        const turrets::Group g = turrets::Of(At<Address>(items + (Address)i * kItem, sdk::rt::MeshItem_mesh));
        at += std::max(g.count, 1);
        if (g.count) g_groups[i] = g, g_groups_here = true, turrets::Look(g);
    }
    g_starts[n] = at;
    return at;
}
void FillGroups(Address items, int from, int to, char* out) {   // from and to: places
    alignas(16) unsigned char o[kElement];
    for (int i = (int)(std::upper_bound(g_starts.begin(), g_starts.end(), from) - g_starts.begin()) - 1; from < to; from = g_starts[++i]) {
        const Address item = items + (Address)i * kItem;
        if (from == g_starts[i]) g_joins[i] = i && (g_grouped ? !TagOf(item - kItem) && !TagOf(item) && KeyOf(item - kItem) && KeyOf(item) && AlikeWhole(item - kItem, item) : Alike(item - kItem, item));
        Constants(item, o);
        char* d = out + (size_t)from * kElement;
        if (g_groups[i].count) {
            turrets::Worlds(g_groups[i], from - g_starts[i], std::min(to, g_starts[i + 1]) - from, d, kElement, o + 64);
            continue;
        }
        for (int k = 0; k < kElement / 16; ++k) _mm_stream_si128((__m128i*)d + k, ((const __m128i*)o)[k]);
    }
    _mm_sfence();
}
// The engine draws: every turret as an item of its own.
void EnginePass(Address self, Address camera, int pass, char a, char alpha, Address list) {
    if (!g_groups_here) return g_pass(self, camera, pass, a, alpha);
    static_assert(sdk::rt::MeshItem_world == 16 && kItem == 80);   // what follows a matrix is the head of the next item
    const Address items = At<Address>(list, sdk::rt::CPdxArray_data);
    const int n = At<int>(list, sdk::rt::CPdxArray_count), places = g_starts[n];
    g_expanded.resize((size_t)places * kItem + 16);
    unsigned char* out = g_expanded.data();
    for (int i = 0; i < n; ++i) {
        unsigned char* d = out + (size_t)g_starts[i] * kItem;
        alignas(16) unsigned char head[16];
        memcpy(head, (void*)(items + (Address)i * kItem), 16);
        memcpy(d, (void*)(items + (Address)i * kItem), kItem);
        if (g_groups[i].count) turrets::Worlds(g_groups[i], 0, g_groups[i].count, (char*)d + 16, kItem, head);
    }
    At<Address>(list, sdk::rt::CPdxArray_data) = (Address)out, At<int>(list, sdk::rt::CPdxArray_count) = places;
    g_pass(self, camera, pass, a, alpha);
    At<Address>(list, sdk::rt::CPdxArray_data) = items, At<int>(list, sdk::rt::CPdxArray_count) = n;
}

void Fill(Address items, int from, int to, int n, char* out) {
    alignas(16) unsigned char o[kElement];
    const auto key_of = [](Address item) { return TagOf(item) ? 0 : KeyOf(item); };
    Count before = g_grouped && from ? key_of(items + (Address)(from - 1) * kItem) : 0;
    for (int i = from; i < to; ++i) {
        if (i + 8 < n) {
            const char* q = (const char*)At<Address>(items + (Address)(i + 8) * kItem, sdk::rt::MeshItem_mesh);
            for (int k = 0x40; k <= 0x100; k += 0x40) _mm_prefetch(q + k, _MM_HINT_T0);
        }
        if (i + 4 < n) {
            const Address q = At<Address>(items + (Address)(i + 4) * kItem, sdk::rt::MeshItem_mesh);
            const char* e = (const char*)At<Address>(q, sdk::rt::MeshObject_constants);
            _mm_prefetch(e, _MM_HINT_T0), _mm_prefetch(e + 64, _MM_HINT_T0), _mm_prefetch(e + 128, _MM_HINT_T0);
            _mm_prefetch((const char*)At<Address>(q, sdk::rt::MeshObject_levels), _MM_HINT_T0);
        }
        Constants(items + (Address)i * kItem, o);
        const __m128i* s = (const __m128i*)o;
        __m128i* d = (__m128i*)(out + (size_t)i * kElement);
        for (int k = 0; k < kElement / 16; ++k) _mm_stream_si128(d + k, s[k]);   // write-combined memory
        const Address item = items + (Address)i * kItem;
        if (!g_grouped) g_joins[i] = i && Alike(item - kItem, item);
        else {
            const Count key = key_of(item);
            g_joins[i] = key && key == before && AlikeWhole(item - kItem, item);
            before = key;
        }
    }
    _mm_sfence();
}

bool Pass(Address self, Address camera, int pass, char a, char alpha, Address list, int n, int places) {   // false: nothing was drawn
    if (!Room((UINT)places * kElement)) return Failed("no large constant buffer"), false;
    D3D11_MAPPED_SUBRESOURCE m{};
    if (fault::On(fault::kMap) || FAILED(g_context->Map(g_large, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return Failed("the constant buffer cannot be mapped"), false;
    const Count t = __rdtsc();
    const Address items = At<Address>(list, sdk::rt::CPdxArray_data);
    g_joins.resize(n);
    if (uint64_t* keys = scene::Keys(m.pData, places, kElement)) {
        for (int i = 0; i < n; ++i) {
            if (g_groups_here && g_groups[i].count) turrets::Names(g_groups[i], 0, g_starts[i + 1] - g_starts[i], keys + g_starts[i]);
            else {   // with what it is: something else may have come to lie at the same address
                const Address item = items + (Address)i * kItem, mesh = At<Address>(item, sdk::rt::MeshItem_mesh);
                keys[g_groups_here ? g_starts[i] : i] = TagOf(item) ? 0 : (mesh ^ At<Address>(mesh, sdk::rt::MeshObject_asset) * 0x9E3779B97F4A7C15ull) & ~(1ull << 63);
            }
        }
    }
    const bool filled = Threads().For(places, 256, [&](int from, int to, int) {
        if (fault::On(fault::kChunk) && !from) RaiseException(0xE0000001, 0, 0, nullptr);
        g_groups_here ? FillGroups(items, from, to, (char*)m.pData) : Fill(items, from, to, n, (char*)m.pData);
    });
    g_context->Unmap(g_large, 0);
    Add(g_total.fill, __rdtsc() - t);
    if (!filled) return Failed("an object could not be read"), false;
    if (g_failures >= kGiveUp) {
        state::Clear(state::Id::MeshRest);
        Log("mesh_instances: drawing again");
    }
    g_failures = 0;
    Add(g_total.passes, 1), Add(g_total.objects, places);
    // the engine walks a list with the first object of each run only, and sets the states for those
    g_runs.clear(), g_leads.clear();
    for (int i = 0; i < n; ++i) {
        const int first = g_groups_here ? g_starts[i] : i, count = g_groups_here ? g_starts[i + 1] - first : 1;
        if (g_joins[i]) { g_runs.back().count += count; continue; }
        g_runs.push_back({first, count, TagOf(items + (Address)i * kItem)});
        const size_t z = g_leads.size();
        g_leads.resize(z + kItem);
        memcpy(g_leads.data() + z, (void*)(items + (Address)i * kItem), kItem);
    }
    g_bound = -1, g_count = 0, g_item = -1, g_program = 0, g_variant = nullptr, g_ours = false, g_bound_context = 0;
    At<Address>(list, sdk::rt::CPdxArray_data) = (Address)g_leads.data(), At<int>(list, sdk::rt::CPdxArray_count) = (int)g_runs.size();
    {
        const Taken taken;
        g_pass(self, camera, pass, a, alpha);
        if (g_bound_context) Flush(g_bound_context), EngineShaders();
    }
    if (g_bound_context) g_bind(g_bound_context, g_object_buffer, 3, sdk::rt::MeshConstants_slot, 0x1c, -1);   // as the engine leaves it
    At<Address>(list, sdk::rt::CPdxArray_data) = items, At<int>(list, sdk::rt::CPdxArray_count) = n;
    return true;
}

#include "perf_picture_check.inc"

void PassHook(Address self, Address camera, int pass, char a, char alpha) {
    const int mode = g_mode.load(std::memory_order_relaxed);
    const Address list = g_base + (alpha ? sdk::glob::Mesh_AlphaLists : sdk::glob::Mesh_Lists) + (Address)pass * sdk::rt::MeshList_size;
    const int n = At<int>(list, sdk::rt::CPdxArray_count);
    if (g_taken) return g_pass(self, camera, pass, a, alpha);
    struct Back {   // the engine's own list again, whatever happens
        Address list, items = 0;
        ~Back() { if (items) At<Address>(list, sdk::rt::CPdxArray_data) = items; g_grouped = false; }
    } back{list};
    if (!alpha && mode == 1 && n >= 16 && scene::Recording() && !Resting()) {
        const Address items = At<Address>(list, sdk::rt::CPdxArray_data);
        if (const Address mine = Order(items, n)) back.items = items, At<Address>(list, sdk::rt::CPdxArray_data) = mine, g_grouped = true;
    }
    const int places = n > 0 ? Places(At<Address>(list, sdk::rt::CPdxArray_data), n) : 0;
    if (n <= 0) g_groups_here = false;
    const auto engine = [&] { EnginePass(self, camera, pass, a, alpha, list); };
    if (!mode || places < (scene::Recording() ? 1 : kLeast) || Resting()) return engine();
    g_inside.store(true, std::memory_order_release);
    g_pass_index = pass;
    const Count t = __rdtsc();
    g_object_buffer = At<Address>(g_base, sdk::glob::Mesh_ObjectBuffer);
    static unsigned turn = 0;
    if (g_mode.load() && EngineTable() && g_object_buffer && At<int>(g_object_buffer, sdk::rt::MeshBuffer_count) * 4 == sdk::rt::MeshConstants_size && Device(self)) {
        if (mode == 2 && !g_building && ++turn % 17 == 0) {
            Twice(engine, [&] { if (!Pass(self, camera, pass, a, alpha, list, n, places)) engine(); });
        } else if (!Pass(self, camera, pass, a, alpha, list, n, places)) engine();
        Add(g_total.cycles, __rdtsc() - t);
    } else engine();
    g_inside.store(false, std::memory_order_release);
}

struct Code {
    const char* name;
    Address rva;
    ptrdiff_t bytes;
    int64_t fingerprint;
};
const Code kCode[] = {
    {"Pass", sdk::fn::Mesh_Pass, sdk::rt::Mesh_Pass_bytes, sdk::rt::Mesh_Pass_fingerprint},
    {"MakeVertexShader", sdk::fn::Mesh_MakeVertexShader, sdk::rt::Mesh_MakeVertexShader_bytes, sdk::rt::Mesh_MakeVertexShader_fingerprint},
    {"MakePixelShader", sdk::fn::Mesh_MakePixelShader, sdk::rt::Mesh_MakePixelShader_bytes, sdk::rt::Mesh_MakePixelShader_fingerprint},
    {"Context", sdk::fn::Mesh_Context, sdk::rt::Mesh_Context_bytes, sdk::rt::Mesh_Context_fingerprint},
    {"Upload", sdk::fn::Mesh_Upload, sdk::rt::Mesh_Upload_bytes, sdk::rt::Mesh_Upload_fingerprint},
    {"BindConstants", sdk::fn::Mesh_BindConstants, sdk::rt::Mesh_BindConstants_bytes, sdk::rt::Mesh_BindConstants_fingerprint},
    {"SetBlend", sdk::fn::Mesh_SetBlend, sdk::rt::Mesh_SetBlend_bytes, sdk::rt::Mesh_SetBlend_fingerprint},
    {"SetDepth", sdk::fn::Mesh_SetDepth, sdk::rt::Mesh_SetDepth_bytes, sdk::rt::Mesh_SetDepth_fingerprint},
    {"SetRaster", sdk::fn::Mesh_SetRaster, sdk::rt::Mesh_SetRaster_bytes, sdk::rt::Mesh_SetRaster_fingerprint},
    {"SetProgram", sdk::fn::Mesh_SetProgram, sdk::rt::Mesh_SetProgram_bytes, sdk::rt::Mesh_SetProgram_fingerprint},
    {"SetIndexBuffer", sdk::fn::Mesh_SetIndexBuffer, sdk::rt::Mesh_SetIndexBuffer_bytes, sdk::rt::Mesh_SetIndexBuffer_fingerprint},
    {"SetTextures", sdk::fn::Mesh_SetTextures, sdk::rt::Mesh_SetTextures_bytes, sdk::rt::Mesh_SetTextures_fingerprint},
    {"DrawIndexed", sdk::fn::Galaxy_drawIndexed, sdk::rt::Mesh_DrawIndexed_bytes, sdk::rt::Mesh_DrawIndexed_fingerprint},
    {"SetVertexBuffers", sdk::fn::View_SetVertexBuffers, sdk::rt::Mesh_SetVertexBuffers_bytes, sdk::rt::Mesh_SetVertexBuffers_fingerprint},
};
const Code kReload = {"ReloadEffects", sdk::fn::Mesh_ReloadEffects, sdk::rt::Mesh_ReloadEffects_bytes, sdk::rt::Mesh_ReloadEffects_fingerprint};
bool Same(const Code& c) {
    uint32_t h = 2166136261u;
    const auto* p = (const uint8_t*)(g_base + c.rva);
    for (ptrdiff_t i = 0; i < c.bytes; ++i) h = (h ^ p[i]) * 16777619u;
    return h == (uint32_t)c.fingerprint;
}
bool Same() {
    bool same = true;
    for (const Code& c : kCode) {
        if (Same(c)) continue;
        Log("mesh_instances: %s differs", c.name);
        same = false;
    }
    return same;
}
bool Hook(Address rva, void* detour, void** original) { return MH_CreateHook((void*)(g_base + rva), detour, original) == MH_OK; }
bool Enable(Address rva) { return MH_EnableHook((void*)(g_base + rva)) == MH_OK; }

}  // namespace

void InstallEarly(uintptr_t base) {
    g_base = base;
    if (!Same()) {
        state::Note(state::Id::MeshPass, state::Level::Locked, "engine_layout");
        Log("mesh_instances: unavailable (engine code differs)");
        return;
    }
    g_can_reload = Same(kReload);
    g_text = new std::unordered_map<void*, Text>;   // lives as long as the game: a late call may still look at it
    for (const Entry& e : kTable) *e.original = (void*)(base + e.engine);
    g_ready = Hook(sdk::fn::Mesh_MakeVertexShader, (void*)&MakeVsHook, (void**)&g_make_vs) && Hook(sdk::fn::Mesh_MakePixelShader, (void*)&MakePsHook, (void**)&g_make_ps) &&
              Hook(sdk::fn::Mesh_Pass, (void*)&PassHook, (void**)&g_pass) && Enable(sdk::fn::Mesh_MakeVertexShader) && Enable(sdk::fn::Mesh_MakePixelShader);
    if (!g_ready) state::Note(state::Id::MeshPass, state::Level::Locked, "hook_install");
    Log("mesh_instances: %s", g_ready ? "engine code verified, the texts of the shaders are kept" : "unavailable (a hook failed)");
}

}  // namespace perf::instances
namespace perf::fleet {
using namespace instances;
bool Usable() { return g_ready && g_mode.load(std::memory_order_relaxed) == 1 && g_offsets && !g_failures; }
uint64_t LookOf(uintptr_t mesh, unsigned char* e) {
    alignas(16) unsigned char item[kItem] = {};
    At<Address>((Address)item, sdk::rt::MeshItem_mesh) = mesh;
    Constants((Address)item, e);
    memset(e, 0, 64), memset(e + 68, 0, 4), memset(e + 76, 0, 4), memset(e + 88, 0, 4);   // place, age; the engine leaves the second and fourth value as they come
    Count h = 1469598103934665603ull;
    const int levels = At<int>(mesh, sdk::rt::MeshObject_levelCount);
    if (levels < 1 || levels > kLevels) return 0;
    for (int l = 0; l < levels; ++l) {
        At<int>((Address)item, sdk::rt::MeshItem_level) = l;
        const Count k = KeyOf((Address)item);
        if (!k) return 0;
        h = (h ^ k) * 1099511628211ull, h ^= h >> 29;
    }
    for (int i = 64; i < kElement; i += 8) h = (h ^ *(const Count*)(e + i)) * 1099511628211ull, h ^= h >> 29;
    return h | 1;
}
}  // namespace perf::fleet
namespace perf::instances {
bool KeepsTexts() { return g_ready; }
bool Seen(void* shader) {
    std::lock_guard<std::mutex> lock(g_text_mutex);
    return g_text && g_text->count(shader);
}
void Missed() {
    int in_time = kInTime;
    g_late.compare_exchange_strong(in_time, kLate);
}
void OnAppUpdate(bool needed) {
    static bool counted = false;
    if (counted && g_late.load(std::memory_order_relaxed) != kLate) return;
    if (!g_ready || g_stop || g_late.load() == kDone) return;
    Address self, device;
    const int n = Effects(self, device);   // each has a vertex and a pixel shader
    if (n <= 0) return;
    const unsigned before = g_text_serial.load();
    if (!counted) {
        counted = true;
        Log("mesh_instances: the texts of %u shaders came by, the game has %d", before, 2 * n);
        if (before < 2u * n) Missed();
    }
    if (g_late.load() != kLate || (!needed && !g_mode.load())) return;
    g_late = kDone;
    if (!g_can_reload) {
        Log("mesh_instances: WARNING, the plugin came late and the game's shaders cannot be made again (its code differs): what has no text is drawn by the game itself");
        return;
    }
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&a);
    gpu_trace::Step("mesh.reload.begin", 0, n);
    ((void (*)(Address, Address))(g_base + sdk::fn::Mesh_ReloadEffects))(self, device);
    gpu_trace::Step("mesh.reload.end", 0, g_text_serial.load() - before);
    QueryPerformanceCounter(&b);
    const unsigned made = g_text_serial.load() - before;
    Log("mesh_instances: the plugin came late, the game made its shaders again: %u of %d texts read, %.0f ms", made, 2 * n, 1000. * (b.QuadPart - a.QuadPart) / f.QuadPart);
    if (made < 2u * n) Log("mesh_instances: WARNING, %u shaders are still without a text: what uses them is drawn by the game itself", 2 * n - made);
    exhaust::Anew();
}

static bool SwitchPass(bool on) {
    if (!on) return MH_DisableHook((void*)(g_base + sdk::fn::Mesh_Pass)) == MH_OK;
    MEMORY_BASIC_INFORMATION m{};
    VirtualQuery((void*)(g_base + sdk::glob::Mesh_UploadSlot), &m, sizeof m);
    return (m.Protect == PAGE_READWRITE || m.Protect == PAGE_WRITECOPY) && Enable(sdk::fn::Mesh_Pass);
}

bool WatchPass() {
    return g_ready && !g_stop && g_pass_owner.sync(false, true, SwitchPass);
}

void Apply(int mode, bool turretPass) {
    if (!g_ready || g_stop) return;
    if (mode < 0 || mode > 2 || fault::On(fault::kLayout)) mode = 0;
    // The turret store may still own live tables during a shutdown request.
    // Its actual owner bit, not the requested setting, keeps the pass alive.
    if (!g_pass_owner.sync(mode != 0, turretPass, SwitchPass)) {
        if (mode) {
            if (g_pass_owner.locked) g_ready = false;  // preserve the initial installation lock
            g_mode.store(0);
            Log("mesh_instances: the pass could not be hooked, left off");
            return;
        }
        Log("mesh_instances: pass hook could not be disabled");
    }
    if (g_pass_owner.trim(mode != 0)) {
        if (const int gone = Shaders().Trim(64 << 20)) Log("mesh_instances: %d old files removed from the shader cache", gone);
    }
    if (mode == g_mode.load()) return;
    if (!g_mode.load()) {
        g_failures = 0;
        state::Clear(state::Id::MeshRest);
    }
    g_mode.store(mode);   // from the next pass on; nothing has to be handed back
}

void Drain() {
    g_stop = true;
    g_mode.store(0);
    for (int i = 0; i < 6000 && g_inside.load(std::memory_order_acquire); ++i) Sleep(5);
}
void Shutdown() {
    for (int i = 0; i < 12000 && g_building.load(std::memory_order_acquire); ++i) Sleep(5);
    Sleep(50);   // the last instructions of a compiling thread
    for (auto& [_, q] : g_programs) if (q.state.load() != kBuilding) Forget(q);
    if (g_large) g_large->Release(), g_large = nullptr;
    if (g_context1) g_context1->Release(), g_context1 = nullptr;
    g_context = nullptr;
}

std::string Stats(double ms_per_cycle) {
    const Total& t = g_total;
    const double passes = t.passes.load() ? (double)t.passes.load() : 1;
    char b[600];
    snprintf(b, sizeof b,
             "mesh_instances=%d(passes=%llu objects=%.0f calls=%.0f merged=%llu single=%llu pass_ms=%.3f fill_ms=%.3f shaders=%d from_disk=%d compiled=%d refused=%d building=%d fallbacks=%llu"
             " buffer_kb=%u compared=%llu bytes=%llu painted=%llu different=%llu)",
             g_ready ? g_mode.load() : -1, t.passes.load(), t.objects.load() / passes, t.calls.load() / passes, t.merged.load(), t.single.load(), t.cycles.load() * ms_per_cycle / passes,
             t.fill.load() * ms_per_cycle / passes, t.ready.load(), t.cached.load(), t.compiled.load(), t.refused.load(), g_building.load(), t.fallbacks.load(), g_large_bytes >> 10, t.compared.load(), t.bytes.load(),
             t.painted.load(), t.different.load());
    return b;
}

}  // namespace perf::instances
