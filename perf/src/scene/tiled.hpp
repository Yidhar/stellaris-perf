#pragma once
// The engine tiled lights in source-camera
// space. Let only an identified lighting PS use that projection for its lookup.
// No changes to shaders, the engine's Common buffer, the VS or either texture.
#include "fleet.hpp"
#include "recorder.hpp"
#include <wrl/client.h>
#include <string_view>

namespace perf::scene::tiled {
inline constexpr GUID marker{0x8a70ad61,0x547b,0x432a,{0x93,0x99,0x4c,0x41,0x2c,0xbf,0x14,0xf3}};
inline constexpr uint16_t kTile = 0x8000;   // Draw commands only

// Positive allow-list, deliberately not a general HLSL parser. Never infer
// tiled lighting from field names, a view-projection match or a slot alone.
inline bool Recognised(std::string_view text) {
    if (text.find("CalculatePointLights") == text.npos || text.find("LightIndexMap") == text.npos) return false;
    std::string s;
    s.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text.substr(i,2) == "//") {
            i = text.find('\n', i + 2);
            if (i == text.npos) break;
        } else if (text.substr(i,2) == "/*") {
            const size_t end = text.find("*/", i + 2);
            if (end == text.npos) return false;
            i = end + 2;
        } else {
            const char c = text[i++];
            if (c != ' ' && c != '\r' && c != '\t' && c != '\n') s += c;
        }
    }
    const auto has = [&](std::string_view token) { return s.find(token) != s.npos; };
    const auto count = [&](std::string_view token) {
        size_t n = 0;
        for (size_t pos = 0; (pos = s.find(token, pos)) != s.npos; pos += token.size()) ++n;
        return n;
    };
    if (has("#include") || has("##") || has("#defineViewProjectionMatrix") ||
        !has("cbufferdx11_cb0:register(b0){float4x4ViewProjectionMatrix;") ||
        count("ViewProjectionMatrix") != 2 || count("CalculatePointLights(") < 2 ||
        !has(",LightDataMap,LightIndexMap,") || !has("voidCalculatePointLights(")) return false;
    // Require the complete projection to be consumed once, by the point sampler.
    return has("float4vScreenSpace=mul(ViewProjectionMatrix,float4(aProperties._WorldSpacePos,1.0f));"
               "float4vScreenCoord;"
               "vScreenCoord.x=(vScreenSpace.x*0.5+vScreenSpace.w*0.5);"
               "vScreenCoord.y=(vScreenSpace.w*0.5+vScreenSpace.y*0.5);"
               "vScreenCoord.zw=vScreenSpace.ww;"
               "float4LightIndices=tex2Dproj(LightIndexMap_,vScreenCoord);") &&
           count("vScreenCoord") == 5 && count("vScreenSpace") == 6;
}

// Called only on shader creation (including the instanced PS). A tag on
// the object itself cannot survive a final Release and pointer reuse.
inline void Tag(ID3D11PixelShader* ps, std::string_view source) noexcept {
    if (!ps) return;
    try {
        if (Recognised(source)) {
            constexpr UINT yes = 1;
            ps->SetPrivateData(marker, sizeof yes, &yes);
        }
    } catch (const std::bad_alloc&) {} // no tag => native
}
inline bool Tagged(ID3D11PixelShader* ps) {
    UINT value = 0, size = sizeof value;
    return ps && SUCCEEDED(ps->GetPrivateData(marker, &size, &value)) && size == sizeof value && value == 1;
}
inline ID3D11Resource* Texture(const Cmd& c, bool grid) {
    // Two adjacent full, single-write updates: exactly the game's two tables.
    if (c.op != kUpdate || c.stage || c.a || c.d != (grid ? 16384u : 2048u) ||
        c.b != (grid ? 256u : 2048u)) return nullptr;
    auto* p = static_cast<ID3D11Resource*>(c.p);
    D3D11_RESOURCE_DIMENSION kind{};
    p->GetType(&kind);
    if (kind != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return nullptr;
    D3D11_TEXTURE2D_DESC desc{};
    static_cast<ID3D11Texture2D*>(p)->GetDesc(&desc);
    if (desc.Width != (grid ? 64u : 128u) || desc.Height != (grid ? 64u : 1u) ||
        desc.MipLevels != 1 || desc.ArraySize != 1 || desc.SampleDesc.Count != 1 ||
        desc.BindFlags != D3D11_BIND_SHADER_RESOURCE || desc.Usage != D3D11_USAGE_DEFAULT) return nullptr;
    if (grid ? (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM)
             : desc.Format != DXGI_FORMAT_R32G32B32A32_FLOAT) return nullptr;
    return p; // tape owns it
}
inline bool Same(ID3D11ShaderResourceView* srv, ID3D11Resource* texture) {
    if (!srv || !texture) return false;
    Microsoft::WRL::ComPtr<ID3D11Resource> p;
    srv->GetResource(&p);
    return p.Get() == texture;
}
inline void* At(const Cmd& c, UINT slot) {
    return c.op != kConstants1 && c.b == 1 ? c.p : static_cast<void**>(c.p)[slot - c.a];
}
inline bool Draw(const Cmd& c) {
    return (c.op >= kDraw && c.op <= kDrawIndexedInstanced) || c.op == kCraftHulls;
}
inline constexpr UINT limit = 1024;
// Worker, once at Install *after* camera marking. A submitted tape is immutable
// in size. c.q is unused for these draws; points only into this same tape.
inline UINT Plan(Tape& t) {
    if (!t.camera.good || t.direct) return 0;
    ID3D11Resource *grid = nullptr, *data = nullptr;
    size_t uploaded = 0;
    for (size_t i = 1; i < t.cmds.size(); ++i) {
        auto* g = Texture(t.cmds[i-1], true);
        auto* d = g ? Texture(t.cmds[i], false) : nullptr;
        if (!d) continue;
        if (grid) return 0;
        grid = g, data = d, uploaded = i;
    }
    if (!grid) return 0;
    void *vs0 = nullptr, *ps0 = nullptr;
    bool lit = false, indexBound = false, dataBound = false;
    Cmd* common = nullptr;
    UINT marked = 0;
    for (size_t i = 0; i < t.cmds.size(); ++i) {
        auto& c = t.cmds[i];
        if (c.op == kClearState) vs0 = ps0 = nullptr, lit = indexBound = dataBound = false;
        else if (c.op == kWrite) {
            if (common && common->p == c.p) common = nullptr;
            if ((c.stage & kCameraIn) && (c.e & 7u) == 1 && c.a == c.d && c.d >= 144 && c.d <= limit &&
                !memcmp(c.q, t.camera.vp, 64)) common = &c;
        } else if ((c.op == kConstants || c.op == kConstants1) && !c.a && c.b) {
            void* b = c.op == kConstants ? At(c, 0) : nullptr; // do not disturb range bindings
            if (c.stage == VS) vs0 = b;
            if (c.stage == PS) ps0 = b;
        } else if (c.op == kShader && c.stage == PS) lit = Tagged(static_cast<ID3D11PixelShader*>(c.p));
        else if (c.op == kResources && c.stage == PS) {
            if (c.a <= 5 && 5 < c.a + c.b) indexBound = Same(static_cast<ID3D11ShaderResourceView*>(At(c, 5)), grid);
            if (c.a <= 6 && 6 < c.a + c.b) dataBound = Same(static_cast<ID3D11ShaderResourceView*>(At(c, 6)), data);
        } else if (i > uploaded && common && lit && vs0 == common->p && ps0 == common->p &&
                   indexBound && dataBound && Draw(c) && !c.stage && !c.q) {
            c.stage = kTile, c.q = common;
            ++marked;
        }
    }
    return marked;
}

class Twin {
    // Common is not a single ByteWidth: e.g. 272 and 368 alternate
    // within one frame. Keep only the sizes actually seen, up to 33 KiB.
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffers_[limit/16]{};
    const Cmd* written_ = nullptr;
public:
    void Begin() { written_ = nullptr; } // every Play, not just every source frame
    ID3D11Buffer* Bind(const Cmd& draw, const CameraPath& path, ID3D11Device* d, ID3D11DeviceContext1* r, Issued issued) {
        if (path.exact || draw.stage != kTile || !Draw(draw) || !draw.q) return nullptr;
        const auto& c = *static_cast<const Cmd*>(draw.q);
        if (!c.d || c.d > limit || c.d % 16) return nullptr;
        auto& buffer_ = buffers_[c.d / 16 - 1];
        if (written_ != &c) {
            written_ = nullptr;
            if (!buffer_) {
                const D3D11_BUFFER_DESC desc{c.d, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
                if (!issued.Ok(d->CreateBuffer(&desc, nullptr, buffer_.ReleaseAndGetAddressOf()))) return nullptr;
            }
            alignas(16) unsigned char scratch[limit];
            path.Fill(c, scratch);
            memcpy(scratch, c.q, 64); // only the projection; keep interpolated eye, light colours, time, etc.
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (!issued.Discard(r, buffer_.Get(), c.d, mapped)) return nullptr;
            memcpy(mapped.pData, scratch, c.d);
            r->Unmap(buffer_.Get(), 0);
            written_ = &c;
        }
        r->PSSetConstantBuffers(0, 1, buffer_.GetAddressOf());
        return static_cast<ID3D11Buffer*>(c.p);  // restore exactly this binding after draw
    }
};
} // namespace perf::scene::tiled
