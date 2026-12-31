// Independent 1x1 WARP probe. The marker PS returns the fetched column, the
// VS position, the PS eye value, and a non-camera sentinel from the same CB.
#include "scene/recorder.hpp"
#include "scene/player.hpp"
#include <d3d11sdklayers.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
using namespace perf::scene;
using Microsoft::WRL::ComPtr;
namespace perf::scene { double Now() { return 0; } }
#define OK(x) do { if (FAILED(x)) { std::printf("D3D failure line %d: %s\n", __LINE__, #x); std::exit(2); } } while (0)
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
constexpr const char common[] = R"(
cbuffer dx11_cb0 : register(b0) {
    float4x4 ViewProjectionMatrix;
    float3 eye;
    float4 pad[3];
    float4 sentinel;
    float4 tail[8];
}
struct IO { float4 p : SV_Position; float x : TEXCOORD0; };
static const float3 pointW = float3(.009, .011, 1.0);
)";
const std::string vs = std::string(common) + R"(
IO main(uint id : SV_VertexID) {
    IO o;
    o.p = float4(id==2 ? 3 : -1, id==1 ? 3 : -1, 0, 1);
    o.x = mul(ViewProjectionMatrix, float4(pointW,1)).x;
    return o;
}
)";
const std::string ps = std::string(common) + R"(
Texture2D<float4> LightIndexMap : register(t5);
Texture2D<float4> LightDataMap : register(t6);
SamplerState clampPoint : register(s5);
#define tex2Dproj(T,P) T.SampleLevel(clampPoint,(P).xy/(P).w,0)
struct Props { float3 _WorldSpacePos; };
void CalculatePointLights(Props aProperties, Texture2D<float4> LightData_, Texture2D<float4> LightIndexMap_, out float ix) {
    float4 vScreenSpace = mul( ViewProjectionMatrix, float4(aProperties._WorldSpacePos,1.0f) );
    float4 vScreenCoord;
    vScreenCoord.x = ( vScreenSpace.x * 0.5 + vScreenSpace.w * 0.5 );
    vScreenCoord.y = ( vScreenSpace.w * 0.5 + vScreenSpace.y * 0.5 );
    vScreenCoord.zw = vScreenSpace.ww;
    float4 LightIndices = tex2Dproj(LightIndexMap_, vScreenCoord);
    ix = LightIndices.r * 255 + LightData_.Load(int3(0,0,0)).x;
}
float4 main(IO input) : SV_Target {
    Props p; p._WorldSpacePos = pointW;
    float ix;
    CalculatePointLights(p,LightDataMap,LightIndexMap,ix);
    return float4(ix, input.x, eye.x, sentinel.x);
}
)";
static ComPtr<ID3DBlob> code(const std::string& text, bool pixel) {
    ComPtr<ID3DBlob> bytes, error;
    if (FAILED(D3DCompile(text.data(), text.size(), nullptr, nullptr, nullptr, "main",
            pixel ? "ps_5_0" : "vs_5_0", 0, 0, &bytes, &error))) {
        std::printf("%s", error ? (const char*)error->GetBufferPointer() : "compile failed");
        std::exit(2);
    }
    return bytes;
}
static Camera Eye(float x) {
    Camera c{};
    c.good = true; c.system = 13;
    for (int i = 0; i < 4; ++i) c.view[5*i] = c.inv_view[5*i] = c.proj[5*i] = 1;
    c.position[0] = c.inv_view[12] = x;
    c.view[12] = -x;
    c.proj[11] = 1; c.proj[15] = 0; c.proj[14] = -0.1f;
    Multiply(c.view, c.proj, c.vp);
    return c;
}
int main(int argc, char** argv) {
    if (argc > 1) {
        std::ifstream f(argv[1], std::ios::binary);
        CHECK(f);
        const std::string local{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
        CHECK(tiled::Recognised(local));
        std::printf("Boff PS tag predicate=1, local only\n");
    }
    CHECK(tiled::Recognised(ps));
    CHECK(!tiled::Recognised(vs));
    CHECK(!tiled::Recognised(ps + "\nfloat4 Other() { return ViewProjectionMatrix[0]; }"));
    CHECK(!tiled::Recognised(ps + "\nfloat4 Other() { return vScreenSpace; }"));
    CHECK(!tiled::Recognised(std::string(ps).replace(ps.find("register(b0)"),12,"register(b3)")));
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> first;
    ComPtr<ID3D11DeviceContext1> c;
    ComPtr<ID3D11InfoQueue> info;
    OK(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
        D3D11_CREATE_DEVICE_DEBUG | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS,
        nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, &first));
    OK(first.As(&c)); OK(d.As(&info));
    info->ClearStoredMessages();
    ComPtr<ID3D11VertexShader> v;
    ComPtr<ID3D11PixelShader> p;
    auto vcode = code(vs, false), pcode = code(ps, true);
    OK(d->CreateVertexShader(vcode->GetBufferPointer(), vcode->GetBufferSize(), nullptr, &v));
    OK(d->CreatePixelShader(pcode->GetBufferPointer(), pcode->GetBufferSize(), nullptr, &p));
    D3D11_TEXTURE2D_DESC tex{1,1,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
    ComPtr<ID3D11Texture2D> dst, read, data, grid;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> g, l;
    OK(d->CreateTexture2D(&tex, nullptr, &dst));
    OK(d->CreateRenderTargetView(dst.Get(), nullptr, &target));
    tex.Usage = D3D11_USAGE_STAGING; tex.CPUAccessFlags = D3D11_CPU_ACCESS_READ; tex.BindFlags = 0;
    OK(d->CreateTexture2D(&tex, nullptr, &read));
    tex.Width = 128; tex.Usage = D3D11_USAGE_DEFAULT; tex.CPUAccessFlags = 0; tex.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    OK(d->CreateTexture2D(&tex, nullptr, &data));
    OK(d->CreateShaderResourceView(data.Get(), nullptr, &l));
    tex.Width = tex.Height = 64; tex.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    OK(d->CreateTexture2D(&tex, nullptr, &grid));
    OK(d->CreateShaderResourceView(grid.Get(), nullptr, &g));
    ComPtr<ID3D11Buffer> b;
    D3D11_BUFFER_DESC cb{272,D3D11_USAGE_DYNAMIC,D3D11_BIND_CONSTANT_BUFFER,D3D11_CPU_ACCESS_WRITE,0,0};
    OK(d->CreateBuffer(&cb, nullptr, &b));
    ComPtr<ID3D11SamplerState> smp;
    D3D11_SAMPLER_DESC sd{};
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    OK(d->CreateSamplerState(&sd, &smp));

    uint32_t lookup[4096]; float light[512]{};
    for (int i = 0; i < 4096; ++i) lookup[i] = 0xff00ffffu | ((i & 63u) << 16);
    Tape t;
    t.serial = 1; t.camera = Eye(.25f);
    Recorder r(c.Get(), nullptr); r.owner = GetCurrentThreadId(); r.tape = &t;
    r.ClearState();
    r.UpdateSubresource(grid.Get(), 0, nullptr, lookup, 256, 16384);
    r.UpdateSubresource(data.Get(), 0, nullptr, light, 2048, 2048);
    r.OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
    const D3D11_VIEWPORT vp{0,0,1,1,0,1};
    r.RSSetViewports(1, &vp);
    r.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    r.VSSetShader(v.Get(), nullptr, 0);
    r.PSSetShader(p.Get(), nullptr, 0);
    ID3D11ShaderResourceView* pair[]{g.Get(),l.Get()};
    r.PSSetShaderResources(5, 2, pair);
    r.PSSetSamplers(5, 1, smp.GetAddressOf());
    D3D11_MAPPED_SUBRESOURCE m{};
    OK(r.Map(b.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
    auto* constants = (float*)m.pData;
    memset(constants,0,cb.ByteWidth);
    memcpy(constants,t.camera.vp,64);
    memcpy(constants+16,t.camera.position,12);
    constants[32] = 19;
    r.Unmap(b.Get(),0);
    r.VSSetConstantBuffers(0,1,b.GetAddressOf());
    r.PSSetConstantBuffers(0,1,b.GetAddressOf());
    r.Draw(3,0);
    r.Draw(3,0);
    r.tape = nullptr;
    Shown s;
    s.path.Next(Eye(0),1); s.path.Next(t.camera,1);
    for (Cmd& cmd : t.cmds) if (cmd.op == kWrite) s.path.Mark(cmd);
    CHECK(tiled::Plan(t) == 0); // untagged shaders, same slots
    size_t at = 0;
    const auto probe = [&](float alpha, bool twin, bool fresh) {
        s.path.At(alpha); s.counts = {};
        Play(t,0,t.cmds.size(),fresh ? kFirst : kAgain,c.Get(),d.Get(),&s,at);
        ComPtr<ID3D11Buffer> restored;
        c->PSGetConstantBuffers(0,1,&restored);
        CHECK(restored.Get() == b.Get());
        c->CopyResource(read.Get(),dst.Get());
        OK(c->Map(read.Get(),0,D3D11_MAP_READ,0,&m));
        float out[4]; memcpy(out,m.pData,16);
        c->Unmap(read.Get(),0);
        std::printf("twin=%d a=%.2f column=%2.0f vx=%+.4f eye=%+.4f tail=%.1f DISCARD=%llu restored=1\n",
                    twin,alpha,out[0],out[1],out[2],out[3],s.counts.discards);
        CHECK(std::abs(out[0]-(twin ? 24 : 32 - int(8*alpha))) < .01f);
        CHECK(std::abs(out[1]-(.009f-.25f*alpha)) < .0001f && out[2] == .25f*alpha && out[3] == 19);
        CHECK(s.counts.discards == (twin && alpha < 1 ? 2 : 1));
    };
    probe(1,false,true);
    for (float a : {0.f,.25f,.5f,.75f,1.f}) probe(a,false,false);
    tiled::Tag(p.Get(),ps);
    t.direct = 1;
    CHECK(tiled::Plan(t)==0);
    t.direct = 0;
    t.cmds[1].stage |= kRewritten;
    CHECK(tiled::Plan(t)==0);
    t.cmds[1].stage = 0;
    CHECK(tiled::Plan(t)==2);
    for (float a : {0.f,.25f,.5f,.75f,1.f}) probe(a,true,false);
    int messages = 0;
    for (UINT64 i = 0; i < info->GetNumStoredMessages(); ++i) {
        SIZE_T z = 0;
        OK(info->GetMessage(i,nullptr,&z)); std::vector<unsigned char> bytes(z);
        auto* msg = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        OK(info->GetMessage(i,msg,&z));
        if (msg->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
            ++messages;
            std::printf("debug id=%d: %s\n", int(msg->ID), msg->pDescription);
        }
    }
    std::printf("debug=1 warningsOrWorse=%d\n", messages);
    return messages ? 1 : 0;
}
