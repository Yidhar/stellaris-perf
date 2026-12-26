// perf_exhaust_math.hpp without the game: the time a flame has burnt stays exact after days of battle, no living particle is
// left out, and the particle shader rewritten from a text of the engine's shape draws, on the software renderer, what the
// same text draws from a vertex buffer filled with the places worked out here. Then texts that must be refused.
#include "perf_exhaust_math.hpp"

#include <d3d11.h>
#include <d3dcompiler.h>

#include <cstdio>
#include <vector>

using namespace perf::exhaust;
static int g_wrong = 0;
static void Check(bool ok, const char* what) {
    if (!ok) ++g_wrong, printf("WRONG: %s\n", what);
}

static const std::string kText = R"(
struct VS_INPUT_PARTICLE { float2 vUV0 : TEXCOORD0; float4 vPosSize : TEXCOORD1; float3 vRotation : TEXCOORD2; uint4 vTile : TEXCOORD3; float vColorBlend : TEXCOORD4; float4 vColor : COLOR; };
struct VS_OUTPUT_PARTICLE { float4 vPosition : SV_POSITION; float2 vUV0 : TEXCOORD0; float4 vColor : COLOR; };
cbuffer Projection : register(b1) { float4x4 ProjectionMatrix; };
cbuffer Instancing : register(b2) { float2 HalfPixelWH; float2 RowsCols; float2 Scale; };
cbuffer WorldMatrices : register(b3) { float4x4 WorldMatrices[50]; };
float domain( float x ) { return x; }
VS_OUTPUT_PARTICLE main( const VS_INPUT_PARTICLE v )
{
	VS_OUTPUT_PARTICLE Out;
	float2 offset = ( v.vUV0 - 0.5f ) * v.vPosSize.w * Scale.x;
	float2 r;
	sincos( v.vRotation.z * ( 3.14159265359f / 180.0f ), r.x, r.y );
	offset = float2( offset.x * r.y - offset.y * r.x, offset.x * r.x + offset.y * r.y );
	float3 p = mul( WorldMatrices[int( v.vTile.z )], float4( v.vPosSize.xyz * Scale.y, 1.0 ) ).xyz;
	Out.vPosition = mul( ProjectionMatrix, float4( p.x + offset.x, p.y + offset.y, p.z, 1.0 ) );
	Out.vUV0 = v.vUV0;
	Out.vColor = v.vColor * domain( 1 );
	return Out;
}
)";
static const char* kPixel = "struct P { float4 p : SV_POSITION; float2 uv : TEXCOORD0; float4 c : COLOR; }; float4 main( P v ) : SV_TARGET { return float4( v.c.rgb * ( 0.5 + 0.5 * v.uv.x ), 1 ); }";

// what the shader does, in the same types
static uint32_t Hash(uint32_t x) { x = x * 747796405u + 2891336453u; x = ((x >> ((x >> 28) + 4)) ^ x) * 277803737u; return (x >> 22) ^ x; }
static float Unit(uint32_t x) { return (Hash(x) >> 8) * (1.f / 16777216.f); }
static uint32_t Newest(const Record& r, uint32_t fixed, uint32_t own, float& part) {
    const uint32_t f = r.whole * fixed;
    const float more = (f & 65535) * (1.f / 65536) + r.part * Rate(fixed) - Unit(own);
    part = more - std::floor(more);
    return (uint32_t)((int)(f >> 16) + (int)std::floor(more));
}

struct Vertex { float uv[2], place[4], turn[3]; uint32_t tile[4]; float blend, colour[4]; };

static void Time() {
    Matrix one{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {5, 6, 7, 1}}};
    const Record r = Pack(one, 3.25, 9);
    Check(r.a[3] == 5 && r.b[3] == 6 && r.c[3] == 7 && r.a[0] == 1 && r.whole == 3 && r.part == .25f && r.seed == 9, "a craft's data");
    Matrix turned{{{0, 2, 0, 0}, {-2, 0, 0, 0}, {0, 0, 2, 0}, {0, 0, 0, 1}}};
    const Record t = Pack(turned, 0, 1);
    Check(t.a[1] == 2 && t.b[0] == -2 && t.c[2] == 2, "the axes of a turned craft");
    Check(Pack(one, -1, 1).whole == 0 && Pack(one, -1, 1).part == 0, "a flame of the future");
    Check(Pack(one, 7.99999999999, 1).part < 1, "a second rounded up");
    int wrong = 0, back = 0;
    for (const float rate : {.7f, 33.4f, 150.f, 899.9f}) {
        const uint32_t fixed = Fixed(rate);
        for (const double start : {0., 100., 86400., 864000., 4e6}) {   // up to 46 days of battle
            uint32_t last = 0;
            for (int i = 0; i < 4000; ++i) {
                const double age = start + i / 60.;
                float part;
                const uint32_t own = Hash(77), n = Newest(Pack(one, age, 77), fixed, own, part);
                const double exact = age * (fixed / 65536.) - Unit(own), got = (double)n + part;
                const double off = std::remainder(got - exact, 65536.);
                wrong += std::fabs(off) > 2e-3;
                back += i && ((n - last) & 65535) > 1000;
                last = n;
            }
        }
    }
    Check(!wrong, "the particles let go, after days"), Check(!back, "a flame that runs backwards");
    int missed = 0;
    for (const float rate : {.7f, 12.f, 33.4f, 899.9f})
        for (const float life : {.05f, .16f, 1.f, 3.7f})
            for (const float part : {0.f, .3f, .999f}) {
                const uint32_t n = Slots(rate, life, false);
                missed += (n + part) / rate < life;                       // the first that is not looked at has ended
                missed += (Slots(rate, life, true) + part - 1.f) / rate < life;
            }
    Check(!missed, "a living particle left out");
}

int main() {
    Time();
    std::string text;
    Check(Particles(kText.c_str()) && Transform(kText, text), "the text is understood");
    std::string none;
    Check(!Transform("float4 main( float4 a, float4 b ) { vPosSize vRotation WorldMatrices Scale vPosition vUV0 vColor }", none), "two arguments");
    std::string other = kText;
    other.replace(other.find("vRotation"), 9, "vTwist");
    for (size_t p; (p = other.find("vRotation")) != std::string::npos;) other.replace(p, 9, "vTwist");
    Check(!Transform(other, none), "a missing input"), Check(!Transform(kText + kText, none), "two mains"), Check(!Transform("", none), "nothing");
    Check(!Particles("float4 main() {}"), "another shader");

    ID3D11Device* d = nullptr;
    ID3D11DeviceContext* c = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, &c))) return printf("no software renderer\n"), 1;
    const auto compile = [&](const std::string& s, const char* target) {
        ID3DBlob *b = nullptr, *e = nullptr;
        if (FAILED(D3DCompile(s.data(), s.size(), nullptr, nullptr, nullptr, "main", target, 0, 0, &b, &e))) printf("%s\n", e ? (char*)e->GetBufferPointer() : "?"), Check(false, "a shader does not compile"), exit(1);
        return b;
    };
    ID3DBlob *a = compile(kText, "vs_5_0"), *b = compile(text, "vs_5_0"), *p = compile(kPixel, "ps_5_0");
    ID3D11VertexShader *plain = nullptr, *ours = nullptr;
    ID3D11PixelShader* pixel = nullptr;
    d->CreateVertexShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, &plain), d->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ours), d->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &pixel);
    const D3D11_INPUT_ELEMENT_DESC in[] = {{"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0}, {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8}, {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24},
                                           {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_UINT, 0, 36}, {"TEXCOORD", 4, DXGI_FORMAT_R32_FLOAT, 0, 52}, {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 56}};
    ID3D11InputLayout* layout = nullptr;
    Check(SUCCEEDED(d->CreateInputLayout(in, 6, a->GetBufferPointer(), a->GetBufferSize(), &layout)), "the layout");
    const auto buffer = [&](const void* data, size_t bytes, UINT bind, UINT stride = 0) {
        D3D11_BUFFER_DESC w{(UINT)bytes, D3D11_USAGE_DEFAULT, bind, 0, stride ? (UINT)D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : 0u, stride};
        D3D11_SUBRESOURCE_DATA i{data};
        ID3D11Buffer* o = nullptr;
        Check(SUCCEEDED(d->CreateBuffer(&w, &i, &o)), "a buffer");
        return o;
    };

    // the film of one kind: 512 particles, moving and shrinking
    std::vector<float> film((size_t)kPool * kSamples * kTexels * 4);
    for (int i = 0; i < kPool; ++i)
        for (int s = 0; s < kSamples; ++s) {
            float* o = &film[((size_t)i * kSamples + s) * kTexels * 4];
            const float u = s / 16.f;
            o[0] = (i % 7 - 3) * .1f, o[1] = u * 2, o[2] = (i % 5) * .1f, o[3] = 1.2f - u, o[6] = i * 11.f + 90 * u, o[7] = .6f + (i % 9) * .05f;
            o[8] = 1 - u, o[9] = (i % 16) / 16.f, o[10] = u, o[11] = 1;
        }
    // six crafts with two flames each
    std::vector<Record> crafts;
    Matrix world[6];
    const double ages[6] = {.21, 3.6, 63.98, 64.01, 5000.37, 864000.8};
    for (int i = 0; i < 6; ++i) {
        const float t = i * .9f, k = 1 + i * .15f;
        world[i] = {{{k * cosf(t), k * sinf(t), 0, 0}, {-k * sinf(t), k * cosf(t), 0, 0}, {0, 0, k, 0}, {(i % 3 - 1) * 6.f, (i / 3) * 7.f - 4.f, 0, 1}}};
        crafts.push_back(Pack(world[i], ages[i], 1000 + i * 77));
    }
    Constants k{};
    Matrix at[2] = {{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {1.5f, 0, 0, 1}}}, {{{0, 1, 0, 0}, {-1, 0, 0, 0}, {0, 0, 1, 0}, {-1.5f, .5f, 0, 1}}}};
    k.flames = 2;
    for (int f = 0; f < 2; ++f) for (int x = 0; x < 3; ++x) k.a[f][x] = at[f].m[0][x], k.b[f][x] = at[f].m[1][x], k.c[f][x] = at[f].m[2][x];
    for (int f = 0; f < 2; ++f) k.a[f][3] = at[f].m[3][0], k.b[f][3] = at[f].m[3][1], k.c[f][3] = at[f].m[3][2];
    k.fixed = Fixed(23.7f), k.rate = Rate(k.fixed), k.jitter = 1, k.scale = .8f, k.slots = Slots(k.rate, 1.f, true);

    // the same, worked out here
    std::vector<Vertex> v;
    int alive = 0;
    struct Matrices { float m[50][4][4]; };
    std::vector<Matrices> matrices(1);
    struct Batch { UINT first, count; Matrices m; float scale; };
    std::vector<Batch> batches;
    for (int i = 0; i < 6; ++i)
        for (uint32_t f = 0; f < 2; ++f) {
            Batch q{(UINT)v.size(), 0, {}, 0};
            float m[4][4], len[3];
            for (int r = 0; r < 4; ++r) for (int x = 0; x < 3; ++x) {
                m[r][x] = r == 3 ? world[i].m[3][x] : 0;
                for (int j = 0; j < 3; ++j) m[r][x] += at[f].m[r][j] * world[i].m[j][x];
            }
            for (int r = 0; r < 3; ++r) len[r] = sqrtf(m[r][0] * m[r][0] + m[r][1] * m[r][1] + m[r][2] * m[r][2]);
            for (int r = 0; r < 4; ++r) for (int x = 0; x < 4; ++x) q.m.m[0][r][x] = x == 3 ? r == 3 : r == 3 ? m[3][x] : m[r][x] / len[r];   // columns, as the buffer holds them
            q.scale = std::max(len[0], std::max(len[1], len[2])) * k.scale;
            const Record& c0 = crafts[i];
            const uint32_t own = Hash(c0.seed + f * 7919u);
            float part;
            const uint32_t newest = Newest(c0, k.fixed, own, part);
            for (uint32_t slot = 0; slot < k.slots; ++slot) {
                if (c0.whole < 64 && slot > c0.whole * k.rate + c0.part * k.rate - Unit(own)) continue;
                const uint32_t chance = Hash(own ^ (((newest - slot) & 65535) * 2654435761u));
                const float age = (slot + part - Unit(chance + 1)) / k.rate;
                const float* g = &film[(size_t)((chance >> 7) % 512) * 51 * 4];
                const float u = age / g[7];
                if (age < 0 || u >= 1) continue;
                ++alive;
                const int s0 = std::min((int)(u * 16), 15);
                const float w = u * 16 - s0;
                float e[12];
                for (int x = 0; x < 12; ++x) e[x] = g[s0 * 12 + x] + (g[s0 * 12 + 12 + x] - g[s0 * 12 + x]) * w;
                for (int corner : {0, 1, 2, 0, 2, 3}) v.push_back({{(float)(corner >> 1), corner == 1 || corner == 2 ? 1.f : 0.f}, {e[0], e[1], e[2], e[3]}, {e[4], e[5], e[6]}, {}, 0, {e[8], e[9], e[10], e[11]}});
            }
            q.count = (UINT)v.size() - q.first;
            batches.push_back(q);
        }
    Check(alive > 100, "enough particles");

    constexpr UINT kW = 512, kH = 512;
    ID3D11Texture2D *target = nullptr, *copy = nullptr;
    D3D11_TEXTURE2D_DESC td{kW, kH, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    d->CreateTexture2D(&td, nullptr, &target);
    td.Usage = D3D11_USAGE_STAGING, td.BindFlags = 0, td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d->CreateTexture2D(&td, nullptr, &copy);
    ID3D11RenderTargetView* rt = nullptr;
    d->CreateRenderTargetView(target, nullptr, &rt);
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 15};
    ID3D11BlendState* add = nullptr;
    d->CreateBlendState(&bd, &add);
    D3D11_RASTERIZER_DESC rd{D3D11_FILL_SOLID, D3D11_CULL_NONE};
    ID3D11RasterizerState* both = nullptr;
    d->CreateRasterizerState(&rd, &both);
    const float projection[16] = {.08f, 0, 0, 0, 0, .08f, 0, 0, 0, 0, .001f, 0, 0, 0, .5f, 1};
    ID3D11Buffer *pb = buffer(projection, 64, D3D11_BIND_CONSTANT_BUFFER), *kb = buffer(&k, sizeof k, D3D11_BIND_CONSTANT_BUFFER);
    const D3D11_VIEWPORT port{0, 0, (float)kW, (float)kH, 0, 1};
    const auto begin = [&] {
        const float black[4] = {};
        c->ClearRenderTargetView(rt, black), c->OMSetRenderTargets(1, &rt, nullptr), c->OMSetBlendState(add, nullptr, ~0u), c->RSSetState(both), c->RSSetViewports(1, &port);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST), c->PSSetShader(pixel, nullptr, 0), c->VSSetConstantBuffers(1, 1, &pb);
    };
    const auto picture = [&] {
        std::vector<uint16_t> o((size_t)kW * kH * 4);
        c->CopyResource(copy, target);
        D3D11_MAPPED_SUBRESOURCE m{};
        c->Map(copy, 0, D3D11_MAP_READ, 0, &m);
        for (UINT y = 0; y < kH; ++y) memcpy(&o[(size_t)y * kW * 4], (char*)m.pData + (size_t)y * m.RowPitch, kW * 8);
        c->Unmap(copy, 0);
        return o;
    };
    begin();
    ID3D11Buffer* vb = buffer(v.data(), v.size() * sizeof(Vertex), D3D11_BIND_VERTEX_BUFFER);
    const UINT stride = sizeof(Vertex), zero = 0;
    c->IASetInputLayout(layout), c->IASetVertexBuffers(0, 1, &vb, &stride, &zero), c->VSSetShader(plain, nullptr, 0);
    for (const Batch& q : batches) {
        const float scale[8] = {0, 0, 1, 1, q.scale, q.scale};
        ID3D11Buffer *s = buffer(scale, 32, D3D11_BIND_CONSTANT_BUFFER), *m = buffer(&q.m, sizeof q.m, D3D11_BIND_CONSTANT_BUFFER);
        c->VSSetConstantBuffers(2, 1, &s), c->VSSetConstantBuffers(3, 1, &m);
        if (q.count) c->Draw(q.count, q.first);
        s->Release(), m->Release();
    }
    const auto x = picture();
    begin();
    std::vector<uint16_t> index;
    const UINT quads = k.flames * k.slots;
    for (UINT i = 0; i < quads; ++i) for (int j = 0; j < 6; ++j) index.push_back((uint16_t)(i * 4 + "\0\1\2\0\2\3"[j]));
    ID3D11Buffer *ib = buffer(index.data(), index.size() * 2, D3D11_BIND_INDEX_BUFFER), *cb = buffer(crafts.data(), crafts.size() * sizeof(Record), D3D11_BIND_SHADER_RESOURCE, sizeof(Record)),
                 *fb = buffer(film.data(), film.size() * 4, D3D11_BIND_SHADER_RESOURCE);
    ID3D11ShaderResourceView* views[2] = {};
    d->CreateShaderResourceView(cb, nullptr, &views[0]);
    D3D11_SHADER_RESOURCE_VIEW_DESC w{};
    w.Format = DXGI_FORMAT_R32G32B32A32_FLOAT, w.ViewDimension = D3D11_SRV_DIMENSION_BUFFER, w.Buffer.NumElements = (UINT)(film.size() / 4);
    d->CreateShaderResourceView(fb, &w, &views[1]);
    c->IASetInputLayout(nullptr), c->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0), c->VSSetShader(ours, nullptr, 0), c->VSSetConstantBuffers(5, 1, &kb), c->VSSetShaderResources(60, 2, views);
    c->DrawIndexedInstanced(quads * 6, 6, 0, 0, 0);
    const auto y = picture();
    size_t painted = 0, different = 0;
    for (size_t i = 0; i < x.size(); i += 4) {
        painted += x[i] || x[i + 1] || x[i + 2];
        bool off = false;
        for (int j = 0; j < 3; ++j) off |= std::abs((int)x[i + j] - (int)y[i + j]) > 24;   // steps of a 16 bit float
        different += off;
    }
    printf("%d particles, %zu pixels painted, %zu differ\n", alive, painted, different);
    Check(painted > 2000, "something is painted"), Check(different * 100 < painted, "the pictures differ");   // edges fall one pixel aside now and then
    printf(g_wrong ? "exhaust_test: %d wrong\n" : "exhaust_test: ok\n", g_wrong);
    return g_wrong != 0;
}
