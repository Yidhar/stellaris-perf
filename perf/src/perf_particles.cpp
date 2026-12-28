#include "perf_state.hpp"
#include "perf_particles.hpp"
#include "perf_exhaust.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"
#include "MinHook.h"

#include <windows.h>
#include <d3d11.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>

namespace perf::particles {

using Address = uintptr_t;
using Byte = uint8_t;

// Read and written by perf_particle_sites.asm.
struct GateState {
    void* owner;           // TEB of the render thread while a batched pass runs
    ptrdiff_t scale;
    void* gate;
    void* draw;
    ptrdiff_t definition;
    uint32_t always;
    uint32_t real[2];
};
static_assert(offsetof(GateState, scale) == 8 && offsetof(GateState, gate) == 16 && offsetof(GateState, draw) == 24 &&
              offsetof(GateState, definition) == 32 && offsetof(GateState, always) == 40 && offsetof(GateState, real) == 44);
struct ScaleState {
    struct { void* original; void* end; void* next; } site[2];
    ptrdiff_t parent;
    uint32_t verify;
};
static_assert(offsetof(ScaleState, site[1]) == 24 && offsetof(ScaleState, parent) == 48 && offsetof(ScaleState, verify) == 56);
struct HintState {
    void* original;
    size_t emitter, instance, states, data;  // bytes ahead in the bucket's emitter array
    size_t lines;
    size_t offset[9];
};
static_assert(offsetof(HintState, emitter) == 8 && offsetof(HintState, lines) == 40 && offsetof(HintState, offset) == 48);

extern "C" {
GateState ParticleGateState{};
ScaleState ParticleScaleState{};
HintState ParticleHintState{};
void ParticleGate();
void ParticleLayerDraw();
void ParticleScaleFirst0();
void ParticleScaleFirst1();
void ParticleScaleSecond0();
void ParticleScaleSecond1();
void ParticleEmitterHint();
}

namespace {

template <typename T>
T At(const void* p, ptrdiff_t offset = 0) {
    T v;
    memcpy(&v, (const Byte*)p + offset, sizeof v);
    return v;
}

constexpr int kLayers = 16;       // of one type; the game's have at most a handful
constexpr int kTypes = 256;       // per pass; a type that finds no slot keeps the engine's batches
constexpr uint32_t kSteps = 4;    // float steps two scales may differ by (perf_particle_sites.asm has the same)
constexpr uint32_t kMatrices = sdk::rt::Particle_matrices, kLayerBytes = sdk::rt::Particle_layerBytes;
constexpr ptrdiff_t kArrayCount = sdk::rt::CPdxArray_count - sdk::rt::CPdxArray_data;

Address g_base = 0;
std::atomic<int> g_batch{0}, g_scale{0};  // the modes in effect
std::atomic<int> g_hint{0};
bool g_batch_ready = false, g_scale_ready = false, g_hint_ready = false;
int g_pass_mode = 0;  // render thread: the mode this pass began with

struct Hook {
    Address rva;
    void* detour;
    void** original;
    bool on = false;
};
void (*g_draw_list)(void*, void*, int) = nullptr;
void (*g_append)(const Byte*, int) = nullptr;

// ---- which types may be batched across scales --------------------------------------------------------
// Built anew in every pass from what is really bound at the draw, so nothing of it can outlive a save, a mod
// change, a device or a definition's address.
struct LayerState {
    D3D11_RENDER_TARGET_BLEND_DESC blend;
    BOOL coverage, independent, depth, stencil;
    D3D11_DEPTH_WRITE_MASK write;
    bool operator==(const LayerState& o) const { return !memcmp(this, &o, sizeof o); }
};
struct Type {
    const Byte* definition;
    int layers;
    uint32_t seen;  // layers drawn in this pass
    bool refused;   // one of them, or the definition, does not qualify
    bool joined;
    LayerState state[kLayers];
    bool Additive() const { return !refused && seen == (1u << layers) - 1; }
};
Type g_types[kTypes];
int g_type_count = 0;
Type* g_last = nullptr;

struct Totals {
    std::atomic<uint64_t> passes{0}, cycles{0}, draws{0}, instances{0}, asked{0}, joined{0}, types{0}, additive{0};
    std::atomic<uint64_t> checked_emitters{0}, checked_instances{0}, index_changed{0}, engine_draws{0}, mismatches{0};
    std::atomic<uint64_t> scale_checked{0}, scale_mismatches{0};
    std::atomic<uint32_t> max_steps{0};
} g_total;
struct Pass {
    uint64_t draws, instances, asked, joined, emitters, checked, index_changed, engine_draws;
    uint32_t steps;
} g_pass;

void Mismatch(const char* what, uint64_t a = 0, uint64_t b = 0) {
    if (g_total.mismatches.fetch_add(1) < 12)
        Log("particle_batch: MISMATCH %s (%llu, %llu) in pass %llu", what, a, b, g_total.passes.load());
}

Type* Find(const Byte* definition) {
    if (g_last && g_last->definition == definition) return g_last;
    for (int i = 0; i < g_type_count; ++i)
        if (g_types[i].definition == definition) return g_last = &g_types[i];
    if (g_type_count == kTypes) return nullptr;
    Type& t = g_types[g_type_count++];
    t = Type{};
    t.definition = definition;
    t.layers = At<int>(definition, sdk::rt::ParticleType_layers + kArrayCount);
    const auto* ids = At<const int*>(definition, sdk::rt::ParticleType_layers);
    t.refused = !ids || t.layers < 1 || t.layers > kLayers || t.layers > At<int>((void*)(g_base + sdk::glob::Particle_StagingCount)) ||
                At<int>(definition, sdk::rt::ParticleType_params + kArrayCount) != t.layers ||
                !At<const void*>(definition, sdk::rt::ParticleType_params);
    for (int i = 0; !t.refused && i < t.layers; ++i) t.refused = ids[i] < 0;
    return g_last = &t;
}

bool Read(const void* renderer, LayerState& s) {
    // the call that follows goes straight to the DX11 renderer's DrawIndexedInstanced, on this same object
    if (At<Address>((void*)(g_base + sdk::glob::Particle_DrawDispatch)) != g_base + sdk::fn::Galaxy_drawInstanced) return false;
    auto* context = At<ID3D11DeviceContext*>(renderer, sdk::rt::Galaxy_contextAt);
    if (!context) return false;
    ID3D11BlendState* blend = nullptr;
    ID3D11DepthStencilState* depth = nullptr;
    float factor[4];
    UINT mask = 0, ref = 0;
    context->OMGetBlendState(&blend, factor, &mask);
    context->OMGetDepthStencilState(&depth, &ref);
    const bool bound = blend && depth;  // the defaults (opaque, depth writes) come back as null
    D3D11_BLEND_DESC b;
    D3D11_DEPTH_STENCIL_DESC d;
    memset(&b, 0, sizeof b);
    memset(&d, 0, sizeof d);
    if (blend) blend->GetDesc(&b), blend->Release();
    if (depth) depth->GetDesc(&d), depth->Release();
    memset(&s, 0, sizeof s);
    s.coverage = b.AlphaToCoverageEnable;
    s.independent = b.IndependentBlendEnable;
    // field by field: the descriptor has padding after the write mask
    const auto& r = b.RenderTarget[0];
    s.blend.BlendEnable = r.BlendEnable;
    s.blend.SrcBlend = r.SrcBlend, s.blend.DestBlend = r.DestBlend, s.blend.BlendOp = r.BlendOp;
    s.blend.SrcBlendAlpha = r.SrcBlendAlpha, s.blend.DestBlendAlpha = r.DestBlendAlpha, s.blend.BlendOpAlpha = r.BlendOpAlpha;
    s.blend.RenderTargetWriteMask = r.RenderTargetWriteMask;
    s.depth = d.DepthEnable, s.stencil = d.StencilEnable, s.write = d.DepthWriteMask;
    return bound;
}

// result = destination + something that does not depend on the destination, and nothing else is written
bool Additive(const LayerState& s) {
    const auto& r = s.blend;
    const auto source = [](D3D11_BLEND x) { return x == D3D11_BLEND_ONE || x == D3D11_BLEND_SRC_ALPHA; };
    const bool alpha = !(r.RenderTargetWriteMask & D3D11_COLOR_WRITE_ENABLE_ALPHA) ||
                       (source(r.SrcBlendAlpha) && r.DestBlendAlpha == D3D11_BLEND_ONE && r.BlendOpAlpha == D3D11_BLEND_OP_ADD);
    return !s.coverage && !s.independent && r.BlendEnable && source(r.SrcBlend) && r.DestBlend == D3D11_BLEND_ONE &&
           r.BlendOp == D3D11_BLEND_OP_ADD && alpha && !s.stencil && (!s.depth || s.write == D3D11_DEPTH_WRITE_MASK_ZERO);
}

// ---- the batches as they should come out (mode 2) ------------------------------------------------------
struct Matrix {
    float m[16];
};
static_assert(sizeof(Matrix) == sdk::rt::Particle_matrixSize);
struct Batch {  // what the engine holds between two flushes
    uint32_t scale[2];
    uint32_t matrices;
    Matrix table[kMatrices];
    uint32_t bytes[kLayers], count[kLayers];
    Byte data[kLayers][kLayerBytes];
    void Clear() { matrices = 0, memset(bytes, 0, sizeof bytes), memset(count, 0, sizeof count); }
};
struct Piece {
    uint32_t layer, offset, n, stride, matrix;
};
struct Drawn {
    uint32_t layer, n;
};
struct Model {
    Batch engine, ours;             // cut by the engine's comparison / by ours
    Piece engine_piece[kLayers], piece[kLayers];
    int pieces = 0;
    bool staged = false;            // `piece` was handed to the engine, not yet looked at
    std::deque<Drawn> expected;     // our sealed batches' draws, in order
    uint64_t engine_draws = 0;
};
std::unique_ptr<Model> g_model;

bool SameMatrix(const Matrix& a, const Matrix& b) {
    for (int i = 0; i < 16; ++i)
        if (!(a.m[i] == b.m[i])) return false;
    return true;
}
void SealEngine(Model& m) {
    for (uint32_t b : m.engine.bytes) m.engine_draws += b != 0;
    m.engine.Clear();
}
void SealOurs(Model& m) {
    for (uint32_t i = 0; i < kLayers; ++i)
        if (m.ours.bytes[i]) m.expected.push_back({i, m.ours.count[i]});
    m.ours.Clear();
}

struct Record {
    const Byte* p;
    uint32_t n() const { return At<uint32_t>(p, sdk::rt::ParticleRecord_n); }
    uint32_t stride() const { return At<uint32_t>(p, sdk::rt::ParticleRecord_stride); }
    uint32_t layer() const { return At<uint32_t>(p, sdk::rt::ParticleRecord_layer); }
    const Byte* data() const { return At<const Byte*>(p, sdk::rt::ParticleRecord_data); }
    Matrix matrix() const { return At<Matrix>(p); }
};
Record RecordAt(const Byte* records, int i) { return {records + (ptrdiff_t)i * sdk::rt::ParticleRecord_size}; }

// Every record can be staged in a batch of its own; otherwise the engine draws this emitter outside the batches.
bool Fits(const Byte* records, int n, uint32_t layers) {
    for (int i = 0; i < n; ++i) {
        const Record r = RecordAt(records, i);
        if (r.n() && (r.layer() >= layers || r.stride() <= sdk::rt::ParticleInstance_index || (uint64_t)r.n() * r.stride() > kLayerBytes))
            return false;
    }
    return true;
}

// The engine's own rules (Particle_Check, Particle_Append) for one emitter.
template <typename Seal>
bool Stage(Batch& b, const Byte* records, int n, uint32_t x, uint32_t y, Piece* pieces, int& count, Seal seal) {
    float have[2], want[2] = {std::bit_cast<float>(x), std::bit_cast<float>(y)};
    memcpy(have, b.scale, sizeof have);
    bool cut = b.matrices && !(have[0] == want[0] && have[1] == want[1]);
    uint32_t added = 0;
    Matrix previous;
    for (int i = 0; i < n; ++i) {
        const Record r = RecordAt(records, i);
        if (!r.n()) continue;
        const Matrix m = r.matrix();
        if (!added || !SameMatrix(previous, m)) ++added, previous = m;
        if (b.bytes[r.layer()] + r.n() * r.stride() > kLayerBytes) cut = true;
    }
    if (b.matrices + added > kMatrices) cut = true;
    if (cut) seal();
    b.scale[0] = x, b.scale[1] = y;
    count = 0;
    for (int i = 0; i < n; ++i) {
        const Record r = RecordAt(records, i);
        if (!r.n()) continue;
        const Matrix m = r.matrix();
        if (!b.matrices || !SameMatrix(b.table[b.matrices - 1], m)) {
            if (b.matrices >= kMatrices) return false;
            b.table[b.matrices++] = m;
        }
        const uint32_t l = r.layer(), bytes = r.n() * r.stride();
        if (b.bytes[l] + bytes > kLayerBytes || count == kLayers) return false;
        Byte* to = b.data[l] + b.bytes[l];
        memcpy(to, r.data(), bytes);
        for (uint32_t j = 0; j < bytes; j += r.stride()) to[j + sdk::rt::ParticleInstance_index] = (Byte)(b.matrices - 1);
        pieces[count++] = {l, b.bytes[l], r.n(), r.stride(), b.matrices - 1};
        b.bytes[l] += bytes, b.count[l] += r.n();
    }
    return true;
}

void Follow(const Byte* records, int n, uint32_t matrices, const uint32_t real[2], const uint32_t used[2]) {
    Model& m = *g_model;
    if (m.staged) Mismatch("an emitter was not staged");
    m.staged = false;
    ++g_pass.emitters;
    if (matrices == 0 && m.ours.matrices) Mismatch("batch left undrawn", m.ours.matrices);
    if (matrices != m.ours.matrices) {
        Mismatch("matrix count", matrices, m.ours.matrices);
        m.ours.Clear(), m.engine.Clear();
    }
    const int layers = At<int>((void*)(g_base + sdk::glob::Particle_StagingCount));
    if (n < 0 || !Fits(records, n, layers < 0 ? 0 : (uint32_t)layers) || n > kLayers || !Fits(records, n, kLayers)) {
        SealEngine(m), SealOurs(m);  // drawn directly, after what was staged
        return;
    }
    int a = 0, b = 0;
    if (!Stage(m.engine, records, n, real[0], real[1], m.engine_piece, a, [&] { SealEngine(m); }) ||
        !Stage(m.ours, records, n, used[0], used[1], m.piece, b, [&] { SealOurs(m); })) {
        Mismatch("an emitter does not fit an empty batch", n);
        return;
    }
    m.pieces = b, m.staged = true;
    if (a != b) return Mismatch("pieces", a, b);
    for (int i = 0; i < a; ++i) {  // what each instance refers to: the same but for the matrix's place in the table
        const Piece &p = m.engine_piece[i], &q = m.piece[i];
        if (p.layer != q.layer || p.n != q.n || p.stride != q.stride) return Mismatch("piece", i);
        if (memcmp(&m.engine.table[p.matrix], &m.ours.table[q.matrix], sizeof(Matrix))) return Mismatch("matrix", i);
        const Byte *s = m.engine.data[p.layer] + p.offset, *t = m.ours.data[q.layer] + q.offset;
        for (uint32_t j = 0; j < p.n; ++j, s += p.stride, t += p.stride) {
            constexpr size_t k = sdk::rt::ParticleInstance_index;
            if (s[k] != p.matrix || t[k] != q.matrix || memcmp(s, t, k) || memcmp(s + k + 1, t + k + 1, p.stride - k - 1))
                return Mismatch("instance", i, j);
            g_pass.index_changed += s[k] != t[k];
        }
        g_pass.checked += p.n;
    }
}

// After the engine staged the emitter: its buffers against ours.
void AppendDetour(const Byte* records, int n) {
    g_append(records, n);
    if (ParticleGateState.owner != (void*)NtCurrentTeb() || g_pass_mode != 2 || !g_model->staged) return;
    Model& m = *g_model;
    m.staged = false;
    const uint32_t matrices = At<uint32_t>((void*)(g_base + sdk::glob::Particle_MatrixCount));
    if (matrices != m.ours.matrices) return Mismatch("staged matrix count", matrices, m.ours.matrices);
    if (matrices && memcmp(At<const void*>((void*)(g_base + sdk::glob::Particle_Matrices)), m.ours.table, matrices * sizeof(Matrix)))
        return Mismatch("staged matrices", matrices);
    const auto* staging = At<const Byte*>((void*)(g_base + sdk::glob::Particle_Staging));
    for (int i = 0; i < m.pieces; ++i) {
        const Piece& p = m.piece[i];
        const Byte* s = staging + (ptrdiff_t)p.layer * sdk::rt::ParticleStaging_size;
        if (At<uint32_t>(s, sdk::rt::ParticleStaging_bytes) != m.ours.bytes[p.layer] || At<uint32_t>(s, sdk::rt::ParticleStaging_n) != m.ours.count[p.layer] ||
            At<uint32_t>(s, sdk::rt::ParticleStaging_stride) != p.stride)
            return Mismatch("staged layer", p.layer);
        if (memcmp(At<const Byte*>(s) + p.offset, m.ours.data[p.layer] + p.offset, (size_t)p.n * p.stride))
            return Mismatch("staged instances", p.layer);
    }
}

bool Near(uint32_t a, uint32_t b) {  // same sign, both finite and not zero, at most kSteps representable values apart
    const uint32_t x = a & 0x7FFFFFFF, y = b & 0x7FFFFFFF;
    return !((a ^ b) >> 31) && x && y && x < 0x7F800000 && y < 0x7F800000 && (x > y ? x - y : y - x) <= kSteps;
}
uint32_t Steps(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }

int g_view = 0;   // the list being drawn
void DrawListDetour(void* renderer, void* camera, int list) {
    GateState& g = ParticleGateState;
    const int mode = g_batch.load(std::memory_order_acquire);
    if (!mode || g.owner || !At<Byte>((void*)(g_base + sdk::glob::Particle_Instancing)) ||
        At<uint32_t>((void*)(g_base + sdk::glob::Particle_MatrixCount)) > kMatrices)
        return g_draw_list(renderer, camera, list);
    g_pass = Pass{};
    g_type_count = 0, g_last = nullptr;
    g_pass_mode = mode;
    g.always = mode == 2;
    if (mode == 2) {
        Model& m = *g_model;
        m.engine.Clear(), m.ours.Clear(), m.expected.clear();
        m.staged = false, m.engine_draws = 0;
    }
    const uint64_t start = __rdtsc();
    g.owner = NtCurrentTeb();
    g_view = list;
    g_draw_list(renderer, camera, list);
    g.owner = nullptr;
    exhaust::EndPass(list);
    g_total.cycles += __rdtsc() - start;
    int additive = 0;
    for (int i = 0; i < g_type_count; ++i) {
        additive += g_types[i].Additive();
        if (g_types[i].joined && g_types[i].refused) Mismatch("a type stopped being additive after its batches were joined", i);
    }
    if (mode == 2) {
        Model& m = *g_model;
        if (!m.expected.empty() || m.ours.matrices) Mismatch("undrawn batches at the end of the pass", m.expected.size(), m.ours.matrices);
        g_pass.engine_draws = m.engine_draws;
    }
    g_type_count = 0, g_last = nullptr;
    auto add = [](std::atomic<uint64_t>& a, uint64_t v) { a.fetch_add(v, std::memory_order_relaxed); };
    add(g_total.draws, g_pass.draws), add(g_total.instances, g_pass.instances), add(g_total.asked, g_pass.asked);
    add(g_total.joined, g_pass.joined), add(g_total.additive, additive);
    add(g_total.checked_emitters, g_pass.emitters), add(g_total.checked_instances, g_pass.checked);
    add(g_total.index_changed, g_pass.index_changed), add(g_total.engine_draws, g_pass.engine_draws);
    if (g_pass.steps > g_total.max_steps.load(std::memory_order_relaxed)) g_total.max_steps = g_pass.steps;
    add(g_total.passes, 1);
}

// ---- scale computed once -------------------------------------------------------------------------------
struct Pending {
    const Byte *attachment, *emitter, *instance, *matrix;
    uint32_t scale, instance_scale;
};
thread_local Pending t_pending;

bool Same(Address rva, size_t bytes, uint32_t expected) {
    uint32_t h = 2166136261u;
    const auto* p = (const Byte*)(g_base + rva);
    for (size_t i = 0; i < bytes; ++i) h = (h ^ p[i]) * 16777619u;
    return h == expected;
}

Hook g_list_hook{sdk::fn::Particle_DrawList, (void*)&DrawListDetour, (void**)&g_draw_list};
Hook g_gate_hook{sdk::glob::Particle_Gate, (void*)&ParticleGate, &ParticleGateState.gate};
Hook g_draw_hook{sdk::glob::Particle_LayerDraw, (void*)&ParticleLayerDraw, &ParticleGateState.draw};
Hook g_append_hook{sdk::fn::Particle_Append, (void*)&AppendDetour, (void**)&g_append};
Hook g_first_hook[2] = {{sdk::glob::Particle_EntityUpdate_First, (void*)&ParticleScaleFirst0, &ParticleScaleState.site[0].original},
                        {sdk::glob::Particle_SubEntityUpdate_First, (void*)&ParticleScaleFirst1, &ParticleScaleState.site[1].original}};
Hook g_second_hook[2] = {{sdk::glob::Particle_EntityUpdate_Second, (void*)&ParticleScaleSecond0, &ParticleScaleState.site[0].next},
                         {sdk::glob::Particle_SubEntityUpdate_Second, (void*)&ParticleScaleSecond1, &ParticleScaleState.site[1].next}};
Hook g_hint_hook{sdk::glob::Particle_EmitterLoop, (void*)&ParticleEmitterHint, &ParticleHintState.original};

bool Prepare(Hook& h) { return MH_CreateHook((void*)(g_base + h.rva), h.detour, h.original) == MH_OK; }
bool Queue(Hook& h, bool on) {
    if (h.on == on) return true;
    const MH_STATUS s = on ? MH_QueueEnableHook((void*)(g_base + h.rva)) : MH_QueueDisableHook((void*)(g_base + h.rva));
    if (s == MH_OK) h.on = on;
    return s == MH_OK;
}

}  // namespace

extern "C" uint32_t ParticleGateDecide(const Byte* definition, const Byte* frame, const Byte* records) noexcept {
    ++g_pass.asked;
    const uint32_t* real = ParticleGateState.real;
    const uint32_t batch[2] = {At<uint32_t>(frame, sdk::rt::ParticleFrame_scale), At<uint32_t>(frame, sdk::rt::ParticleFrame_scale + 4)};
    const uint32_t matrices = At<uint32_t>((void*)(g_base + sdk::glob::Particle_MatrixCount));
    const int n = At<int>(frame);
    bool join = false;
    if ((real[0] != batch[0] || real[1] != batch[1]) && matrices >= 1 && matrices <= kMatrices && Near(real[0], batch[0]) && Near(real[1], batch[1])) {
        Type* t = Find(definition);
        // emitters with records drawn outside the batches keep the engine's order around them
        if (t && t->Additive() && n > 0 && n <= t->layers && At<int>(frame, sdk::rt::ParticleFrame_backup) == 0 && Fits(records, n, t->layers)) {
            join = t->joined = true;
            ++g_pass.joined;
            for (int i = 0; i < 2; ++i) g_pass.steps = (std::max)(g_pass.steps, Steps(real[i], batch[i]));
        }
    }
    if (g_pass_mode == 2) Follow(records, n, matrices, real, join ? batch : real);
    return join;
}

extern "C" void ParticleLearnLayer(const Byte* definition, const void* renderer, uint32_t layer, const Byte* entry) noexcept {
    exhaust::Layer(g_view, (Address)definition, (Address)renderer, layer);   // everything the layer needs is bound now
    const uint32_t n = At<uint32_t>(entry, sdk::rt::ParticleStaging_n);
    ++g_pass.draws;
    g_pass.instances += n;
    if (g_pass_mode == 2) {
        Model& m = *g_model;
        if (m.expected.empty()) SealEngine(m), SealOurs(m);  // the end of a bucket flushes without asking
        if (m.expected.empty() || m.expected.front().layer != layer || m.expected.front().n != n) {
            Mismatch("draw", layer, n);
        }
        if (!m.expected.empty()) m.expected.pop_front();
    }
    Type* t = Find(definition);
    if (!t || layer >= kLayers) return;
    if (layer >= (uint32_t)t->layers) {
        t->refused = true;
        return;
    }
    const uint32_t bit = 1u << layer;
    if ((t->seen & bit) && g_pass_mode != 2) return;
    LayerState s;
    const bool bound = Read(renderer, s);
    if ((t->seen & bit) && !(s == t->state[layer])) Mismatch("blend or depth state of a layer changed inside a pass", layer);
    t->state[layer] = s;
    t->seen |= bit;
    if (!bound || !Additive(s)) t->refused = true;
}

extern "C" void ParticleScaleBegin(const Byte* attachment, const Byte* matrix) noexcept {
    Pending& p = t_pending;
    p.attachment = attachment, p.matrix = matrix;
    p.emitter = At<const Byte*>(attachment);
    p.instance = At<const Byte*>(p.emitter, sdk::rt::ParticleEmitter_instance);
    p.scale = At<uint32_t>(p.emitter, sdk::rt::ParticleEmitter_scale);
    p.instance_scale = At<uint32_t>(p.instance, sdk::rt::ParticleInstance_scale);
}

// Where the scale is computed for good: the emitter whose first computation was left out must be the one here, and
// neither place that computation would have written may have been written since.
extern "C" void ParticleScaleCheck(const Byte* attachment, const Byte* matrix) noexcept {
    const Pending p = t_pending;
    t_pending = Pending{};
    if (!p.emitter) return;
    const bool ok = p.attachment == attachment && p.matrix == matrix && At<const Byte*>(attachment) == p.emitter &&
                    p.emitter + sdk::rt::ParticleEmitter_matrix == matrix &&
                    At<const Byte*>(p.emitter, sdk::rt::ParticleEmitter_instance) == p.instance &&
                    At<uint32_t>(p.emitter, sdk::rt::ParticleEmitter_scale) == p.scale &&
                    At<uint32_t>(p.instance, sdk::rt::ParticleInstance_scale) == p.instance_scale &&
                    At<const Byte*>(attachment, sdk::rt::ParticleAttachment_parent) != p.emitter;
    g_total.scale_checked.fetch_add(1, std::memory_order_relaxed);
    if (!ok && g_total.scale_mismatches.fetch_add(1) < 12) Log("particle_scale_once: MISMATCH at attachment %p", attachment);
}

void Install(uintptr_t base) {
    g_base = base;
    const bool draw = Same(sdk::fn::Particle_DrawList, sdk::rt::Particle_DrawList_bytes, sdk::rt::Particle_DrawList_fingerprint) &&
                      Same(sdk::fn::Particle_Collect, sdk::rt::Particle_Collect_bytes, sdk::rt::Particle_Collect_fingerprint) &&
                      Same(sdk::glob::Particle_CollectOne, sdk::rt::Particle_CollectOne_bytes, sdk::rt::Particle_CollectOne_fingerprint);
    const bool batch = draw && Same(sdk::fn::Particle_Flush, sdk::rt::Particle_Flush_bytes, sdk::rt::Particle_Flush_fingerprint) &&
                       Same(sdk::fn::Particle_Check, sdk::rt::Particle_Check_bytes, sdk::rt::Particle_Check_fingerprint) &&
                       Same(sdk::fn::Particle_Append, sdk::rt::Particle_Append_bytes, sdk::rt::Particle_Append_fingerprint);
    const bool scale =
        Same(sdk::fn::Particle_EntityUpdate, sdk::rt::Particle_EntityUpdate_bytes, sdk::rt::Particle_EntityUpdate_fingerprint) &&
        Same(sdk::fn::Particle_SubEntityUpdate, sdk::rt::Particle_SubEntityUpdate_bytes, sdk::rt::Particle_SubEntityUpdate_fingerprint) &&
        Same(sdk::fn::Particle_MatrixScale, sdk::rt::Particle_MatrixScale_bytes, sdk::rt::Particle_MatrixScale_fingerprint) &&
        Same(sdk::glob::Particle_SetScale, sdk::rt::Particle_SetScale_bytes, sdk::rt::Particle_SetScale_fingerprint);

    ParticleGateState.scale = sdk::rt::ParticleFrame_scale;
    ParticleGateState.definition = sdk::rt::ParticleFlush_definition;
    ParticleScaleState.parent = sdk::rt::ParticleAttachment_parent;
    ParticleScaleState.site[0].end = (void*)(base + sdk::glob::Particle_EntityUpdate_FirstEnd);
    ParticleScaleState.site[1].end = (void*)(base + sdk::glob::Particle_SubEntityUpdate_FirstEnd);
    const size_t offsets[] = {sdk::rt::ParticleEmitter_flags, sdk::rt::ParticleEmitter_instance, sdk::rt::ParticleInstance_matrix,
                              sdk::rt::ParticleInstance_states, sdk::rt::ParticleInstance_count, sdk::rt::ParticleState_size,
                              sdk::rt::ParticleState_n, sdk::rt::ParticleState_data, sdk::rt::ParticleState_stride};
    static_assert(sizeof offsets == sizeof ParticleHintState.offset);
    memcpy(ParticleHintState.offset, offsets, sizeof offsets);
    // One step of the chain per emitter; what is fetched is used before it can leave the cache. Measured on one
    // paused battle frame: longer distances and longer particle runs gained nothing more.
    ParticleHintState.emitter = 4 * sizeof(void*), ParticleHintState.instance = 3 * sizeof(void*);
    ParticleHintState.states = 2 * sizeof(void*), ParticleHintState.data = 1 * sizeof(void*);
    ParticleHintState.lines = 8 * 64;

    g_batch_ready = batch && Prepare(g_list_hook) && Prepare(g_gate_hook) && Prepare(g_draw_hook) && Prepare(g_append_hook);
    g_scale_ready = scale && Prepare(g_first_hook[0]) && Prepare(g_first_hook[1]) && Prepare(g_second_hook[0]) && Prepare(g_second_hook[1]);
    g_hint_ready = draw && Prepare(g_hint_hook);
    state::Check(state::Id::Particle, g_batch_ready);
    state::Check(state::Id::Scale, g_scale_ready);
    state::Check(state::Id::Hint, g_hint_ready);
    const auto state = [](bool ok) { return ok ? "engine code verified" : "unavailable (engine code differs or a hook failed)"; };
    Log("particle_batch: %s; particle_scale_once: %s; particle_prefetch: %s", state(g_batch_ready), state(g_scale_ready), state(g_hint_ready));
}

void Apply(int batch, int scale_once, int prefetch) {
    if (batch < 0 || batch > 2 || !g_batch_ready) batch = 0;
    if (scale_once < 0 || scale_once > 2 || !g_scale_ready) scale_once = 0;
    if (prefetch != 1 || !g_hint_ready) prefetch = 0;
    if (batch == g_batch.load() && scale_once == g_scale.load() && prefetch == g_hint.load()) return;
    const int before = g_batch.load();
    if (batch != before) {
        // a pass keeps the mode it began with: none may be under way while the hooks change
        g_batch.store(0, std::memory_order_release);
        for (int i = 0; i < 3000 && *(void* volatile*)&ParticleGateState.owner; ++i) Sleep(1);
        if (batch == 2 && !g_model) g_model = std::make_unique<Model>();
    }
    ParticleScaleState.verify = scale_once == 2;
    bool ok = Queue(g_list_hook, batch != 0) && Queue(g_gate_hook, batch != 0) && Queue(g_draw_hook, batch != 0) &&
              Queue(g_append_hook, batch == 2) && Queue(g_hint_hook, prefetch != 0);
    for (int i = 0; i < 2; ++i) ok = Queue(g_first_hook[i], scale_once != 0) && Queue(g_second_hook[i], scale_once == 2) && ok;
    // off means the engine's own instructions, not a branch in front of them
    const MH_STATUS s = MH_ApplyQueued();
    if (g_batch_ready && (batch || before)) {
        if (ok && s == MH_OK) ::perf::state::Clear(::perf::state::Id::Particle);
        else ::perf::state::Note(::perf::state::Id::Particle, ::perf::state::Level::Locked, "hook_switch");
    }
    if ((!ok || s != MH_OK) && scale_once) ::perf::state::Note(::perf::state::Id::Scale, ::perf::state::Level::Partial, "switch_unconfirmed");
    if ((!ok || s != MH_OK) && prefetch) ::perf::state::Note(::perf::state::Id::Hint, ::perf::state::Level::Partial, "switch_unconfirmed");
    if (!ok || s != MH_OK) Log("particle options: a hook could not be switched (%d)", (int)s);
    g_batch.store(ok && s == MH_OK ? batch : 0, std::memory_order_release);
    g_scale = scale_once;
    g_hint = prefetch;
}

// Totals since the plugin was loaded; a pass is one emitter list of one frame.
std::string Stats(double ms_per_cycle) {
    const auto& t = g_total;
    char buf[640];
    snprintf(buf, sizeof buf,
             "particle_batch=%d(passes=%llu ms=%.1f draws=%llu instances=%llu near=%llu joined=%llu additive_types=%llu max_steps=%u"
             " checked=%llu/%llu index_changed=%llu engine_draws=%llu mismatches=%llu)"
             " particle_scale_once=%d(checked=%llu mismatches=%llu) particle_prefetch=%d",
             g_batch_ready ? g_batch.load() : -1, t.passes.load(), t.cycles.load() * ms_per_cycle, t.draws.load(), t.instances.load(),
             t.asked.load(), t.joined.load(), t.additive.load(), t.max_steps.load(), t.checked_emitters.load(), t.checked_instances.load(),
             t.index_changed.load(), t.engine_draws.load(), t.mismatches.load(), g_scale_ready ? g_scale.load() : -1, t.scale_checked.load(),
             t.scale_mismatches.load(), g_hint_ready ? g_hint.load() : -1);
    return buf;
}

}  // namespace perf::particles
