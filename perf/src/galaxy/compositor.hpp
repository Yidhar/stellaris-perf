#pragma once
// Only for the consumer device. Inputs are immutable frame metadata and its own SRVs.
// Does not inspect the game or open, release, present or wait on shared resources.
#include "shared.hpp"
#include "perf_retry.hpp"
#include "shaders.hpp"
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cstdio>

namespace perf::galaxy {
struct Composer {
    std::string error;
    bool transient{};

  private:
    static constexpr unsigned capacity = 2 * (AW / CX) * (AH / CY);
    struct Constants {
        float ha[12], hb[12], t, reserved, latest, gain;
        int width, height;
        float pad[2];
    };
    static_assert(sizeof(Instance) == 48 && offsetof(Instance, ax) == 8 && offsetof(Instance, u) == 32);
    static_assert(sizeof(Constants) == 128 && Ntex == 7);
    static_assert(CX == 320 && CY == 144 && AW == 5120 && AH == 9216);
    ComPtr<ID3D11VertexShader> fullVS, tileVS;
    ComPtr<ID3D11PixelShader> worldPS, iconPS, hudPS, underPS;
    ComPtr<ID3D11InputLayout> input;
    ComPtr<ID3D11Buffer> constants, items;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> noDepth;
    ComPtr<ID3D11BlendState> over;
    bool ready = false;
    static inline ShaderBytes full, tile, world, icon, hud, under;
    static inline bool prepared = false;

    // Shared layers use premultiplied RGBA for the HUD and icon layers. The
    // world alpha is scratch storage. Rebuild only the difference in sky
    // radiance using the independent transmission mask; never move HUD pixels.
    static constexpr char src[] = R"SHD(
cbuffer Frame : register(b0) {
    float4 HA[3]; float4 HB[3];
    float Weight; float Reserved; float Latest; float Gain; int2 Size; float2 Padding;
};
Texture2D<float4> ALdr:register(t0), AHdr:register(t1), ASky:register(t2), AOpacity:register(t3);
Texture2D<float4> AAtlas:register(t5);
Texture2D<float4> BLdr:register(t7), BHdr:register(t8), BSky:register(t9), BOpacity:register(t10);
Texture2D<float4> Hud:register(t11), BAtlas:register(t12);
Texture2D<float4> Under:register(t13);
static const int2 Tile=int2(320,144);
float4 FullVS(uint id:SV_VertexID) : SV_Position {
    float2 v=float2((id<<1)&2,id&2);
    return float4(v*float2(2,-2)+float2(-1,1),0,1);
}
struct Reprojection {float2 coord; float edge;};
Reprojection projectTo(float3 q, float2 pixel) {
    // All texture coordinates in centre-index units, not normalised UV.
    bool valid=q.z>1.e-8;
    float2 p=valid ? q.xy/max(q.z,1.e-8)*(float2(Size)*float2(.5,-.5))+float2(Size)*.5-.5 : pixel;
    Reprojection r;
    r.coord=clamp(p,float2(0,0),float2(Size-1));
    float2 e=abs(p-r.coord);
    r.edge=valid?max(e.x,e.y):1.e8;
    return r;
}
float3 skyAdjust(float3 ldr,float3 hdr,float3 sky,float opacity,float3 targetSky) {
    // Alpha of the auxiliary plane is coverage. Native scene.a is scratch, never opacity.
    // Work at the exact source texel before resampling, otherwise high-frequency sky
    // aliases into the moving plane. Only the sky correction is modelled in LDR.
    float T=1-opacity;
    float3 dark=max(0.0,hdr-sky*T);
    float3 oldDelta=sqrt(max(hdr,0.0))-sqrt(dark);
    float3 newDelta=sqrt(max(0.0,dark+targetSky*T))-sqrt(dark);
    return ldr+Gain*(newDelta-oldDelta);
}
float3 readHDR(float4 c) {
    uint4 b=uint4(round(c*255.0));
    uint v=b.x|(b.y<<8)|(b.z<<16)|(b.w<<24);
    return f16tof32(uint3((v&2047u)<<4,((v>>11)&2047u)<<4,(v>>22)<<5));
}
float3 fetchA(int2 i,float3 sky) {
    int3 p=int3(i,0);
    return skyAdjust(ALdr.Load(p).rgb,readHDR(AHdr.Load(p)),readHDR(ASky.Load(p)),(1-AOpacity.Load(p).r),sky);
}
float3 fetchB(int2 i,float3 sky) {
    int3 p=int3(i,0);
    return skyAdjust(BLdr.Load(p).rgb,readHDR(BHdr.Load(p)),readHDR(BSky.Load(p)),(1-BOpacity.Load(p).r),sky);
}
float3 fromA(float2 q,int2 pixel) {
    int2 p=int2(q),n=min(p+1,Size-1);
    float2 f=frac(q);
    float3 sky=readHDR(ASky.Load(int3(pixel,0)));
    return lerp(lerp(fetchA(p,sky),fetchA(int2(n.x,p.y),sky),f.x),
                lerp(fetchA(int2(p.x,n.y),sky),fetchA(n,sky),f.x),f.y);
}
float3 fromB(float2 q,int2 pixel) {
    int2 p=int2(q),n=min(p+1,Size-1);
    float2 f=frac(q);
    float3 sky=readHDR(BSky.Load(int3(pixel,0)));
    return lerp(lerp(fetchB(p,sky),fetchB(int2(n.x,p.y),sky),f.x),
                lerp(fetchB(int2(p.x,n.y),sky),fetchB(n,sky),f.x),f.y);
}
float4 WorldPS(float4 pos:SV_Position):SV_Target {
    int2 p=int2(pos.xy);
    [branch] if(Latest>.5||Weight>=1.) return float4(BLdr.Load(int3(p,0)).rgb,1);
    [branch] if(Weight<=0.) return float4(ALdr.Load(int3(p,0)).rgb,1);
    float2 ndc=pos.xy*(float2(2.,-2.)/float2(Size))+float2(-1,1);
    Reprojection a=projectTo(ndc.x*HA[0].xyz+ndc.y*HA[1].xyz+HA[2].xyz,p);
    Reprojection b=projectTo(ndc.x*HB[0].xyz+ndc.y*HB[1].xyz+HB[2].xyz,p);
    // Reject a protruding endpoint before clamping. If neither covers the pixel, choose
    // the nearer valid border texel, never an out-of-bounds Load or an opaque black fill.
    [branch] if(b.edge>.001 && a.edge<b.edge) return float4(fromA(a.coord,p),1);
    [branch] if(a.edge>.001||b.edge>.001) return float4(fromB(b.coord,p),1);
    return float4(lerp(fromA(a.coord,p),fromB(b.coord,p),Weight),1);
}
struct TileIn {float4 dst:TEXCOORD0;float4 src:TEXCOORD1;float4 origin:TEXCOORD2;};
struct PixelIn {
    float4 pos:SV_Position;
    nointerpolation float4 dst:TEXCOORD0;
    nointerpolation float4 src:TEXCOORD1;
    nointerpolation float4 origin:TEXCOORD2;
};
PixelIn TileVS(TileIn a,uint id:SV_VertexID) {
    PixelIn r;
    r.dst=floor(a.dst+.5);r.src=a.src;r.origin=floor(a.origin+.5);
    float2 q=r.dst.xy+float2(id&1,(id>>1)&1)*Tile;
    r.pos=float4(q*(float2(2.,-2.)/float2(Size))+float2(-1,1),0,1);
    return r;
}
bool inside(int2 p,int2 limit){return all(p>=0)&&all(p<limit);}
float4 IconPS(PixelIn a):SV_Target {
    int2 local=int2(a.pos.xy)-int2(a.dst.xy);
    if(!inside(local,Tile))discard;
    bool b=a.src.z>.5;
    int2 slot=int2(a.dst.zw);
    if(!inside(local+int2(a.origin.xy),Size)){
        // Missing geometric coverage only. Never fill a deliberately transparent
        // pixel with older contents of the same root, even near clip boundaries.
        if(a.src.w<.5||!inside(local+int2(a.origin.zw),Size))discard;
        b=!b;slot=int2(a.src.xy);
    }
    // Decode one 16x16 sparse block. 0 maps to transparent, not page 0.
    int group=slot.x/320+16*(slot.y/144);
    int key=group*180+(local.y>>4)*20+(local.x>>4);
    int3 entry=int3(key&4095,key>>12,0);
    float4 enc=b?BAtlas.Load(entry):AAtlas.Load(entry);
    int3 bytes=int3(round(enc.rgb*255));
    int page=bytes.x+256*bytes.y+65536*bytes.z;
    if(page==0)discard;
    --page;
    int3 p=int3(int2((page&255)*16,48+(page>>8)*16)+(local&15),0);
    float4 c=b?BAtlas.Load(p):AAtlas.Load(p);
    // Non-zero RGB and zero alpha is a valid additive fragment.
    if(!any(c))discard;
    return c;
}
float4 UnderPS(float4 pos:SV_Position):SV_Target { return Under.Load(int3(int2(pos.xy),0)); }
float4 HudPS(float4 pos:SV_Position):SV_Target {
    return Hud.Load(int3(int2(pos.xy),0));
}
)SHD";

    bool fail(const char* op, HRESULT result = E_FAIL, bool resource = false) {
        transient = resource && !retry::Permanent(result);
        char s[140];
        std::snprintf(s, sizeof s, "compose.%s 0x%08x", op, unsigned(result));
        error = s;
        return false;
    }
    bool upload(ID3D11DeviceContext* c, ID3D11Buffer* b, const void* data, size_t n) {
        D3D11_MAPPED_SUBRESOURCE m{};
        auto h = c->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
        if (FAILED(h)) return fail("map", h, true);
        std::memcpy(m.pData, data, n);
        c->Unmap(b, 0);
        return true;
    }
    static bool aligned(float a, int d, int n) {
        return a >= 0 && a <= float(n - d) && float((int(a) / d) * d) == a;
    }
    static bool coords(float a, float b) {
        return std::isfinite(a) && std::isfinite(b) && std::abs(a) < 1.e6f && std::abs(b) < 1.e6f;
    }

  public:
    // The INI worker is the only writer. Once published, these caches are
    // immutable even if the setting is toggled while a display is draining.
    static HRESULT prepare() noexcept {
        if (prepared) return S_OK;
        constexpr UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
        const auto compile = [](ShaderBytes& code, const char* entry, const char* profile) {
            return code.prepare(src, sizeof(src) - 1, entry, profile, flags);
        };
        if (!compile(full, "FullVS", "vs_5_0")) return full.result;
        if (!compile(tile, "TileVS", "vs_5_0")) return tile.result;
        if (!compile(world, "WorldPS", "ps_5_0")) return world.result;
        if (!compile(icon, "IconPS", "ps_5_0")) return icon.result;
        if (!compile(hud, "HudPS", "ps_5_0")) return hud.result;
        if (!compile(under, "UnderPS", "ps_5_0")) return under.result;
        prepared = true;
        return S_OK;
    }
    bool init(ID3D11Device* d) {
        ready = false;
        error.clear();
        if (!d || d->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) return fail("feature");
        // No compilation on this path: prepare() has sealed all six results.
        if (!prepared) return fail("shader preparation", E_PENDING);
        constexpr UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
        auto vs = [&](ShaderBytes& code, const char* entry, ComPtr<ID3D11VertexShader>& obj) {
            if (!code.prepare(src, sizeof(src) - 1, entry, "vs_5_0", flags)) return fail(entry, code.result);
            auto h = d->CreateVertexShader(code.bytes.data(), code.bytes.size(), nullptr,
                                           obj.ReleaseAndGetAddressOf());
            return SUCCEEDED(h) || fail(entry, h, h == E_OUTOFMEMORY);
        };
        auto ps = [&](ShaderBytes& code, const char* entry, ComPtr<ID3D11PixelShader>& obj) {
            if (!code.prepare(src, sizeof(src) - 1, entry, "ps_5_0", flags)) return fail(entry, code.result);
            auto h = d->CreatePixelShader(code.bytes.data(), code.bytes.size(), nullptr,
                                          obj.ReleaseAndGetAddressOf());
            return SUCCEEDED(h) || fail(entry, h, h == E_OUTOFMEMORY);
        };
        if (!vs(full, "FullVS", fullVS) || !vs(tile, "TileVS", tileVS)) return false;
        const D3D11_INPUT_ELEMENT_DESC layout[] = {
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
        auto hr = d->CreateInputLayout(layout, 3, tile.bytes.data(), tile.bytes.size(),
                                  input.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return fail("layout", hr, hr == E_OUTOFMEMORY);
        if (!ps(world, "WorldPS", worldPS) || !ps(icon, "IconPS", iconPS) ||
            !ps(hud, "HudPS", hudPS) || !ps(under, "UnderPS", underPS))
            return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth = sizeof(Constants);
        b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        b.Usage = D3D11_USAGE_DYNAMIC;
        b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = d->CreateBuffer(&b, nullptr, constants.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return fail("constants", hr, true);
        b.ByteWidth = capacity * sizeof(Instance);
        b.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        hr = d->CreateBuffer(&b, nullptr, items.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return fail("items", hr, true);
        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_NONE;
        rs.DepthClipEnable = TRUE;
        hr = d->CreateRasterizerState(&rs, raster.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return fail("raster", hr, true);
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable = FALSE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
        hr = d->CreateDepthStencilState(&ds, noDepth.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return fail("depth", hr, true);
        D3D11_BLEND_DESC bd{};
        auto& rt = bd.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_ONE;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = d->CreateBlendState(&bd, over.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return fail("blend", hr, true);
        return ready = true;
    }
    bool draw(ID3D11DeviceContext* c, ID3D11RenderTargetView* target, const Layers& a, const Layers& b,
              const Plan& plan) {
        error.clear();
        if (!ready || !c || !target || plan.items.size() > capacity) return fail("arguments");
        if (!std::isfinite(plan.t)) return fail("time");
        if (!plan.useLatest)
            for (unsigned j = 0; j < 12; j++)
                if (!std::isfinite(plan.ha[j]) || !std::isfinite(plan.hb[j])) return fail("homography");
        for (const auto& i : plan.items) {
            if (!coords(i.x, i.y) || !coords(i.u, i.v) || !(i.source == 0 || i.source == 1) ||
                !aligned(i.ax, CX, AW) || !aligned(i.ay, CY, AH) ||
                (i.hasOther > .5f && (!aligned(i.bx, CX, AW) || !aligned(i.by, CY, AH) || !coords(i.u2, i.v2))))
                return fail("invalid slot");
        }
        ID3D11ShaderResourceView* views[2 * Ntex]{};
        for (int i = 0; i < Ntex; i++) {
            views[i] = a[i] ? a[i] : b[i];
            views[Ntex + i] = b[i];
            if (!b[i] || (!plan.useLatest && !a[i])) return fail("missing layer");
        }
        Constants cb{};
        std::memcpy(cb.ha, plan.ha, sizeof cb.ha);
        std::memcpy(cb.hb, plan.hb, sizeof cb.hb);
        cb.t = plan.t < 0 ? 0 : plan.t > 1 ? 1 : plan.t;
        cb.latest = plan.useLatest ? 1.f : 0.f;
        cb.gain = 520.f / 255.f;
        cb.width = W;
        cb.height = H;
        if (!upload(c, constants.Get(), &cb, sizeof cb)) return false;
        if (!plan.items.empty() &&
            !upload(c, items.Get(), plan.items.data(), plan.items.size() * sizeof(Instance)))
            return false;
        D3D11_VIEWPORT vp{0, 0, float(W), float(H), 0, 1};
        c->RSSetViewports(1, &vp);
        c->RSSetState(raster.Get());
        c->OMSetRenderTargets(1, &target, nullptr);
        c->OMSetDepthStencilState(noDepth.Get(), 0);
        c->HSSetShader(nullptr, nullptr, 0);
        c->DSSetShader(nullptr, nullptr, 0);
        c->GSSetShader(nullptr, nullptr, 0);
        c->PSSetShaderResources(0, 2 * Ntex, views);
        c->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
        c->VSSetConstantBuffers(0, 1, constants.GetAddressOf());
        c->OMSetBlendState(nullptr, nullptr, ~0u);
        c->IASetInputLayout(nullptr);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(fullVS.Get(), nullptr, 0);
        c->PSSetShader(worldPS.Get(), nullptr, 0);
        c->Draw(3, 0);
        c->OMSetBlendState(over.Get(), nullptr, ~0u);
        if (b[6] != b[0]) {
            c->PSSetShader(underPS.Get(), nullptr, 0);
            c->Draw(3, 0);
        }
        if (!plan.items.empty()) {
            UINT stride = sizeof(Instance), offset = 0;
            c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            c->IASetInputLayout(input.Get());
            c->IASetVertexBuffers(0, 1, items.GetAddressOf(), &stride, &offset);
            c->VSSetShader(tileVS.Get(), nullptr, 0);
            c->PSSetShader(iconPS.Get(), nullptr, 0);
            c->DrawInstanced(4, UINT(plan.items.size()), 0, 0);
            c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            c->IASetInputLayout(nullptr);
            c->VSSetShader(fullVS.Get(), nullptr, 0);
        }
        c->PSSetShader(hudPS.Get(), nullptr, 0);
        c->Draw(3, 0);
        // Drop all context references to the shared slots and swap chain before returning.
        ID3D11ShaderResourceView* empty[2 * Ntex]{};
        c->PSSetShaderResources(0, 2 * Ntex, empty);
        c->OMSetRenderTargets(0, nullptr, nullptr);
        return true;
    }
};
} // namespace perf::galaxy
