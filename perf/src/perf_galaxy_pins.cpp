#include "galaxy/pins.hpp"
#include "galaxy/capture.hpp"
#include "galaxy/engine.hpp"
#include "galaxy/preparation.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"

#include <cstdio>
#include <cstring>
#include <new>

extern "C" {
void PinAdvance();
void* PinOriginal;
volatile LONG PinMode, PinVerify;
}

namespace perf::galaxy::pins {
namespace {
using P = uintptr_t;
using Buf = ID3D11Buffer;
using Ctx = ID3D11DeviceContext;
using engine::Read;
using N = unsigned long long;
constexpr UINT stride = 256;
constexpr UINT width = 16 * sizeof(float) + sdk::rt::Pin_stride;
constexpr int limit = 4096;
static_assert(width == 112 && sdk::rt::Pin_patchBytes == 8);
P image{};
bool installed;
std::atomic<bool> fault{};
std::atomic<N> passed{}, merges{}, warm{}, bypass{}, checked{}, checkedEnds{}, diff{}, maps{};
struct Page : PinInterfaces<ComPtr<Ctx>, ComPtr<ID3D11DeviceContext1>> {
    ComPtr<Buf> buf;
    UINT size{};
    bool init(Ctx* p, UINT n) {
        const auto ms = native ? 0ull : GetTickCount64();
        if (!native && (unsupported || !retry.due(ms) || p->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)) return false;
        if (!native && !acquire(p, ms, [](Ctx* ctx, ComPtr<ID3D11DeviceContext1>& next) -> HRESULT {
            ComPtr<ID3D11Device> d;
            ctx->GetDevice(&d);
            if (!d) return E_FAIL;
            D3D11_FEATURE_DATA_D3D11_OPTIONS opts{};
            HRESULT hr = d->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &opts, sizeof opts);
            if (FAILED(hr)) return hr;
            if (!opts.ConstantBufferOffsetting) return DXGI_ERROR_UNSUPPORTED;
            return ctx->QueryInterface(IID_PPV_ARGS(&next));
        })) return false;
        if (!c || native.Get() != p) return false;
        if (size >= n) return true;
        ComPtr<ID3D11Device> d;
        p->GetDevice(&d);
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = (n * stride + 65535u) & ~65535u;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        ComPtr<Buf> b;
        if (!d || FAILED(d->CreateBuffer(&desc, nullptr, &b))) return false;
        buf = b;
        size = desc.ByteWidth / stride;
        return true;
    }
    // This is also the shadow in verify mode. Never read a write-combined mapping.
    struct alignas(16) Item { unsigned char data[width], zero[stride - width]; };
    Item rows[limit];
    // No map, game, wrapper, resource-pool or bank pointer crosses a call.
    int count{}, start{}, audit{};
    bool verify{}, active{};
    void mismatch() {
        ++diff;
        if (!fault.exchange(true)) {
            state::Note(state::Id::PinHook, state::Level::Locked, "row or binding mismatch");
            Log("galaxy_pin_batch: row or binding mismatch; disabled");
        }
    }
    bool nativeRow(P owner, P src, int i) {
        if (!owner || i < 0 || i >= count || Read<int>(owner, sdk::rt::Pin_count) != count) return false;
        P cb = Read<P>(owner, sdk::rt::Pin_cb);
        P renderer = Read<P>(image, sdk::glob::Pin_renderer);
        if (!cb || !renderer || Read<N>(cb, sdk::rt::Pin_stamp) != Read<N>(renderer, sdk::rt::Pin_frame)) return false;
        unsigned bucket = Read<unsigned>(renderer, sdk::rt::Pin_bucket);
        if (bucket >= sdk::rt::Pin_current / sdk::rt::Pin_bankStride) return false;
        P pool = cb + bucket * sdk::rt::Pin_bankStride;
        P bank = Read<P>(pool, sdk::rt::Pin_bankData);
        if (!bank || Read<int>(pool, sdk::rt::Pin_bankCount) < start + count ||
            Read<int>(cb, sdk::rt::Pin_cursor) != start + i + 1 ||
            Read<Buf*>(cb, sdk::rt::Pin_current) != Read<Buf*>(bank, (start + i) * sizeof(P)) ||
            std::memcmp(rows[i].data, (void*)src, width)) return false;
        ComPtr<Buf> ps, vs;
        native->PSGetConstantBuffers(0, 1, &ps);
        native->VSGetConstantBuffers(0, 1, &vs);
        return ps && ps.Get() == vs.Get() && ps.Get() == Read<Buf*>(cb, sdk::rt::Pin_current);
    }
};
Page* page; // exclusively render-owned, discarded with the output chain
bool backend() {
    return Read<P>(image, sdk::glob::Mesh_UploadSlot) == image + sdk::fn::Mesh_Upload &&
           Read<P>(image, sdk::glob::Mesh_BindSlot) == image + sdk::fn::Mesh_BindConstants &&
           Read<P>(image, sdk::glob::View_DrawSlot) == image + sdk::fn::Galaxy_draw &&
           !Read<uint8_t>(image, sdk::glob::Pin_stop);
}
// The first and last updates, every allocation, and every bind outside this
// consecutive list remain native. The middle resources are scratch, not read
// by any of the three calls between binds. Never publish a page as a small CB.
P first(P wrapper, P owner, P src, int n, int mode) {
    if (n < 4 || n > limit || !wrapper || !owner || !backend() ||
        !Read<uint8_t>(wrapper, sdk::rt::Pin_ready) || Read<int>(owner, sdk::rt::Pin_count) != n) return 0;
    Ctx* context = Read<Ctx*>(wrapper, sdk::rt::Galaxy_contextAt);
    if (!context || !Accept(context)) return 0;
    const UINT vertices = Read<UINT>(wrapper, sdk::rt::Galaxy_vertexCount);
    const auto data = Read<P>(owner, sdk::rt::Pin_array), cb = Read<P>(owner, sdk::rt::Pin_cb);
    auto device = Read<P>(image, sdk::glob::Pin_renderer);
    if (!vertices || !data || !cb || !device || Read<UINT>(cb, sdk::rt::MeshBuffer_count) != width / 4u ||
        Read<N>(cb, sdk::rt::Pin_stamp) != Read<N>(device, sdk::rt::Pin_frame)) return 0;
    int pool = Read<int>(device, sdk::rt::Pin_bucket), start = Read<int>(cb, sdk::rt::Pin_cursor);
    if (unsigned(pool) >= sdk::rt::Pin_current / sdk::rt::Pin_bankStride || start < 1 || start > (INT_MAX - n)) return 0;
    --start;
    P bank = cb + pool * sdk::rt::Pin_bankStride;
    auto entries = Read<P>(bank, sdk::rt::Pin_bankData);
    if (!entries || Read<int>(bank, sdk::rt::Pin_bankCount) < start + n) { ++warm; return 0; }
    for (int i = 0; i < n; ++i)
        if (!Read<P>(entries, (i + start) * sizeof(P))) return 0;
    if (!page) page = new(std::nothrow) Page;
    if (!page || !page->init(context, n)) return 0;
    auto& p = *page;
    p.count = n; p.start = start;
    p.active = false; p.verify = mode == 2; p.audit = 1;
    for (int i = 0; i < n; ++i) {
        auto& item = p.rows[i];
        std::memcpy(item.data, (void*)src, 16 * sizeof(float));
        std::memcpy(item.data + 16 * sizeof(float), (void*)(data + i * sdk::rt::Pin_stride), sdk::rt::Pin_stride);
        std::memset(item.zero, 0, sizeof item.zero);
    }
    if (!p.nativeRow(owner, src, 0)) { p.mismatch(); return 0; }
    ++checkedEnds;
    if (p.verify) { PinVerify = 1; ++checked; p.active = true; return 0; }
    D3D11_MAPPED_SUBRESOURCE m{};
    auto* large = p.buf.Get();
    if (FAILED(context->Map(large, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return 0;
    std::memcpy(m.pData, p.rows, n * stride);
    context->Unmap(large, 0);
    ++maps;
    // Once submitted we cannot play the first entries again. All fallible
    // operations precede this loop. The native last bind restores both stages.
    constexpr UINT units = stride / 16;
    auto* c = p.c.Get();
    for (int i = 1; i < n - 1; ++i) {
        UINT offset = i * units;
        c->PSSetConstantBuffers1(0, 1, &large, &offset, &units);
        c->VSSetConstantBuffers1(0, 1, &large, &offset, &units);
        context->Draw(vertices, 0);
    }
    *reinterpret_cast<int*>(cb + sdk::rt::Pin_cursor) = start + n - 1;
    p.active = true;
    Credit(n - 2);
    merges += n - 2;
    return (n - 2) * sdk::rt::Pin_stride;
}
} // namespace

extern "C" P PinMore(P wrapper, P owner, P stack, P left, P offset) {
    if (!IsOwner() || fault.load(std::memory_order_relaxed)) return 0;
    P src = stack + sdk::rt::Pin_stackVP;
    if (!offset) {
        PinVerify = 0;
        if (page) page->active = false;
        auto mode = PinMode;
        if (!mode) return 0;
        auto result = first(wrapper, owner, src, int(left), mode);
        if (!page || !page->active) ++bypass;
        else ++passed;
        return result;
    }
    if (page && page->active && (left == 1 || page->verify)) {
        int i = page->count - int(left);
        bool bad = i < 0 || offset != P(i) * sdk::rt::Pin_stride || !page->nativeRow(owner, src, i);
        if (page->verify) {
            ++checked;
            if (i != page->audit++) bad = true;
        }
        if (left == 1) { PinVerify = 0; ++checkedEnds; page->active = false; }
        if (bad) page->mismatch();
    }
    return 0;
}
void Release() {
    PinVerify = 0;
    delete page;
    page = nullptr;
    state::Clear(state::Id::PinDevice);
}
void Install(P base) {
    image = base;
    auto same = [&](P at, size_t bytes, uint32_t hash) {
        auto p = (const uint8_t*)(image + at);
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < bytes; ++i) h = (h ^ p[i]) * 16777619u;
        return h == hash;
    };
    auto target = (void*)(image + sdk::site::Galaxy_pinSite);
    installed = same(sdk::glob::Pin_pass, sdk::rt::Pin_pass_bytes, sdk::rt::Pin_pass_fingerprint) &&
        same(sdk::fn::Mesh_Context, sdk::rt::Mesh_Context_bytes, sdk::rt::Mesh_Context_fingerprint) &&
        same(sdk::fn::Mesh_BindConstants, sdk::rt::Mesh_BindConstants_bytes, sdk::rt::Mesh_BindConstants_fingerprint) &&
        same(sdk::fn::Mesh_Upload, sdk::rt::Mesh_Upload_bytes, sdk::rt::Mesh_Upload_fingerprint) &&
        same(sdk::fn::Galaxy_draw, sdk::rt::View_DrawVertices_bytes, sdk::rt::View_DrawVertices_fingerprint) &&
        MH_CreateHook(target, (void*)PinAdvance, &PinOriginal) == MH_OK && EnableHook(target) == MH_OK;
    if (!installed) {
        state::Note(state::Id::PinHook, state::Level::Locked, "pin loop signature or hook unavailable");
        Log("galaxy_pin_batch: unavailable, loop or backend differs");
    }
}
void Configure(int mode) {
    InterlockedExchange(&PinMode, installed && (mode == 1 || mode == 2) ? mode : 0);
}
std::string Stats() {
    char buf[256];
    std::snprintf(buf, sizeof buf, "galaxy_pin_batch=%ld(batch=%llu folded=%llu warm=%llu fallback=%llu maps=%llu checked=%llu ends=%llu diff=%llu)",
                  PinMode, passed.load(), merges.load(), warm.load(), bypass.load(), maps.load(), checked.load(), checkedEnds.load(), diff.load());
    return buf;
}
} // namespace perf::galaxy::pins
