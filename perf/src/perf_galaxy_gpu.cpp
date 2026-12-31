#include "perf_gpu_trace.hpp"
#include "galaxy/world.hpp"
#include "galaxy/shaders.hpp"
#include "perf_retry.hpp"
#include "perf_fault.hpp"

#include <d3dcompiler.h>
#include <algorithm>
#include <cstring>
#include <new>

namespace perf::galaxy {
namespace {
using Tex = ID3D11Texture2D;
using Rtv = ID3D11RenderTargetView;
using Srv = ID3D11ShaderResourceView;
using Uav = ID3D11UnorderedAccessView;
using Ctx = ID3D11DeviceContext;
using Buf = ID3D11Buffer;

constexpr UINT Columns = 16, PageSlots = 32, SheetW = CX * Columns, SheetH = CY * 2;
constexpr UINT Capacity = (AW / CX) * (AH / CY);
constexpr UINT Header = 48, Width = 4096, Initial = 8192, MaxTiles = Capacity * 180;
static_assert(CX == 320 && CY == 144 && AW == 5120 && AH == 9216 && MaxTiles <= Width * Header);
constexpr DXGI_FORMAT Color = DXGI_FORMAT_R8G8B8A8_UNORM, Hdr = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr DXGI_FORMAT Transmission = DXGI_FORMAT_R16_FLOAT;

// The first 48 rows hold a 24-bit page+1 index for each 16x16 logical block.
// No readback of pixels; the only returned data is occupancy + an edge flag.
constexpr char SparseSource[] = R"hlsl(
     Texture2D<float4> Atlas:register(t0);
     RWBuffer<uint> Flag:register(u0);
     RWTexture2D<unorm float4> Dst:register(u1);
     cbuffer Page:register(b0){uint startSlot;uint capacity;uint wide;uint pad;}
     groupshared uint nz;
     groupshared uint page;
     [numthreads(16,16,1)]
     void pack(uint3 g:SV_GroupID,uint3 id:SV_GroupThreadID,uint lane:SV_GroupIndex){
       uint2 base=uint2(g.z%16,g.z/16)*uint2(320,144);
       uint2 p=g.xy*16+id.xy;
       float4 c=Atlas.Load(int3(base+p,0));
       if(lane==0){nz=0;page=0;}
       GroupMemoryBarrierWithGroupSync();
       if(any(c!=0)){
         InterlockedOr(nz,1);
         uint flag=1u<<g.z;
         bool head=(wide&flag)!=0, tail=(wide&(flag>>1))!=0;
         // A wide group reserves a second tile. The internal seam isn't
         // an edge. A second spill (x=447) still invalidates the whole frame.
         bool right=!head&&p.x==(tail?127:319);
         if((!tail&&p.x==0)||right||p.y==0||p.y==143)
            InterlockedMax(Flag[1], ((startSlot+g.z+1)<<1) | (right&&!tail ? 1u : 0u));
       }
       GroupMemoryBarrierWithGroupSync();
       if(lane==0){
          uint key=(startSlot+g.z)*180+20*g.y+g.x;
          if(nz!=0){
             uint addr;InterlockedAdd(Flag[0],1,addr);
             if(addr<capacity)page=addr+1;
          }
          Dst[uint2(key&4095,key>>12)]=float4(page&255,(page>>8)&255,(page>>16)&255,0)/255.0;
       }
       GroupMemoryBarrierWithGroupSync();
       if(page>0){
          uint q=page-1;
          Dst[uint2((q&255)*16,48+(q>>8)*16)+id.xy]=c;
       }
     }
   )hlsl";
constexpr char HdrSource[] = R"hlsl(
    Texture2D<float4> H : register(t0);
    RWTexture2D<unorm float4> C : register(u0);
    [numthreads(8,8,1)] void pack(uint3 id:SV_DispatchThreadID){
        uint w,h;H.GetDimensions(w,h);if(id.x>=w||id.y>=h)return;
        uint3 x=f32tof16(clamp(H.Load(int3(id.xy,0)).rgb,0,65024));
        uint bits=min(1983u,(x.x+8u)>>4) | (min(1983u,(x.y+8u)>>4)<<11) | (min(991u,(x.z+16u)>>5)<<22);
        C[id.xy]=float4(bits&255u,(bits>>8)&255u,(bits>>16)&255u,bits>>24)/255.;
    })hlsl";

ShaderBytes sparseBytes, hdrBytes;

static void repeat(Ctx* ctx, const Draw& draw) {
    switch (draw.kind) {
    case DrawKind::Plain:
        ctx->Draw(draw.count, draw.start);
        break;
    case DrawKind::Indexed:
        ctx->DrawIndexed(draw.count, 0, int(draw.start));
        break;
    case DrawKind::Instanced:
        ctx->DrawIndexedInstanced(draw.count, draw.instances, 0, 0, 0);
        break;
    }
}

static bool dimensions(const D3D11_TEXTURE2D_DESC& d, DXGI_FORMAT format) {
    return d.Width == UINT(W) && d.Height == UINT(H) && d.ArraySize == 1 && d.MipLevels == 1 && d.Format == format;
}

static void copy(Ctx* ctx, Tex* dst, Tex* src, const D3D11_TEXTURE2D_DESC& d) {
    if (d.SampleDesc.Count > 1)
        ctx->ResolveSubresource(dst, 0, src, 0, d.Format);
    else
        ctx->CopyResource(dst, src);
}

static D3D11_TEXTURE2D_DESC desc(UINT w, UINT h, DXGI_FORMAT format, UINT bind,
                                 DXGI_SAMPLE_DESC samples = {1, 0}) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.Format = format;
    d.MipLevels = d.ArraySize = 1;
    d.SampleDesc = samples;
    d.BindFlags = bind;
    d.Usage = D3D11_USAGE_DEFAULT;
    return d;
}

static bool share(Tex* texture, HANDLE& handle) {
    ComPtr<IDXGIResource> dx;
    return SUCCEEDED(texture->QueryInterface(IID_PPV_ARGS(&dx))) && SUCCEEDED(dx->GetSharedHandle(&handle)) &&
           handle;
}

struct Target {
    ComPtr<Tex> tex;
    ComPtr<Rtv> view;
    bool init(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT format, DXGI_SAMPLE_DESC samples) {
        auto d = desc(w, h, format, D3D11_BIND_RENDER_TARGET, samples);
        return SUCCEEDED(device->CreateTexture2D(&d, nullptr, &tex)) &&
               SUCCEEDED(device->CreateRenderTargetView(tex.Get(), nullptr, &view));
    }
    void clear(Ctx* ctx, float red = 0.f) {
        float values[4]{red};
        ctx->ClearRenderTargetView(view.Get(), values);
    }
};

struct Resolve {
    ComPtr<Tex> tex;
    ComPtr<Srv> srv;
    bool init(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT format) {
        auto d = desc(w, h, format, D3D11_BIND_SHADER_RESOURCE);
        return SUCCEEDED(device->CreateTexture2D(&d, nullptr, &tex)) &&
               SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, &srv));
    }
};

// Bind only private resources. Preserve the game's UAV counters and all
// touched CS bindings; reject dynamic shader linkage without modifying it.
static bool dispatch(Ctx* ctx, ID3D11ComputeShader* shader, Srv* src, Uav** outputs, UINT count, Buf* constants,
                     UINT x, UINT y, UINT z) {
    ComPtr<ID3D11ComputeShader> prev;
    UINT classes = 0;
    ctx->CSGetShader(&prev, nullptr, &classes);
    if (classes) return false;
    ComPtr<Srv> input;
    ComPtr<Buf> buffer;
    ctx->CSGetShaderResources(0, 1, &input);
    if (constants) ctx->CSGetConstantBuffers(0, 1, &buffer);
    Uav* old[2]{};
    ctx->CSGetUnorderedAccessViews(0, count, old);
    UINT keep[2]{~0u, ~0u};
    ctx->CSSetShader(shader, nullptr, 0);
    ctx->CSSetShaderResources(0, 1, &src);
    if (constants) ctx->CSSetConstantBuffers(0, 1, &constants);
    ctx->CSSetUnorderedAccessViews(0, count, outputs, keep);
    ctx->Dispatch(x, y, z);
    ctx->CSSetUnorderedAccessViews(0, count, old, keep);
    for (auto* view : old)
        if (view) view->Release();
    ctx->CSSetShaderResources(0, 1, input.GetAddressOf());
    if (constants) ctx->CSSetConstantBuffers(0, 1, buffer.GetAddressOf());
    ctx->CSSetShader(prev.Get(), nullptr, 0);
    return true;
}

// A single bound color target is required. Never silently drop a second MRT.
struct Output {
    ComPtr<Rtv> color;
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11BlendState> blend;
    float factors[4]{};
    UINT samples{};
    bool get(Ctx* ctx) {
        Rtv* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, targets, &depth);
        color.Attach(targets[0]);
        bool single = !!color;
        for (UINT i = 1; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++) {
            if (targets[i]) {
                single = false;
                targets[i]->Release();
            }
        }
        return single;
    }
    void readBlend(Ctx* ctx) { ctx->OMGetBlendState(blend.ReleaseAndGetAddressOf(), factors, &samples); }
    void draw(Ctx* ctx, Rtv* dest, ID3D11DepthStencilView* dsv, ID3D11BlendState* state, const Draw& draw) {
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(1, &dest, dsv, 1, D3D11_KEEP_UNORDERED_ACCESS_VIEWS,
                                                       nullptr, nullptr);
        ctx->OMSetBlendState(state, factors, samples);
        repeat(ctx, draw);
        ctx->OMSetBlendState(blend.Get(), factors, samples);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(1, color.GetAddressOf(), depth.Get(), 1,
                                                       D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    }
};

struct Slot {
    ComPtr<Tex> textures[Ntex];
    ComPtr<Uav> hdr[2], blocks;
    ComPtr<Buf> metadata;
    ComPtr<ID3D11Query> event;
    UINT tiles{};
};

class Producer final : public Gpu {
    Shared& shared;
    ComPtr<ID3D11Device> dev;
    ComPtr<Ctx> ctx;
    ComPtr<IDXGIAdapter3> adapter;
    DXGI_SAMPLE_DESC samples{}, skySamples{};
    Target top, sheet, transmission;
    Resolve scratch, linear;
    Slot ring[Ring];
    uint64_t submitted{}, completeThrough{}, tag[Ring]{};
    ComPtr<ID3D11ComputeShader> sparse, compress;
    ComPtr<Buf> counters, params;
    ComPtr<Uav> counts;
    ComPtr<ID3D11BlendState> fixed[5], skyBlend, cacheBlend;
    ComPtr<ID3D11RasterizerState> cacheRaster, scissorRaster;
    D3D11_RASTERIZER_DESC rasterDesc{};
    // All chain/RT references below are released by Reset before returning to the game.
    ComPtr<Tex> scene, back, low;
    bool restoredLow{};
    ComPtr<Rtv> backView;
    Output bound;
    int current = -1, mode = -1;
    bool fault = false, world = false;
    UINT required = Initial, packed{}, wideMask{};
    uint64_t budget{};
    ULONGLONG nextBudgetCheck{};
    bool spareBudget{};
    bool fatal(const char* cause, bool transient = true) {
        const auto hr = dev ? dev->GetDeviceRemovedReason() : S_OK;
        if (FAILED(hr)) {
            gpu_trace::Lost(gpu_trace::Role::Capture, cause, hr, dev.Get());
            shared.fail("producer device lost", false);
        } else
            shared.fail(cause, transient);
        return false;
    }
    // Conservative local-segment charge: all shared textures twice, four
    // keyframe slots, MSAA targets, resolves, composition buffers, alignment.
    // Replacements are admitted only for a consumer-retired slot.
    static constexpr uint64_t MiB = 1ull << 20;
    bool fits(UINT maxTiles, UINT prefixes) {
        uint64_t px = uint64_t(W) * H;
        uint64_t work = uint64_t(SheetW) * SheetH * 4 * (1 + samples.Count);
        uint64_t sceneBytes = px * (4 * samples.Count + 2 * std::max(samples.Count, skySamples.Count) + 8 + 8);
        uint64_t slots = 2ull * (px * (Ring * 18 + prefixes * 4) +
                                 Ring * uint64_t(Width) * (Header + ((maxTiles + 255) / 256) * 16) * 4);
        auto estimate = work + sceneBytes + slots + 96 * MiB;
        return estimate <= budget;
    }
    UINT preCount() const {
        UINT count = 0;
        for (auto& slot : ring)
            if (slot.textures[6]) ++count;
        return count;
    }
    bool makeAtlas(int i, UINT amount) {
        UINT cap = std::min(MaxTiles, (amount + 255u) & ~255u);
        if (!fits(cap, preCount())) return fatal("galaxy atlas memory budget");
        auto d = desc(Width, Header + 16 * ((cap + 255) / 256), Color,
                      D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS);
        d.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
        ComPtr<Tex> tex;
        ComPtr<Uav> view;
        HANDLE h{};
        if (FAILED(dev->CreateTexture2D(&d, nullptr, &tex)) ||
            FAILED(dev->CreateUnorderedAccessView(tex.Get(), nullptr, &view)) || !share(tex.Get(), h))
            return fatal("galaxy shared atlas");
        ring[i].textures[5] = tex;
        ring[i].blocks = view;
        auto& packet = shared.slots[i];
        packet.handles[5] = h;
        ++packet.atlasGeneration;
        ring[i].tiles = cap;
        return true;
    }

    bool initStages() {
        if (!top.init(dev.Get(), W, H, Color, samples) || !sheet.init(dev.Get(), SheetW, SheetH, Color, samples) ||
            !scratch.init(dev.Get(), SheetW, SheetH, Color) || !linear.init(dev.Get(), W, H, Hdr))
            return false;
        for (UINT j = 0; j < 5; ++j) {
            D3D11_BLEND_DESC x{};
            auto& b = x.RenderTarget[0];
            b.BlendEnable = j != 4;
            b.SrcBlend = (j == 0 || j == 2) ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_ONE;
            b.DestBlend = j < 2 ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_ONE;
            b.BlendOp = D3D11_BLEND_OP_ADD;
            b.SrcBlendAlpha = j < 2 ? D3D11_BLEND_ONE : D3D11_BLEND_ZERO;
            b.DestBlendAlpha = b.DestBlend;
            b.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            b.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(dev->CreateBlendState(&x, &fixed[j]))) return false;
        }
        D3D11_BLEND_DESC bd{};
        auto& b = bd.RenderTarget[0];
        b.BlendEnable = TRUE;
        b.SrcBlend = D3D11_BLEND_ZERO;
        b.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        b.BlendOp = D3D11_BLEND_OP_ADD;
        b.SrcBlendAlpha = D3D11_BLEND_ONE;
        b.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        b.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        b.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
        if (FAILED(dev->CreateBlendState(&bd, &skyBlend))) return false;
        HRESULT shader = dev->CreateComputeShader(sparseBytes.bytes.data(), sparseBytes.bytes.size(), nullptr, &sparse);
        if (SUCCEEDED(shader))
            shader = dev->CreateComputeShader(hdrBytes.bytes.data(), hdrBytes.bytes.size(), nullptr, &compress);
        if (FAILED(shader)) return fatal("galaxy compute shader creation", shader == E_OUTOFMEMORY);
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = 16;
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        d.Usage = D3D11_USAGE_DYNAMIC;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&d, nullptr, &params))) return false;
        d.ByteWidth = 8;
        d.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        d.CPUAccessFlags = 0;
        d.Usage = D3D11_USAGE_DEFAULT;
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.Format = DXGI_FORMAT_R32_UINT;
        u.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        u.Buffer.NumElements = 2;
        if (FAILED(dev->CreateBuffer(&d, nullptr, &counters)) ||
            FAILED(dev->CreateUnorderedAccessView(counters.Get(), &u, &counts)))
            return false;
        d.BindFlags = 0;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        D3D11_QUERY_DESC end{D3D11_QUERY_EVENT, 0};
        for (int i = 0; i < Ring; ++i) {
            auto& slot = ring[i];
            if (FAILED(dev->CreateQuery(&end, &slot.event)) ||
                FAILED(dev->CreateBuffer(&d, nullptr, &slot.metadata)))
                return false;
            for (int j = 0; j < 5; ++j) {
                bool packedHDR = j == 1 || j == 2;
                auto t = desc(W, H, j == 3 ? Transmission : Color,
                              D3D11_BIND_SHADER_RESOURCE |
                                  (packedHDR ? D3D11_BIND_UNORDERED_ACCESS : D3D11_BIND_RENDER_TARGET));
                t.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
                if (FAILED(dev->CreateTexture2D(&t, nullptr, &slot.textures[j])) ||
                    !share(slot.textures[j].Get(), shared.slots[i].handles[j]))
                    return false;
                if (packedHDR &&
                    FAILED(dev->CreateUnorderedAccessView(slot.textures[j].Get(), nullptr, &slot.hdr[j - 1])))
                    return false;
            }
            if (!makeAtlas(i, Initial)) return false;
        }
        return true;
    }
    bool packHdr(int slot, int layer, Tex* source) {
        D3D11_TEXTURE2D_DESC d;
        source->GetDesc(&d);
        if (!dimensions(d, Hdr)) return false;
        copy(ctx.Get(), linear.tex.Get(), source, d);
        return dispatch(ctx.Get(), compress.Get(), linear.srv.Get(), ring[slot].hdr[layer - 1].GetAddressOf(), 1,
                        nullptr, (W + 7) / 8, (H + 7) / 8, 1);
    }
    // Classify the actual immutable blend description, not the shader name.
    // Additive RGB contributes light but never increases coverage.
    static int alphaMode(ID3D11BlendState* blend) {
        if (!blend) return 4;
        D3D11_BLEND_DESC x;
        blend->GetDesc(&x);
        auto& v = x.RenderTarget[0];
        if (x.AlphaToCoverageEnable || (v.RenderTargetWriteMask & 7) != 7) return -1;
        if (!v.BlendEnable) return 4;
        if (v.BlendOp != D3D11_BLEND_OP_ADD) return -1;
        if (v.SrcBlend == D3D11_BLEND_ONE && v.DestBlend == D3D11_BLEND_ZERO) return 4;
        if (v.SrcBlend != D3D11_BLEND_SRC_ALPHA && v.SrcBlend != D3D11_BLEND_ONE) return -1;
        if (v.DestBlend != D3D11_BLEND_INV_SRC_ALPHA && v.DestBlend != D3D11_BLEND_ONE) return -1;
        return int(v.SrcBlend == D3D11_BLEND_ONE) + 2 * int(v.DestBlend == D3D11_BLEND_ONE);
    }

  public:
    explicit Producer(Shared& pool) : shared(pool) {}
    ~Producer() override {
        if (dev) gpu_trace::SetDevice(gpu_trace::Role::Capture, nullptr);
    }
    bool init(IDXGISwapChain* chain) {
        if (!chain) return false;
        auto hr = chain->GetDevice(IID_PPV_ARGS(&dev));
        if (FAILED(hr)) return fatal("galaxy source device", !retry::Permanent(hr));
        gpu_trace::SetDevice(gpu_trace::Role::Capture, dev.Get());
        gpu_trace::Progress(0, 0, 0);
        dev->GetImmediateContext(&ctx);
        if (!ctx) return false;
        ComPtr<Tex> bb;
        hr = chain->GetBuffer(0, IID_PPV_ARGS(&bb));
        if (FAILED(hr)) return fatal("galaxy source buffer", !retry::Permanent(hr));
        D3D11_TEXTURE2D_DESC d;
        bb->GetDesc(&d);
        if (!dimensions(d, Color) || dev->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0 || !d.SampleDesc.Count ||
            d.SampleDesc.Count > 8)
            return fatal("unsupported capture format or feature level", false);
        samples = d.SampleDesc;
        ComPtr<IDXGIDevice> dx;
        ComPtr<IDXGIAdapter> ad;
        DXGI_ADAPTER_DESC info{};
        if (FAILED(dev.As(&dx)) || FAILED(dx->GetAdapter(&ad)) || FAILED(ad->GetDesc(&info)) ||
            FAILED(ad.As(&adapter)))
            return false;
        shared.luid = info.AdapterLuid;
        DXGI_QUERY_VIDEO_MEMORY_INFO q{};
        if (perf::fault::On(perf::fault::kPressure) || FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &q)) ||
            q.Budget <= q.CurrentUsage + 96 * MiB)
            return fatal("galaxy VRAM budget unavailable");
        // Include room for a retired atlas and driver alignment. Refuse very
        // large resolutions instead of allocating until driver eviction.
        const uint64_t cap = uint64_t(W) * H <= 1920ull * 1080 ? 768 * MiB : 1280 * MiB;
        budget = std::min<uint64_t>(q.Budget - q.CurrentUsage - 96 * MiB, cap);
        nextBudgetCheck = GetTickCount64() + 2000;
        if (!fits(Initial, 0)) return fatal("galaxy initial VRAM budget");
        gpu_trace::Budget("pool.before", q.CurrentUsage, q.Budget);
        if (!initStages()) return fatal("galaxy capture resources");
        gpu_trace::Memory("pool.after", dev.Get());
        // Until the first live budget check, allow for the entire pool cap.
        spareBudget = q.Budget - q.CurrentUsage >= cap + 1024 * MiB;
        return true;
    }
    ID3D11Device* DeviceForTrace() const noexcept override { return dev.Get(); }
    bool Matches(void* context) const override { return context == ctx.Get(); }
    bool SpareBudget() const override { return spareBudget; }
    bool WithinBudget() override {
        if (perf::fault::On(perf::fault::kPressure)) return fatal("galaxy local VRAM pressure");
        // Global adapter pressure can change after loading a mod or another
        // application. Only query it periodically, never per draw or in Poll.
        auto tick = GetTickCount64();
        if (tick >= nextBudgetCheck) {
            nextBudgetCheck = tick + 2000;
            DXGI_QUERY_VIDEO_MEMORY_INFO q{};
            if (FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &q)))
                return fatal("galaxy local VRAM pressure");
            gpu_trace::Sample(q.CurrentUsage, q.Budget, tick);
            if (q.Budget <= q.CurrentUsage + 64 * MiB) return fatal("galaxy local VRAM pressure");
            spareBudget = q.Budget - q.CurrentUsage >= 1024 * MiB;
        }
        return true;
    }
    bool Begin(int slot) override {
        Reset();
        if (slot < 0 || slot >= Ring || !WithinBudget()) return false;
        if (ring[slot].tiles < required && !makeAtlas(slot, required)) return false;
        current = slot;
        sheet.clear(ctx.Get());
        top.clear(ctx.Get());
        return true;
    }
    bool World(int slot, Pass pass, const Draw& draw, IDXGISwapChain* chain, WorldIssue& issue) override {
        D3D11_TEXTURE2D_DESC d{};
        auto reject = [&](Miss miss, HRESULT hr = S_OK, int value = 0) {
            issue = {pass, miss, d, hr, value};
            return false;
        };
        auto dimensionsMiss = [&] {
            if (d.Width != UINT(W) || d.Height != UINT(H)) return reject(Miss::Size);
            if (d.ArraySize != 1 || d.MipLevels != 1) return reject(Miss::Layers);
            return reject(Miss::Format);
        };
        if (current != slot || slot < 0 || world || fault) return reject(Miss::Slot);
        if (pass == Pass::Other) return true;
        if (pass == Pass::Restore) {
            if (low) return reject(Miss::MissingRestore);
            if (!scene) return reject(Miss::NoSky);
            if (!chain) return reject(Miss::NoChain);
            if (!transmission.view) return reject(Miss::NoTransmission);
            auto hr = chain->GetBuffer(0, IID_PPV_ARGS(&back));
            if (FAILED(hr)) {
                reject(Miss::Buffer, hr);
                return fatal("galaxy back buffer", !retry::Permanent(hr));
            }
            back->GetDesc(&d);
            if (!dimensions(d, Color)) return dimensionsMiss();
            if (d.SampleDesc.Count != samples.Count || d.SampleDesc.Quality != samples.Quality)
                return reject(Miss::Samples);
            copy(ctx.Get(), ring[slot].textures[0].Get(), back.Get(), d);
            if (!packHdr(slot, 1, scene.Get())) return reject(Miss::Pack);
            transmission.tex->GetDesc(&d);
            copy(ctx.Get(), ring[slot].textures[3].Get(), transmission.tex.Get(), d);
            scene.Reset();
            world = true;
            return true;
        }
        if (pass == Pass::Pin) return true;
        Output dst;
        if (!dst.get(ctx.Get())) return reject(dst.color ? Miss::MultipleTargets : Miss::NoTarget);
        ComPtr<ID3D11Resource> raw;
        dst.color->GetResource(&raw);
        ComPtr<Tex> source;
        auto hr = raw.As(&source);
        if (FAILED(hr)) return reject(Miss::Texture, hr);
        source->GetDesc(&d);
        if (!dimensions(d, Hdr)) {
            if (pass == Pass::Text) return true;
            if (pass != Pass::Dust) return dimensionsMiss();
            // Medium quality: the engine draws dust and centre to a private
            // half-size plane. Neither has touched the sky yet. Keep a witness
            // for the one full-size composite below; never resolve it ourselves.
            if (!scene || (low && low.Get() != source.Get()) || restoredLow)
                return reject(Miss::UnexpectedLow);
            if (d.Width != UINT(W) / 2 || d.Height != UINT(H) / 2) return reject(Miss::LowSize);
            if (d.Format != DXGI_FORMAT_R32G32B32A32_FLOAT) return reject(Miss::LowFormat);
            if (!HalfDust(d, W, H)) return reject(Miss::LowSampling);
            low = source;
            return true;
        }
        if (pass == Pass::Sky) {
            if (scene) return reject(Miss::DuplicateSky);
            if (d.SampleDesc.Count > 8 || !d.SampleDesc.Count) return reject(Miss::Samples);
            if (!transmission.view) {
                skySamples = d.SampleDesc;
                if (!fits(required, preCount())) {
                    reject(Miss::Budget);
                    return fatal("galaxy transmission VRAM budget");
                }
                if (!transmission.init(dev.Get(), W, H, Transmission, skySamples)) {
                    reject(Miss::Transmission);
                    return fatal("galaxy transmission target");
                }
            }
            if (skySamples.Count != d.SampleDesc.Count || skySamples.Quality != d.SampleDesc.Quality)
                return reject(Miss::Samples);
            scene = source;
            if (!packHdr(slot, 2, source.Get())) return reject(Miss::Pack);
            transmission.clear(ctx.Get(), 1.f);
            return true;
        }
        if (!scene) return reject(Miss::NoSky);
        if (source.Get() != scene.Get()) return reject(Miss::DifferentTarget);
        const bool restore = pass == Pass::LowRestore;
        if (restore) {
            if (!low || restoredLow) return reject(Miss::UnexpectedLow);
            if (draw.kind != DrawKind::Plain || draw.start || draw.count != 3)
                return reject(Miss::LowGeometry, S_OK, int(draw.count));
            ComPtr<Srv> view;
            ctx->PSGetShaderResources(0, 1, &view);
            ComPtr<ID3D11Resource> sampled;
            if (!view) return reject(Miss::LowSource);
            view->GetResource(&sampled);
            D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
            view->GetDesc(&sv);
            const bool same = sampled.Get() == static_cast<ID3D11Resource*>(low.Get());
            if (!LowSource(sv, same)) return reject(same ? Miss::LowView : Miss::LowSource);
        } else if (low) return reject(Miss::MissingRestore);
        dst.readBlend(ctx.Get());
        // GalaxyRestore uses premultiplied RGB. The old sky is multiplied
        // by INV_SRC_ALPHA exactly once, just as in the straight-alpha case.
        const int mode = alphaMode(dst.blend.Get());
        if (mode != (restore ? 1 : 0)) return reject(Miss::Blend, S_OK, mode);
        if (dst.depth) {
            ComPtr<ID3D11DepthStencilState> state;
            UINT stencil = 0;
            ctx->OMGetDepthStencilState(&state, &stencil);
            if (!state) return reject(Miss::DefaultDepth);
            D3D11_DEPTH_STENCIL_DESC dd{};
            state->GetDesc(&dd);
            if (dd.DepthEnable && dd.DepthWriteMask != D3D11_DEPTH_WRITE_MASK_ZERO)
                return reject(Miss::WritesDepth);
            if (dd.StencilEnable) return reject(Miss::Stencil);
        }
        dst.draw(ctx.Get(), transmission.view.Get(), dst.depth.Get(), skyBlend.Get(), draw);
        if (restore) {
            low.Reset();
            restoredLow = true;
        }
        return true;
    }
    bool OnBackBuffer() override {
        bound = {};
        if (!world || fault || !bound.get(ctx.Get())) {
            fault = true;
            return false;
        }
        if (bound.color.Get() == backView.Get()) return true;
        ComPtr<ID3D11Resource> target;
        bound.color->GetResource(&target);
        if (!target) {
            fault = true;
            return false;
        }
        if (target.Get() != static_cast<ID3D11Resource*>(back.Get())) {
            bound = {};
            return false;
        }
        backView = bound.color;
        return true;
    }
    bool Prefix(int slot) override {
        if (current != slot || slot < 0 || !world || fault) return false;
        auto& dst = ring[slot].textures[6];
        D3D11_TEXTURE2D_DESC d;
        ring[slot].textures[4]->GetDesc(&d);
        if (!dst) {
            if (!fits(required, preCount() + 1) || FAILED(dev->CreateTexture2D(&d, nullptr, &dst)) ||
                !share(dst.Get(), shared.slots[slot].handles[6]))
                return fatal("galaxy HUD prefix or VRAM budget");
        }
        top.tex->GetDesc(&d);
        copy(ctx.Get(), dst.Get(), top.tex.Get(), d);
        top.clear(ctx.Get());
        return true;
    }

    bool Flush(int slot, UINT first, UINT n) override {
        if (slot < 0 || current != slot || !world || fault || !n || n > PageSlots || first != packed ||
            first % PageSlots || first > Capacity - n)
            return false;
        D3D11_MAPPED_SUBRESOURCE m{};
        auto rc = ctx->Map(params.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
        if (FAILED(rc)) return fatal("galaxy sparse parameter map");
        UINT args[4]{first, ring[slot].tiles, wideMask, 0};
        wideMask = 0;
        std::memcpy(m.pData, args, sizeof args);
        ctx->Unmap(params.Get(), 0);
        D3D11_TEXTURE2D_DESC d;
        sheet.tex->GetDesc(&d);
        copy(ctx.Get(), scratch.tex.Get(), sheet.tex.Get(), d);
        if (!first) {
            UINT zero[4]{};
            ctx->ClearUnorderedAccessViewUint(counts.Get(), zero);
        }
        Uav* outputs[2]{counts.Get(), ring[slot].blocks.Get()};
        if (!dispatch(ctx.Get(), sparse.Get(), scratch.srv.Get(), outputs, 2, params.Get(), CX / 16, CY / 16, n))
            return false;
        packed += n;
        if (n == PageSlots && packed < Capacity) sheet.clear(ctx.Get());
        return true;
    }

    bool Ui(const Draw& draw, int index, int u, int v, bool wide) override {
        if (!world || !bound.color || fault || index < -1 || index >= int(Capacity)) return false;
        const bool icon = index >= 0;
        if (icon && (UINT(index) < packed || UINT(index) >= packed + PageSlots || u < -900000 || u > 900000 ||
                     v < -900000 || v > 900000))
            return false;
        bound.readBlend(ctx.Get());
        auto blend = bound.blend.Get();
        if (blend && blend != cacheBlend.Get()) {
            mode = alphaMode(blend);
            cacheBlend = bound.blend;
        }
        int bl = blend ? mode : 4;
        if (bl < 0) return false;
        ComPtr<ID3D11RasterizerState> rs;
        ctx->RSGetState(&rs);
        if (!rs) return false;
        if (rs.Get() != cacheRaster.Get()) {
            rs->GetDesc(&rasterDesc);
            cacheRaster = rs;
            scissorRaster.Reset();
        }
        D3D11_VIEWPORT vp{};
        D3D11_RECT cut{};
        UINT n = 1;
        ctx->RSGetViewports(&n, &vp);
        if (n != 1 || (icon && (vp.Width != W || vp.Height != H || vp.TopLeftX != 0 || vp.TopLeftY != 0)))
            return false;
        n = 1;
        ctx->RSGetScissorRects(&n, &cut);
        if (n != 1) return false;
        if (!icon) {
            bound.draw(ctx.Get(), top.view.Get(), nullptr, fixed[bl].Get(), draw);
            return true;
        }

        bool extra = !rasterDesc.ScissorEnable;
        if (extra && !scissorRaster) {
            auto d = rasterDesc;
            d.ScissorEnable = TRUE;
            if (FAILED(dev->CreateRasterizerState(&d, &scissorRaster))) return fatal("galaxy scissor state");
        }
        LONG bx = (index % int(Columns)) * CX, by = ((index % int(PageSlots)) / int(Columns)) * CY;
        if (wide) {
            if ((index + 1) % Columns == 0) return false;
            wideMask |= 1u << (index % PageSlots);
        }
        LONG dx = bx + OX - u, dy = by + OY - v;
        auto vp2 = vp;
        vp2.TopLeftX += float(dx);
        vp2.TopLeftY += float(dy);
        D3D11_RECT src = extra ? D3D11_RECT{0, 0, W, H} : cut;
        D3D11_RECT clip{std::max(bx, src.left + dx), std::max(by, src.top + dy),
                        std::min<LONG>(bx + CX + (wide ? 128 : 0), src.right + dx),
                        std::min<LONG>(by + CY, src.bottom + dy)};
        if (clip.left >= clip.right || clip.top >= clip.bottom) return true;
        if (vp2.TopLeftX < D3D11_VIEWPORT_BOUNDS_MIN || vp2.TopLeftY < D3D11_VIEWPORT_BOUNDS_MIN ||
            vp2.TopLeftX + vp2.Width > D3D11_VIEWPORT_BOUNDS_MAX ||
            vp2.TopLeftY + vp2.Height > D3D11_VIEWPORT_BOUNDS_MAX)
            return false;
        // The duplicate writes only to the private layer. Restore all changed
        // state before the next game call, including a disabled scissor test.
        if (extra) ctx->RSSetState(scissorRaster.Get());
        ctx->RSSetViewports(1, &vp2);
        ctx->RSSetScissorRects(1, &clip);
        bound.draw(ctx.Get(), sheet.view.Get(), nullptr, fixed[bl].Get(), draw);
        ctx->RSSetScissorRects(1, &cut);
        ctx->RSSetViewports(1, &vp);
        if (extra) ctx->RSSetState(rs.Get());
        return true;
    }

    bool Seal(int slot, UINT groups) override {
        if (slot < 0 || slot != current || !world || fault || groups > Capacity || groups < packed) return false;
        if (groups > packed && !Flush(slot, packed, groups - packed)) return false;
        auto& r = ring[slot];
        D3D11_TEXTURE2D_DESC d;
        top.tex->GetDesc(&d);
        copy(ctx.Get(), r.textures[4].Get(), top.tex.Get(), d);
        if (!groups) {
            UINT zero[4]{};
            ctx->ClearUnorderedAccessViewUint(counts.Get(), zero);
        }
        ctx->CopyResource(r.metadata.Get(), counters.Get());
        ctx->End(r.event.Get());
        // D3D11 shared resources require a flush by the updating device.
        // The existing EVENT still guards publication; Flush is not a wait.
        ctx->Flush();
        tag[slot] = ++submitted;
        gpu_trace::Progress(0, submitted, completeThrough);
        return true;
    }
    void Reset() override {
        current = -1;
        packed = 0;
        wideMask = 0;
        fault = false;
        world = false;
        bound = {};
        backView.Reset();
        back.Reset();
        scene.Reset();
        low.Reset();
        restoredLow = false;
    }
    int Poll(int slot, int& extend) override {
        if (slot < 0 || slot >= Ring) return 2048;
        auto& r = ring[slot];
        BOOL complete = FALSE;
        HRESULT hr = ctx->GetData(r.event.Get(), &complete, sizeof complete, D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (hr == S_FALSE) return -1;
        if (FAILED(hr) || !complete) {
            fatal("GPU publication event", !retry::Permanent(hr));
            return 2048;
        }
        completeThrough = std::max(completeThrough, tag[slot]);
        gpu_trace::Progress(0, submitted, completeThrough);
        D3D11_MAPPED_SUBRESOURCE m{};
        hr = ctx->Map(r.metadata.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return -1;
        if (FAILED(hr)) {
            fatal("GPU metadata read", !retry::Permanent(hr));
            return 2048;
        }
        UINT values[2];
        std::memcpy(values, m.pData, sizeof values);
        ctx->Unmap(r.metadata.Get(), 0);
        if (values[0] > MaxTiles) return 2048;
        if (values[0] > r.tiles) {
            required = std::min(MaxTiles, std::max(required, values[0] + values[0] / 2));
            return 262144;
        }
        if (values[1] & 1u) extend = int(values[1] >> 1) - 1;
        return values[1] ? 65536 : 0;
    }
};
} // namespace

HRESULT PrepareCompute() noexcept {
    if (!sparseBytes.prepare(SparseSource, sizeof(SparseSource) - 1, "pack", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3))
        return sparseBytes.result;
    hdrBytes.prepare(HdrSource, sizeof(HdrSource) - 1, "pack", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3);
    return hdrBytes.result;
}

std::unique_ptr<Gpu> Gpu::Create(Shared& s, IDXGISwapChain* chain) {
    auto instance = std::make_unique<Producer>(s);
    if (!instance->init(chain)) return {};
    return instance;
}
} // namespace perf::galaxy
