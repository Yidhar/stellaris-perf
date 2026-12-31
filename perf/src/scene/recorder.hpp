#pragma once
#include "perf_gpu_trace.hpp"
// Stands in for the engine's immediate context. While it records, no call reaches Direct3D: the main thread writes
// commands and data into a Tape. What cannot be recorded (reading back) goes through Sync(): the scene thread first
// plays what there is, then the call is made on the real context.
#include "tape.hpp"
#include <algorithm>
#include <unordered_map>
#include <type_traits>

namespace perf::scene {

enum Stage : uint16_t { VS, PS, GS, HS, DS, CS, kStages };

struct Bound {   // what is bound now, as the engine sees it
    struct S {
        void* shader = nullptr;
        ID3D11ClassInstance* const* classes = nullptr;
        UINT count = 0;
        ID3D11Buffer* cb[14] = {};
        UINT first[14] = {}, num[14] = {};
        ID3D11ShaderResourceView* srv[128] = {};
        ID3D11SamplerState* smp[16] = {};
        int srvs = 0;
    } s[kStages];
    ID3D11InputLayout* layout = nullptr;
    static constexpr UINT kVertexSlots = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
    ID3D11Buffer* vb[kVertexSlots] = {};
    UINT stride[kVertexSlots] = {}, offset[kVertexSlots] = {};
    ID3D11Buffer* ib = nullptr;
    DXGI_FORMAT ib_format = DXGI_FORMAT_UNKNOWN;
    UINT ib_offset = 0;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11RenderTargetView* rtv[8] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11BlendState* blend = nullptr;
    float factor[4] = {1, 1, 1, 1};
    UINT mask = 0xffffffff;
    ID3D11DepthStencilState* depth = nullptr;
    UINT ref = 0;
    ID3D11RasterizerState* raster = nullptr;
    D3D11_VIEWPORT vp[16] = {};
    UINT vps = 0;
    D3D11_RECT sc[16] = {};
    UINT scs = 0;
};

struct Host {   // the control module
    virtual void Sync() = 0;       // plays what was recorded and gives the caller the real context
    virtual void SyncDone() = 0;
    virtual void Note(const char* what) = 0;     // it was made on the real context
    virtual void Cannot(const char* what) = 0;   // the pictures between would lack something: the engine has to draw
    virtual void Gone() = 0;       // the engine gives its context up
protected:
    ~Host() = default;
};

// The engine keeps one reference for the pointer it has; ours are counted beside it. When its own goes, the display is being
// taken down, and nothing may be written into the engine's memory or drawn any more.
struct Count {
    std::atomic<long> more{0};
    ULONG Add() { return (ULONG)(1 + ++more); }
    bool Last() {   // the engine's own; else one of the others has gone
        long n = more.load();
        while (n > 0) if (more.compare_exchange_weak(n, n - 1)) return false;
        return true;
    }
};
// the i-th of what is bound, or nothing where Direct3D has no such place
template <class T, size_t N> T Nth(const T (&a)[N], UINT i) { return i < N ? a[i] : T{}; }
template <class T> T* Hold(T* p) { if (p) p->AddRef(); return p; }

class Recorder final : public ID3D11DeviceContext1 {
public:
    ID3D11DeviceContext1* real;
    Host* host;
    Tape* tape = nullptr;     // null: every call goes straight through
    Bound now;
    // Only the initial ReadState borrows this storage. WriteState copies
    // the actual pointers into the new tape and pins each referenced object.
    ID3D11ClassInstance* initial[kStages][D3D11_SHADER_MAX_INTERFACES]{};
    DWORD owner = 0;

    Recorder(ID3D11DeviceContext1* r, Host* h) : real(r), host(h) {}

    Cmd& Put(Op op, uint16_t stage = 0) {
        tape->cmds.push_back(Cmd{op, stage});
        return tape->cmds.back();
    }
    template <class T> T* Copy(const T* p, size_t n) {
        if (!p || !n) return nullptr;
        T* q = (T*)tape->memory.Get(n * sizeof(T));
        memcpy(q, p, n * sizeof(T));
        return q;
    }
    template <class T> T* Keep(T* p) {
        if (!p) return p;
        if constexpr (std::is_same_v<T, ID3D11Buffer> || std::is_same_v<T, ID3D11Resource>)
            tape->held.Bound(p, tape->cmds);
        else tape->held.Add(p);
        return p;
    }
    template <class T> T** KeepAll(T* const* p, UINT n) {
        T** q = (T**)tape->memory.Get(std::max(1u, n) * sizeof(T*));
        for (UINT i = 0; i < n; ++i) q[i] = p ? Keep(p[i]) : nullptr;
        return q;
    }
    UINT Bytes(ID3D11Resource* r) {   // of a buffer; 0 = not a buffer
        uint32_t& b = tape->held.Add(r);
        if (b) return b == ~0u ? 0 : b;
        D3D11_RESOURCE_DIMENSION d;
        r->GetType(&d);
        if (d != D3D11_RESOURCE_DIMENSION_BUFFER) return b = ~0u, 0;
        D3D11_BUFFER_DESC x;
        ((ID3D11Buffer*)r)->GetDesc(&x);
        if (x.BindFlags & D3D11_BIND_CONSTANT_BUFFER) tape->held.Constant(r, true);
        return b = x.ByteWidth;
    }

    void ReadState();              // from the real context
    void WriteState();             // into the tape

    // Only the engine's main thread is written down. Somebody else's call is made at once (the context is protected while two
    // threads use it); every picture sets all of its state anew, and the game's next pass gives the context back.
    std::atomic<bool> foreign{false};
    bool Mine() {
        if (!tape) return false;
        if (GetCurrentThreadId() == owner) return true;
        foreign = true;
        return false;
    }
#define PASS(call) if (!Mine()) return real->call
    // IUnknown, device child
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(ID3D11DeviceChild) || id == __uuidof(ID3D11DeviceContext) || id == __uuidof(ID3D11DeviceContext1)) return *out = this, AddRef(), S_OK;
        if (Mine()) host->Cannot("the context was asked for another interface");
        return real->QueryInterface(id, out);
    }
    Count count;   // the object itself stays as long as the plugin
    ULONG STDMETHODCALLTYPE AddRef() override { return count.Add(); }
    ULONG STDMETHODCALLTYPE Release() override {
        if (!count.Last()) return (ULONG)(1 + count.more);
        host->Gone();
        return real->Release();
    }
    void STDMETHODCALLTYPE GetDevice(ID3D11Device** d) override { real->GetDevice(d); }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID g, UINT* n, void* p) override { return real->GetPrivateData(g, n, p); }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID g, UINT n, const void* p) override { return real->SetPrivateData(g, n, p); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID g, const IUnknown* p) override { return real->SetPrivateDataInterface(g, p); }

    // stages
    void SetCb(Stage s, UINT at, UINT n, ID3D11Buffer* const* b, const UINT* first, const UINT* num) {
        Cmd& c = Put(first ? kConstants1 : kConstants, s);
        c.a = at, c.b = n;
        for (UINT i = 0; i < n && at + i < 14; ++i)
            now.s[s].cb[at + i] = b ? b[i] : nullptr, now.s[s].first[at + i] = first ? first[i] : 0, now.s[s].num[at + i] = first ? num[i] : 0;
        if (n == 1 && !first) { c.p = b ? Keep(b[0]) : nullptr; return; }
        void* q = KeepAll(b, n);
        tape->cmds.back().p = q;
        if (first) {
            UINT* x = (UINT*)tape->memory.Get(n * 8);
            memcpy(x, first, n * 4), memcpy(x + n, num, n * 4);
            tape->cmds.back().q = x;
        }
    }
    void SetSrv(Stage s, UINT at, UINT n, ID3D11ShaderResourceView* const* v) {
        for (UINT i = 0; i < n && at + i < 128; ++i) now.s[s].srv[at + i] = v ? v[i] : nullptr;
        now.s[s].srvs = std::max<int>(now.s[s].srvs, std::min(128u, at + n));
        Cmd& c = Put(kResources, s);
        c.a = at, c.b = n;
        if (n == 1) { c.p = v ? Keep(v[0]) : nullptr; return; }
        void* q = KeepAll(v, n);
        tape->cmds.back().p = q;
    }
    void SetSmp(Stage s, UINT at, UINT n, ID3D11SamplerState* const* v) {
        for (UINT i = 0; i < n && at + i < 16; ++i) now.s[s].smp[at + i] = v ? v[i] : nullptr;
        Cmd& c = Put(kSamplers, s);
        c.a = at, c.b = n;
        if (n == 1) { c.p = v ? Keep(v[0]) : nullptr; return; }
        void* q = KeepAll(v, n);
        tape->cmds.back().p = q;
    }
    template <class T> void SetSh(Stage stage, T* p, ID3D11ClassInstance* const* instances, UINT count) {
        if (count > D3D11_SHADER_MAX_INTERFACES || (count && !instances)) {
            host->Cannot("invalid shader class array");
            return;
        }
        auto& s = now.s[stage];
        s.shader = Keep(p);
        s.count = p ? count : 0;
        s.classes = s.count ? KeepAll(instances, s.count) : nullptr;
        auto& c = Put(kShader, stage);
        c.p = p;
        c.b = s.count;  // a is reserved for the rewritten shader marker
        c.q = const_cast<ID3D11ClassInstance**>(s.classes);
    }
    template <class T> void GetSh(Stage stage, T** p, ID3D11ClassInstance** out, UINT* count) {
        const auto& s = now.s[stage];
        if (p) *p = Hold(static_cast<T*>(s.shader));
        if (!count) return;
        const UINT n = out ? std::min(*count, s.count) : s.count;
        if (out) for (UINT i = 0; i < n; ++i) out[i] = Hold(s.classes[i]);
        *count = n;
    }
#define STAGE(X, Shader) \
    void STDMETHODCALLTYPE X##SetConstantBuffers(UINT a, UINT n, ID3D11Buffer* const* b) override { PASS(X##SetConstantBuffers(a, n, b)); SetCb(X, a, n, b, nullptr, nullptr); } \
    void STDMETHODCALLTYPE X##SetShaderResources(UINT a, UINT n, ID3D11ShaderResourceView* const* v) override { PASS(X##SetShaderResources(a, n, v)); SetSrv(X, a, n, v); } \
    void STDMETHODCALLTYPE X##SetShader(Shader* p, ID3D11ClassInstance* const* i, UINT n) override { PASS(X##SetShader(p, i, n)); SetSh(X, p, i, n); } \
    void STDMETHODCALLTYPE X##SetSamplers(UINT a, UINT n, ID3D11SamplerState* const* v) override { PASS(X##SetSamplers(a, n, v)); SetSmp(X, a, n, v); } \
    void STDMETHODCALLTYPE X##SetConstantBuffers1(UINT a, UINT n, ID3D11Buffer* const* b, const UINT* f, const UINT* k) override { PASS(X##SetConstantBuffers1(a, n, b, f, k)); SetCb(X, a, n, b, f, k); } \
    void STDMETHODCALLTYPE X##GetConstantBuffers(UINT a, UINT n, ID3D11Buffer** b) override { if (!Mine()) return real->X##GetConstantBuffers(a, n, b); for (UINT i = 0; i < n; ++i) b[i] = Hold(Nth(now.s[X].cb, a + i)); } \
    void STDMETHODCALLTYPE X##GetConstantBuffers1(UINT a, UINT n, ID3D11Buffer** b, UINT* f, UINT* k) override { if (!Mine()) return real->X##GetConstantBuffers1(a, n, b, f, k); \
        for (UINT i = 0; i < n; ++i) { if (b) b[i] = Hold(Nth(now.s[X].cb, a + i)); if (f) f[i] = Nth(now.s[X].first, a + i); if (k) k[i] = Nth(now.s[X].num, a + i); } } \
    void STDMETHODCALLTYPE X##GetShaderResources(UINT a, UINT n, ID3D11ShaderResourceView** v) override { if (!Mine()) return real->X##GetShaderResources(a, n, v); for (UINT i = 0; i < n; ++i) v[i] = Hold(Nth(now.s[X].srv, a + i)); } \
    void STDMETHODCALLTYPE X##GetSamplers(UINT a, UINT n, ID3D11SamplerState** v) override { if (!Mine()) return real->X##GetSamplers(a, n, v); for (UINT i = 0; i < n; ++i) v[i] = Hold(Nth(now.s[X].smp, a + i)); } \
    void STDMETHODCALLTYPE X##GetShader(Shader** p, ID3D11ClassInstance** i, UINT* n) override { \
        if (Mine()) return GetSh(X, p, i, n); \
        Shader* tmp = nullptr; real->X##GetShader(p ? p : &tmp, i, n); if (tmp) tmp->Release(); \
    }
    STAGE(VS, ID3D11VertexShader)
    STAGE(PS, ID3D11PixelShader)
    STAGE(GS, ID3D11GeometryShader)
    STAGE(HS, ID3D11HullShader)
    STAGE(DS, ID3D11DomainShader)
    STAGE(CS, ID3D11ComputeShader)
#undef STAGE

    // A transient address for an identity comparison only. The engine owns
    // the swap chain up to Off; the tape never dereferences this pointer.
    ID3D11Resource* screen = nullptr;
    ID3D11RenderTargetView* screenView = nullptr;
    uint16_t Icon() {
        auto& z = tape->icons;
        const auto tag = iconTag;
        if (!tag || tag > z.n || z.bad) return 0;
        const auto& v = now.vp[0];
        if (!screen || !now.rtv[0] || now.vps != 1 || now.scs > 1 || v.TopLeftX || v.TopLeftY ||
            v.Width != z.w || v.Height != z.h) {
            z.groups[tag-1].id = 0; // reject the whole group, including earlier draws
            return 0;
        }
        for (unsigned i=1; i<8; ++i)
            if (now.rtv[i]) { z.groups[tag-1].id = 0; return 0; }
        if (now.rtv[0] != screenView) {
            ID3D11Resource* output = nullptr;
            now.rtv[0]->GetResource(&output);
            if (output) output->Release();
            if (output != screen) { z.groups[tag-1].id = 0; return 0; }
            screenView = now.rtv[0];  // tape holds this view until the end of the frame
        }
        z.groups[tag-1].drawn = z.tagged = true;
        return tag;
    }

    // draws
    void STDMETHODCALLTYPE Draw(UINT n, UINT s) override { PASS(Draw(n, s)); Cmd& c = Put(kDraw, Icon()); c.a = n, c.b = s; }
    void STDMETHODCALLTYPE DrawIndexed(UINT n, UINT s, INT b) override { PASS(DrawIndexed(n, s, b)); Cmd& c = Put(kDrawIndexed, Icon()); c.a = n, c.b = s, c.c = (UINT)b; }
    void STDMETHODCALLTYPE DrawInstanced(UINT n, UINT i, UINT s, UINT si) override { PASS(DrawInstanced(n, i, s, si)); Cmd& c = Put(kDrawInstanced, Icon()); c.a = n, c.b = i, c.c = s, c.d = si; }
    void STDMETHODCALLTYPE DrawIndexedInstanced(UINT n, UINT i, UINT s, INT b, UINT si) override { PASS(DrawIndexedInstanced(n, i, s, b, si)); Cmd& c = Put(kDrawIndexedInstanced, Icon()); c.a = n, c.b = i, c.c = s, c.d = (UINT)b, c.e = si; }
    void STDMETHODCALLTYPE DrawAuto() override { PASS(DrawAuto()); Put(kDrawAuto); }
    void STDMETHODCALLTYPE DrawIndexedInstancedIndirect(ID3D11Buffer* b, UINT o) override { PASS(DrawIndexedInstancedIndirect(b, o)); Once("indirect draw", [&] { real->DrawIndexedInstancedIndirect(b, o); }); }
    void STDMETHODCALLTYPE DrawInstancedIndirect(ID3D11Buffer* b, UINT o) override { PASS(DrawInstancedIndirect(b, o)); Once("indirect draw", [&] { real->DrawInstancedIndirect(b, o); }); }
    void STDMETHODCALLTYPE Dispatch(UINT x, UINT y, UINT z) override { PASS(Dispatch(x, y, z)); Cmd& c = Put(kDispatch); c.a = x, c.b = y, c.c = z; }
    void STDMETHODCALLTYPE DispatchIndirect(ID3D11Buffer* b, UINT o) override { PASS(DispatchIndirect(b, o)); Once("indirect dispatch", [&] { real->DispatchIndirect(b, o); }); }

    // memory
    template <class F> auto Direct(const char* what, F f) {
        ++tape->direct;
        host->Note(what);
        host->Sync();
        struct Done { Host* h; ~Done() { h->SyncDone(); } } done{host};
        return f();
    }
    template <class F> auto Once(const char* what, F f) {   // and it would have to be made again with every picture
        host->Cannot(what);
        return Direct(what, f);
    }
    bool again = false;
    void Again(ID3D11Resource* r) {   // written before in this frame: then every replay has to write it, each time
        uint32_t& at = tape->held.Written(r);
        again = at != 0;
        if (at) tape->cmds[at - 1].stage |= kRewritten;
        at = (uint32_t)tape->cmds.size() + 1;
    }
    // Each real Map owns one level of Sync until that exact subresource is
    // unmapped. Transfers can overlap and Unmap need not follow stack order.
    struct Mapping { ID3D11Resource* resource; UINT sub; };
    std::vector<Mapping> mapped;
    struct Added { void* data = nullptr; uint64_t serial = 0; size_t syncSeen = 0; };   // buffers that are written piece by piece: where the last contents are
    std::unordered_map<ID3D11Resource*, Added> added;
    // Check only a buffer referenced before its first Map. No draw-time
    // bookkeeping. Bound across a draw is evidence, not shader reflection.
    // Stop at the FIRST write, including a copy destination. A copy source
    // is an explicit read (including partial readbacks used by bench).
    size_t BeforeAppend(ID3D11Resource* r, UINT bytes, size_t written, uint16_t first, unsigned left) const {
        bool read = false;
        if (first) {
            uint32_t vb = 0, cb[CS]{};
            // A saturated count means we cannot stop on the last unbind.
            if (left == UINT8_MAX) left = UINT_MAX;
            auto any = [&] {
                if (vb) return true;
                for (auto m : cb) if (m) return true;
                return false;
            };
            bool ib = false;
            // Bind may Keep before OR after Put. Saturation only backs up
            // the start; it never skips the resource's first appearance.
            const size_t end = written ? written : tape->cmds.size();
            for (size_t i = first > 1 ? first-2 : 0; i < end; ++i) {
                const auto& c = tape->cmds[i];
                if (c.op == kWrite || c.op == kUpdate) {
                    if (c.p == r) break;
                } else if (c.op == kCopy || c.op == kCopyRegion) {
                    auto** p = c.op == kCopyRegion ? static_cast<void**>(c.p) : nullptr;
                    if ((p ? p[1] : c.q) == r) { read = true; --left; }
                    if ((p ? p[0] : c.p) == r) {
                        // A later Map/Update, if present, is still the
                        // relevant recorded upload for the Sync check.
                        if (!written) written = i+1;
                        break;
                    }
                } else if (c.op == kClearState) {
                    vb = 0; ib = false; memset(cb, 0, sizeof cb);
                } else if (c.op == kIndex) { ib = c.p == r; if (ib) --left; }
                else if (c.op == kVertex || ((c.op == kConstants || c.op == kConstants1) && c.stage < CS)) {
                    auto& mask = c.op == kVertex ? vb : cb[c.stage];
                    const auto limit = c.op == kVertex ? Bound::kVertexSlots : 14u;
                    for (UINT j = 0; j < c.b && c.a < limit && j < limit-c.a; ++j) {
                        const auto bit = 1u << (c.a+j);
                        auto* b = c.b == 1 && c.op != kConstants1 ? c.p : static_cast<void**>(c.p)[j];
                        if (b == r) { mask |= bit; --left; }
                        else mask &= ~bit;
                    }
                } else if (c.op >= kDraw && c.op <= kDrawAuto) {
                    if (c.op != kDrawAuto && !c.a) continue;
                    if ((c.op == kDrawInstanced || c.op == kDrawIndexedInstanced) && !c.b) continue;
                    if (any() || (ib && (c.op == kDrawIndexed || c.op == kDrawIndexedInstanced))) read = true;
                }
                if (read && (written || !left)) break;
                if (!left && !ib && !any()) break;
            }
        }
        if (!written) gpu_trace::appendCross.Hit(tape->serial, bytes);
        if (read) gpu_trace::appendEarly.Hit(tape->serial, bytes);
        return written;
    }
    void Written(ID3D11Resource* r, void* q, UINT bytes, D3D11_MAPPED_SUBRESOURCE* m) {
        Again(r);
        Cmd& c = Put(kWrite, again ? kRewritten : 0);
        c.p = r, c.q = q, c.a = c.d = bytes;   // Used can trim a; d remains the mapped buffer's full size
        m->pData = q, m->RowPitch = m->DepthPitch = bytes;
    }
    HRESULT STDMETHODCALLTYPE Map(ID3D11Resource* r, UINT sub, D3D11_MAP type, UINT flags, D3D11_MAPPED_SUBRESOURCE* m) override {
        PASS(Map(r, sub, type, flags, m));
        const UINT bytes = Bytes(r);
        if (type == D3D11_MAP_WRITE_DISCARD && bytes) {
            void* q = tape->memory.Get(bytes);
            if (const auto a = added.find(r); a != added.end()) a->second = {q, tape->serial};
            return Written(r, q, bytes, m), S_OK;
        }
        if (type == D3D11_MAP_WRITE_NO_OVERWRITE && bytes) {
            // The engine (View_BufferUpload) takes a buffer nobody used in this frame and begins at its start; only within
            // the frame more is added behind. So all of it goes into one piece of memory: the first write, played before
            // anything is drawn, brings everything.
            Added& a = added[r];
            const auto written = tape->held.Written(r);  // one-based, zero if none yet
            unsigned binds;
            const auto first = tape->held.TakeFirst(r, binds);
            const size_t prior = (!written || first) ? BeforeAppend(r, bytes, written, first, binds) : written;
            // A single would-be split per played prefix, even if several
            // subsequent Maps return this very same CPU allocation.
            if (prior && prior <= tape->played &&
                (a.serial != tape->serial || a.syncSeen != tape->played)) {
                gpu_trace::appendSplit.Hit(tape->serial, bytes);
                a.syncSeen = tape->played;
            }
            if (a.serial == tape->serial) { m->pData = a.data, m->RowPitch = m->DepthPitch = bytes; return S_OK; }
            void* q = tape->memory.Get(bytes);
            if (const uint32_t at = written)   // the first time it is seen: written anew in this frame before
                if (const Cmd& c = tape->cmds[at - 1]; c.op == kWrite) memcpy(q, c.q, std::min(c.a, bytes));
            a = {q, tape->serial};
            return Written(r, q, bytes, m), S_OK;
        }
        // the real thing, held open until Unmap
        try { mapped.push_back({r, sub}); }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; } // before borrowing the context
        ++tape->direct;
        host->Note(bytes ? "a buffer is mapped to be read" : "a texture is mapped");
        host->Sync();
        const HRESULT hr = real->Map(r, sub, type, flags, m);
        if (FAILED(hr)) mapped.pop_back(), host->SyncDone();
        return hr;
    }
    void STDMETHODCALLTYPE Unmap(ID3D11Resource* r, UINT sub) override {
        PASS(Unmap(r, sub));
        if (!tape->cmds.empty()) {
            const Cmd& c = tape->cmds.back();
            if (c.op == kWrite && c.p == r && tape->held.Constant(r))
                gpu_trace::CheckConstants(c.q, c.a, tape->serial);
        }
        for (Mapping& m : mapped) if (m.resource == r && m.sub == sub) {
            real->Unmap(r, sub);
            m = mapped.back();
            mapped.pop_back();
            host->SyncDone();
            return;
        }
    }
    static UINT PixelBytes(DXGI_FORMAT f, bool& block);
    void Update(ID3D11Resource* r, UINT sub, const D3D11_BOX* box, const void* data, UINT row, UINT slice) {
        const UINT bytes = Bytes(r);
        size_t n = 0;
        if (bytes) n = box ? box->right - box->left : bytes;
        else {
            D3D11_RESOURCE_DIMENSION d;
            r->GetType(&d);
            if (d != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return Direct("update of an odd texture", [&] { real->UpdateSubresource(r, sub, box, data, row, slice); });
            D3D11_TEXTURE2D_DESC t;
            ((ID3D11Texture2D*)r)->GetDesc(&t);
            bool block = false;
            const UINT pixel = PixelBytes(t.Format, block);
            if (!pixel) return Direct("update of an unknown format", [&] { real->UpdateSubresource(r, sub, box, data, row, slice); });
            const UINT level = sub % t.MipLevels, w = box ? box->right - box->left : std::max(1u, t.Width >> level), h = box ? box->bottom - box->top : std::max(1u, t.Height >> level);
            const UINT lines = block ? (h + 3) / 4 : h, line = (block ? (w + 3) / 4 : w) * pixel;
            n = (size_t)row * (lines - 1) + line;
        }
        void* q = tape->memory.Get(n);
        memcpy(q, data, n);
        Again(r);
        Cmd& c = Put(kUpdate, again ? kRewritten : 0);
        c.p = r, c.q = q, c.a = sub, c.b = row, c.c = slice, c.d = (UINT)n;
        if (bytes && tape->held.Constant(r)) gpu_trace::CheckConstants(q, c.d, tape->serial);
        if (box) {
            Cmd x = c;
            D3D11_BOX* o = (D3D11_BOX*)tape->memory.Get(sizeof(D3D11_BOX) + 8);
            *o = *box, *(void**)(o + 1) = x.q;
            tape->cmds.back().q = o, tape->cmds.back().stage |= kBoxed;
        }
    }
    void STDMETHODCALLTYPE UpdateSubresource(ID3D11Resource* r, UINT sub, const D3D11_BOX* box, const void* data, UINT row, UINT slice) override { PASS(UpdateSubresource(r, sub, box, data, row, slice)); Update(r, sub, box, data, row, slice); }
    void STDMETHODCALLTYPE UpdateSubresource1(ID3D11Resource* r, UINT sub, const D3D11_BOX* box, const void* data, UINT row, UINT slice, UINT) override { PASS(UpdateSubresource1(r, sub, box, data, row, slice, 0)); Update(r, sub, box, data, row, slice); }
    void Region(ID3D11Resource* d, UINT ds, UINT x, UINT y, UINT z, ID3D11Resource* s, UINT ss, const D3D11_BOX* box) {
        struct A { UINT x, y, z, box; D3D11_BOX b; }* a = (A*)tape->memory.Get(sizeof(A) + 8);
        a->x = x, a->y = y, a->z = z, a->box = box != nullptr;
        if (box) a->b = *box;
        Keep(d), Keep(s);
        void** two = (void**)tape->memory.Get(16);
        two[0] = d, two[1] = s;
        Cmd& c = Put(kCopyRegion);
        c.p = two, c.q = a, c.a = ds, c.b = ss;
    }
    void STDMETHODCALLTYPE CopySubresourceRegion(ID3D11Resource* d, UINT ds, UINT x, UINT y, UINT z, ID3D11Resource* s, UINT ss, const D3D11_BOX* b) override { PASS(CopySubresourceRegion(d, ds, x, y, z, s, ss, b)); Region(d, ds, x, y, z, s, ss, b); }
    void STDMETHODCALLTYPE CopySubresourceRegion1(ID3D11Resource* d, UINT ds, UINT x, UINT y, UINT z, ID3D11Resource* s, UINT ss, const D3D11_BOX* b, UINT f) override { PASS(CopySubresourceRegion1(d, ds, x, y, z, s, ss, b, f)); Region(d, ds, x, y, z, s, ss, b); }
    void STDMETHODCALLTYPE CopyResource(ID3D11Resource* d, ID3D11Resource* s) override { PASS(CopyResource(d, s)); Keep(d), Keep(s); Cmd& c = Put(kCopy); c.p = d, c.q = s; }
    void STDMETHODCALLTYPE CopyStructureCount(ID3D11Buffer* b, UINT o, ID3D11UnorderedAccessView* v) override { PASS(CopyStructureCount(b, o, v)); Once("structure count", [&] { real->CopyStructureCount(b, o, v); }); }
    void STDMETHODCALLTYPE ResolveSubresource(ID3D11Resource* d, UINT ds, ID3D11Resource* s, UINT ss, DXGI_FORMAT f) override { PASS(ResolveSubresource(d, ds, s, ss, f)); Keep(d), Keep(s); Cmd& c = Put(kResolve); c.p = d, c.q = s, c.a = ds, c.b = ss, c.c = f; }
    void STDMETHODCALLTYPE GenerateMips(ID3D11ShaderResourceView* v) override { PASS(GenerateMips(v)); Put(kMips).p = Keep(v); }

    // fixed function
    void STDMETHODCALLTYPE IASetInputLayout(ID3D11InputLayout* p) override { PASS(IASetInputLayout(p)); now.layout = p; Put(kLayout).p = Keep(p); }
    void STDMETHODCALLTYPE IASetVertexBuffers(UINT a, UINT n, ID3D11Buffer* const* b, const UINT* s, const UINT* o) override {
        PASS(IASetVertexBuffers(a, n, b, s, o));
        for (UINT i = 0; i < n && a + i < Bound::kVertexSlots; ++i) now.vb[a + i] = b ? b[i] : nullptr, now.stride[a + i] = s ? s[i] : 0, now.offset[a + i] = o ? o[i] : 0;
        Cmd& c = Put(kVertex);
        c.a = a, c.b = n;
        if (n == 1) { c.p = b ? Keep(b[0]) : nullptr, c.c = s ? s[0] : 0, c.d = o ? o[0] : 0; return; }
        void* q = KeepAll(b, n);
        UINT* x = (UINT*)tape->memory.Get(n * 8 + 8);
        for (UINT i = 0; i < n; ++i) x[i] = s ? s[i] : 0, x[n + i] = o ? o[i] : 0;
        tape->cmds.back().p = q, tape->cmds.back().q = x;
    }
    void STDMETHODCALLTYPE IASetIndexBuffer(ID3D11Buffer* b, DXGI_FORMAT f, UINT o) override { PASS(IASetIndexBuffer(b, f, o)); now.ib = b, now.ib_format = f, now.ib_offset = o; Cmd& c = Put(kIndex); c.p = Keep(b), c.a = f, c.b = o; }
    void STDMETHODCALLTYPE IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY t) override { PASS(IASetPrimitiveTopology(t)); now.topology = t; Put(kTopology).a = t; }
    // OMSetRenderTargets implicitly unbinds overlapping inputs (#9/#7).
    // Mirror just the observed scene PS t0 case; do not clear other mips
    // or inject an extra command. Playback performs the actual unbind.
    static bool Overlaps2D(ID3D11ShaderResourceView* srv, UINT n, ID3D11RenderTargetView* const* v) {
        ID3D11Resource* in = nullptr;
        srv->GetResource(&in);
        if (!in) return false;
        bool overlap = false;
        for (UINT i = 0; i < n && !overlap; ++i) if (v[i]) {
            ID3D11Resource* out = nullptr;
            v[i]->GetResource(&out);
            if (!out) continue;
            const bool same = in == out;
            out->Release();
            if (!same) continue;
            D3D11_SHADER_RESOURCE_VIEW_DESC s{};
            D3D11_RENDER_TARGET_VIEW_DESC r{};
            srv->GetDesc(&s);
            v[i]->GetDesc(&r);
            if (s.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D && r.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D) {
                const UINT first = s.Texture2D.MostDetailedMip, mip = r.Texture2D.MipSlice;
                overlap = mip >= first && mip - first < s.Texture2D.MipLevels;
            } else if (s.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DMS && r.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DMS)
                overlap = true;
        }
        in->Release();
        return overlap;
    }
    void STDMETHODCALLTYPE OMSetRenderTargets(UINT n, ID3D11RenderTargetView* const* v, ID3D11DepthStencilView* d) override {
        PASS(OMSetRenderTargets(n, v, d));
        auto& t0 = now.s[PS].srv[0];
        if (t0 && n && v && Overlaps2D(t0, n, v)) t0 = nullptr;
        for (UINT i = 0; i < 8; ++i) now.rtv[i] = i < n && v ? v[i] : nullptr;
        now.dsv = d;
        void* q = KeepAll(v, n);
        Cmd& c = Put(kTargets);
        c.a = n, c.p = q, c.q = Keep(d);
    }
    void STDMETHODCALLTYPE OMSetRenderTargetsAndUnorderedAccessViews(UINT n, ID3D11RenderTargetView* const* v, ID3D11DepthStencilView* d, UINT a, UINT k, ID3D11UnorderedAccessView* const* u, const UINT* i) override {
        PASS(OMSetRenderTargetsAndUnorderedAccessViews(n, v, d, a, k, u, i));
        Once("targets with UAVs", [&] { real->OMSetRenderTargetsAndUnorderedAccessViews(n, v, d, a, k, u, i); });
    }
    void STDMETHODCALLTYPE OMSetBlendState(ID3D11BlendState* b, const FLOAT f[4], UINT m) override {
        PASS(OMSetBlendState(b, f, m));
        now.blend = b, now.mask = m;
        for (int i = 0; i < 4; ++i) now.factor[i] = f ? f[i] : 1.f;
        float* q = Copy(now.factor, 4);
        Cmd& c = Put(kBlend);
        c.p = Keep(b), c.q = q, c.a = m;
    }
    void STDMETHODCALLTYPE OMSetDepthStencilState(ID3D11DepthStencilState* d, UINT r) override { PASS(OMSetDepthStencilState(d, r)); now.depth = d, now.ref = r; Cmd& c = Put(kDepth); c.p = Keep(d), c.a = r; }
    void STDMETHODCALLTYPE SOSetTargets(UINT n, ID3D11Buffer* const* b, const UINT* o) override { PASS(SOSetTargets(n, b, o)); bool any = false; for (UINT i = 0; i < n; ++i) any |= b && b[i]; if (any) Once("stream output", [&] { real->SOSetTargets(n, b, o); }); }
    void STDMETHODCALLTYPE RSSetState(ID3D11RasterizerState* p) override { PASS(RSSetState(p)); now.raster = p; Put(kRaster).p = Keep(p); }
    void STDMETHODCALLTYPE RSSetViewports(UINT n, const D3D11_VIEWPORT* v) override { PASS(RSSetViewports(n, v)); now.vps = std::min(n, 16u); if (v) memcpy(now.vp, v, now.vps * sizeof *v); void* q = Copy(v, n); Cmd& c = Put(kViewports); c.a = n, c.p = q; }
    void STDMETHODCALLTYPE RSSetScissorRects(UINT n, const D3D11_RECT* v) override { PASS(RSSetScissorRects(n, v)); now.scs = std::min(n, 16u); if (v) memcpy(now.sc, v, now.scs * sizeof *v); void* q = Copy(v, n); Cmd& c = Put(kScissors); c.a = n, c.p = q; }
    void STDMETHODCALLTYPE ClearRenderTargetView(ID3D11RenderTargetView* v, const FLOAT f[4]) override { PASS(ClearRenderTargetView(v, f)); void* q = Copy(f, 4); Cmd& c = Put(kClearTarget); c.p = Keep(v), c.q = q; }
    void STDMETHODCALLTYPE ClearUnorderedAccessViewUint(ID3D11UnorderedAccessView* v, const UINT f[4]) override { PASS(ClearUnorderedAccessViewUint(v, f)); Once("clear UAV", [&] { real->ClearUnorderedAccessViewUint(v, f); }); }
    void STDMETHODCALLTYPE ClearUnorderedAccessViewFloat(ID3D11UnorderedAccessView* v, const FLOAT f[4]) override { PASS(ClearUnorderedAccessViewFloat(v, f)); Once("clear UAV", [&] { real->ClearUnorderedAccessViewFloat(v, f); }); }
    void STDMETHODCALLTYPE ClearDepthStencilView(ID3D11DepthStencilView* v, UINT f, FLOAT z, UINT8 s) override { PASS(ClearDepthStencilView(v, f, z, s)); Cmd& c = Put(kClearDepth); c.p = Keep(v), c.a = f, memcpy(&c.b, &z, 4), c.c = s; }
    void STDMETHODCALLTYPE CSSetUnorderedAccessViews(UINT a, UINT n, ID3D11UnorderedAccessView* const* u, const UINT* i) override { PASS(CSSetUnorderedAccessViews(a, n, u, i)); void* q = KeepAll(u, n); Cmd& c = Put(kUavs); c.a = a, c.b = n, c.p = q; }

    // questions
    void STDMETHODCALLTYPE Begin(ID3D11Asynchronous* q) override { PASS(Begin(q)); Put(kBegin).p = Keep(q); }
    void STDMETHODCALLTYPE End(ID3D11Asynchronous* q) override { PASS(End(q)); Put(kEnd).p = Keep(q); }
    HRESULT STDMETHODCALLTYPE GetData(ID3D11Asynchronous* q, void* p, UINT n, UINT f) override { PASS(GetData(q, p, n, f)); return Direct("query result", [&] { return real->GetData(q, p, n, f); }); }
    void STDMETHODCALLTYPE SetPredication(ID3D11Predicate* p, BOOL b) override { PASS(SetPredication(p, b)); if (p) Once("predication", [&] { real->SetPredication(p, b); }); }
    void STDMETHODCALLTYPE SetResourceMinLOD(ID3D11Resource* r, FLOAT f) override { PASS(SetResourceMinLOD(r, f)); Direct("min LOD", [&] { real->SetResourceMinLOD(r, f); }); }
    FLOAT STDMETHODCALLTYPE GetResourceMinLOD(ID3D11Resource* r) override { return real->GetResourceMinLOD(r); }
    void STDMETHODCALLTYPE ExecuteCommandList(ID3D11CommandList* l, BOOL b) override { PASS(ExecuteCommandList(l, b)); Once("command list", [&] { real->ExecuteCommandList(l, TRUE); }); }

    // what is bound
    void STDMETHODCALLTYPE IAGetInputLayout(ID3D11InputLayout** p) override { if (!Mine()) return real->IAGetInputLayout(p); *p = Hold(now.layout); }
    void STDMETHODCALLTYPE IAGetVertexBuffers(UINT a, UINT n, ID3D11Buffer** b, UINT* s, UINT* o) override { if (!Mine()) return real->IAGetVertexBuffers(a, n, b, s, o); for (UINT i = 0; i < n; ++i) { if (b) b[i] = Hold(Nth(now.vb, a + i)); if (s) s[i] = Nth(now.stride, a + i); if (o) o[i] = Nth(now.offset, a + i); } }
    void STDMETHODCALLTYPE IAGetIndexBuffer(ID3D11Buffer** b, DXGI_FORMAT* f, UINT* o) override { if (!Mine()) return real->IAGetIndexBuffer(b, f, o); if (b) *b = Hold(now.ib); if (f) *f = now.ib_format; if (o) *o = now.ib_offset; }
    void STDMETHODCALLTYPE IAGetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY* t) override { if (!Mine()) return real->IAGetPrimitiveTopology(t); *t = now.topology; }
    void STDMETHODCALLTYPE GetPredication(ID3D11Predicate** p, BOOL* b) override { if (!Mine()) return real->GetPredication(p, b); if (p) *p = nullptr; if (b) *b = FALSE; }
    void STDMETHODCALLTYPE OMGetRenderTargets(UINT n, ID3D11RenderTargetView** v, ID3D11DepthStencilView** d) override { if (!Mine()) return real->OMGetRenderTargets(n, v, d); for (UINT i = 0; v && i < n; ++i) v[i] = Hold(Nth(now.rtv, i)); if (d) *d = Hold(now.dsv); }
    void STDMETHODCALLTYPE OMGetRenderTargetsAndUnorderedAccessViews(UINT n, ID3D11RenderTargetView** v, ID3D11DepthStencilView** d, UINT a, UINT k, ID3D11UnorderedAccessView** u) override { if (!Mine()) return real->OMGetRenderTargetsAndUnorderedAccessViews(n, v, d, a, k, u); OMGetRenderTargets(n, v, d); for (UINT i = 0; u && i < k; ++i) u[i] = nullptr; }
    void STDMETHODCALLTYPE OMGetBlendState(ID3D11BlendState** b, FLOAT f[4], UINT* m) override { if (!Mine()) return real->OMGetBlendState(b, f, m); if (b) *b = Hold(now.blend); if (f) memcpy(f, now.factor, 16); if (m) *m = now.mask; }
    void STDMETHODCALLTYPE OMGetDepthStencilState(ID3D11DepthStencilState** d, UINT* r) override { if (!Mine()) return real->OMGetDepthStencilState(d, r); if (d) *d = Hold(now.depth); if (r) *r = now.ref; }
    void STDMETHODCALLTYPE SOGetTargets(UINT n, ID3D11Buffer** b) override { if (!Mine()) return real->SOGetTargets(n, b); for (UINT i = 0; i < n; ++i) b[i] = nullptr; }
    void STDMETHODCALLTYPE RSGetState(ID3D11RasterizerState** p) override { if (!Mine()) return real->RSGetState(p); *p = Hold(now.raster); }
    template <class T, size_t N> static void Ranges(UINT* n, T* v, const T (&src)[N], UINT actual) {
        if (!n) return;
        if (!v) { *n = actual; return; }
        const UINT capacity = std::min(*n, UINT(N));
        *n = std::min(capacity, actual);
        memcpy(v, src, *n * sizeof(T));
        if (*n < capacity) memset(v + *n, 0, (capacity-*n) * sizeof(T));
    }
    void STDMETHODCALLTYPE RSGetViewports(UINT* n, D3D11_VIEWPORT* v) override {
        if (!Mine()) return real->RSGetViewports(n, v);
        Ranges(n, v, now.vp, now.vps);
    }
    void STDMETHODCALLTYPE RSGetScissorRects(UINT* n, D3D11_RECT* v) override {
        if (!Mine()) return real->RSGetScissorRects(n, v);
        Ranges(n, v, now.sc, now.scs);
    }
    void STDMETHODCALLTYPE CSGetUnorderedAccessViews(UINT a, UINT n, ID3D11UnorderedAccessView** u) override { if (!Mine()) return real->CSGetUnorderedAccessViews(a, n, u); for (UINT i = 0; i < n; ++i) u[i] = nullptr; }

    // the whole
    void STDMETHODCALLTYPE ClearState() override { PASS(ClearState()); now = Bound{}; Put(kClearState); }
    void STDMETHODCALLTYPE Flush() override { PASS(Flush()); }
    D3D11_DEVICE_CONTEXT_TYPE STDMETHODCALLTYPE GetType() override { return D3D11_DEVICE_CONTEXT_IMMEDIATE; }
    UINT STDMETHODCALLTYPE GetContextFlags() override { return real->GetContextFlags(); }
    HRESULT STDMETHODCALLTYPE FinishCommandList(BOOL b, ID3D11CommandList** l) override { return real->FinishCommandList(b, l); }
    void STDMETHODCALLTYPE DiscardResource(ID3D11Resource* r) override { if (!Mine()) real->DiscardResource(r); }   // hints
    void STDMETHODCALLTYPE DiscardView(ID3D11View* v) override { if (!Mine()) real->DiscardView(v); }
    void STDMETHODCALLTYPE DiscardView1(ID3D11View* v, const D3D11_RECT* r, UINT n) override { if (!Mine()) real->DiscardView1(v, r, n); }
    void STDMETHODCALLTYPE SwapDeviceContextState(ID3DDeviceContextState* s, ID3DDeviceContextState** p) override { if (!Mine()) return real->SwapDeviceContextState(s, p); Once("context state", [&] { real->SwapDeviceContextState(s, p); }); }
    void STDMETHODCALLTYPE ClearView(ID3D11View* v, const FLOAT f[4], const D3D11_RECT* r, UINT n) override { if (!Mine()) return real->ClearView(v, f, r, n); Once("clear view", [&] { real->ClearView(v, f, r, n); }); }
#undef PASS
};

inline UINT Recorder::PixelBytes(DXGI_FORMAT f, bool& block) {
    block = false;
    switch (f) {
    case DXGI_FORMAT_R32G32B32A32_FLOAT: case DXGI_FORMAT_R32G32B32A32_UINT: case DXGI_FORMAT_R32G32B32A32_TYPELESS: return 16;
    case DXGI_FORMAT_R32G32B32_FLOAT: return 12;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R16G16B16A16_UNORM: case DXGI_FORMAT_R16G16B16A16_UINT: case DXGI_FORMAT_R32G32_FLOAT: return 8;
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UINT: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_R10G10B10A2_UNORM: case DXGI_FORMAT_R11G11B10_FLOAT: case DXGI_FORMAT_R16G16_FLOAT: case DXGI_FORMAT_R16G16_UNORM: case DXGI_FORMAT_R32_FLOAT: case DXGI_FORMAT_R32_UINT: return 4;
    case DXGI_FORMAT_R16_FLOAT: case DXGI_FORMAT_R16_UNORM: case DXGI_FORMAT_R16_UINT: case DXGI_FORMAT_R8G8_UNORM: case DXGI_FORMAT_B5G6R5_UNORM: case DXGI_FORMAT_B5G5R5A1_UNORM: return 2;
    case DXGI_FORMAT_R8_UNORM: case DXGI_FORMAT_A8_UNORM: case DXGI_FORMAT_R8_UINT: return 1;
    case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC1_UNORM_SRGB: case DXGI_FORMAT_BC1_TYPELESS: case DXGI_FORMAT_BC4_UNORM: case DXGI_FORMAT_BC4_SNORM: return block = true, 8;
    case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB: case DXGI_FORMAT_BC3_TYPELESS: case DXGI_FORMAT_BC5_UNORM: case DXGI_FORMAT_BC6H_UF16: case DXGI_FORMAT_BC7_UNORM: case DXGI_FORMAT_BC7_UNORM_SRGB: return block = true, 16;
    default: return 0;
    }
}

inline void Recorder::ReadState() {
    now = Bound{};
    ID3D11DeviceContext1* c = real;
    const auto drop = [](IUnknown* p) { if (p) p->Release(); };   // the context itself holds what is bound
#define READ(X, Shader) { auto& s = now.s[X]; Shader* p = nullptr; s.count = D3D11_SHADER_MAX_INTERFACES; \
        c->X##GetShader(&p, initial[X], &s.count); s.shader = p; drop(p); \
        s.classes = s.count ? initial[X] : nullptr; for (UINT j = 0; j < s.count; ++j) drop(initial[X][j]); \
        c->X##GetConstantBuffers1(0, 14, s.cb, s.first, s.num); for (int i = 0; i < 14; ++i) { drop(s.cb[i]); if (s.num[i] >= 4096 && !s.first[i]) s.num[i] = 0; } \
        c->X##GetShaderResources(0, 128, s.srv); for (int i = 0; i < 128; ++i) { drop(s.srv[i]); if (s.srv[i]) s.srvs = i + 1; } \
        c->X##GetSamplers(0, 16, s.smp); for (auto* p : s.smp) drop(p); }
    READ(VS, ID3D11VertexShader) READ(PS, ID3D11PixelShader) READ(GS, ID3D11GeometryShader) READ(HS, ID3D11HullShader) READ(DS, ID3D11DomainShader) READ(CS, ID3D11ComputeShader)
#undef READ
    c->IAGetInputLayout(&now.layout), drop(now.layout);
    c->IAGetVertexBuffers(0, Bound::kVertexSlots, now.vb, now.stride, now.offset);
    for (auto* p : now.vb) drop(p);
    c->IAGetIndexBuffer(&now.ib, &now.ib_format, &now.ib_offset), drop(now.ib);
    c->IAGetPrimitiveTopology(&now.topology);
    c->OMGetRenderTargets(8, now.rtv, &now.dsv);
    for (auto* p : now.rtv) drop(p);
    drop(now.dsv);
    c->OMGetBlendState(&now.blend, now.factor, &now.mask), drop(now.blend);
    c->OMGetDepthStencilState(&now.depth, &now.ref), drop(now.depth);
    c->RSGetState(&now.raster), drop(now.raster);
    now.vps = 16, c->RSGetViewports(&now.vps, now.vp);
    now.scs = 16, c->RSGetScissorRects(&now.scs, now.sc);
}

inline void Recorder::WriteState() {
    const Bound b = now;
    Put(kClearState);
    if (b.rtv[0] || b.dsv) { int n = 8; while (n && !b.rtv[n - 1]) --n; OMSetRenderTargets(n, b.rtv, b.dsv); }
    if (b.vps) RSSetViewports(b.vps, b.vp);
    if (b.scs) RSSetScissorRects(b.scs, b.sc);
    if (b.layout) IASetInputLayout(b.layout);
    int n = Bound::kVertexSlots;
    while (n && !b.vb[n - 1]) --n;
    if (n) IASetVertexBuffers(0, n, b.vb, b.stride, b.offset);
    if (b.ib) IASetIndexBuffer(b.ib, b.ib_format, b.ib_offset);
    IASetPrimitiveTopology(b.topology);
    OMSetBlendState(b.blend, b.factor, b.mask);
    OMSetDepthStencilState(b.depth, b.ref);
    RSSetState(b.raster);
    for (int s = 0; s < kStages; ++s) {
        const auto& x = b.s[s];
        if (x.shader) SetSh(Stage(s), static_cast<ID3D11DeviceChild*>(x.shader), x.classes, x.count);
        for (UINT i = 0; i < 14; ++i) if (x.cb[i]) SetCb((Stage)s, i, 1, &x.cb[i], x.num[i] ? &x.first[i] : nullptr, x.num[i] ? &x.num[i] : nullptr);
        for (UINT i = 0; i < (UINT)x.srvs; ++i) if (x.srv[i]) SetSrv((Stage)s, i, 1, &x.srv[i]);
        for (UINT i = 0; i < 16; ++i) if (x.smp[i]) SetSmp((Stage)s, i, 1, &x.smp[i]);
    }
}
}  // namespace perf::scene
