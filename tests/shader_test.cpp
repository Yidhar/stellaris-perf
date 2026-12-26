// perf_instanced_shader.hpp and perf_shader_cache.hpp without the game. A shader pair of the shape the engine generates is
// drawn on the software renderer twice, one call per object with the constants bound by offset, and instanced with the
// rewritten text; both pictures have to be equal byte for byte. Then texts that must be refused, and the disk cache with
// missing, damaged, shortened and foreign files and a folder that cannot be written.
#include "perf_instanced_shader.hpp"
#include "perf_shader_cache.hpp"

#include <d3d11_1.h>

#include <io.h>

#include <cmath>
#include <cstdio>
#include <vector>

static int g_wrong = 0;
static void Check(bool ok, const char* what) {
    if (!ok) ++g_wrong, printf("WRONG: %s\n", what);
}

static const char* kConstants = R"(
cbuffer dx11_cb1 : register(b1)
{
	float4x4 WorldMatrix; // main( of a comment
	float4 vValues;
	float3 vTint; float vShare;
	float2 vShift;
	float4 vList[ 3 ];
	/* float vGone; } */
	int4 vFlags;
}
)";
static const std::string kVs = std::string(R"(
struct VS_INPUT { float3 vPosition : POSITION; };
struct VS_OUTPUT { float4 vPosition : SV_POSITION; float2 vUv : TEXCOORD0; };
cbuffer dx11_cb0 : register(b0) { float4 vView; }
)") + kConstants + R"(
float4 domain_shift(float2 v) { return float4(v * vShift, 0, 0); }
VS_OUTPUT main( VS_INPUT v )
{
	VS_OUTPUT Out;
	Out.vPosition = mul( WorldMatrix, float4( v.vPosition, 1.0f ) ) + domain_shift( v.vPosition.xy );
	Out.vPosition.xy *= vView.xy;
	Out.vUv = v.vPosition.xy;
	return Out;
}
)";
static const std::string kPs = std::string(R"(
struct VS_OUTPUT { float4 vPosition : SV_POSITION; float2 vUv : TEXCOORD0; };
)") + kConstants + R"(
#define TINT vTint
float4 main ( VS_OUTPUT In ) : SV_TARGET
{
	float4 c = float4( TINT * vShare, vValues.w ) + vList[ (int)( In.vUv.x * 2.99f ) ] * In.vUv.y;
	clip( c.a - 0.2f );
	if ( vFlags.y > 3 ) c.rgb = c.bgr;
	return c;
}
)";
struct Object {   // as the constants above lie in the buffer
    float world[16], values[4], tint[3], share, shift[2], pad[2], list[12];
    int flags[4];
    float rest[12];
};

static std::vector<unsigned char> Draw(ID3D11Device* d, ID3D11DeviceContext* c, ID3D11DeviceContext1* c1, bool joined, int n) {
    std::vector<unsigned char> data((size_t)n * 256), picture;
    for (int i = 0; i < n; ++i) {
        Object o{};
        const float x = -0.95f + 1.8f * (float)(i % 20) / 20, y = -0.95f + 1.8f * (float)(i / 20 % 20) / 20, s = 0.05f + 0.13f * (float)((i * 7) % 11) / 11;
        const float m[16] = {s, 0.02f, 0, 0, -0.01f, s, 0, 0, 0, 0, 1, 0, x, y, 0.5f, 1};
        memcpy(o.world, m, 64);
        o.values[3] = 0.1f + 0.1f * (float)(i % 9), o.share = 0.3f + 0.01f * (float)(i % 50), o.shift[0] = 0.01f, o.shift[1] = 0.02f * (float)(i % 3);
        for (int k = 0; k < 3; ++k) o.tint[k] = (float)((i * (k + 3)) % 17) / 17;
        for (int k = 0; k < 12; ++k) o.list[k] = (float)((i + k * 5) % 13) / 26;
        o.flags[1] = i % 8;
        memcpy(data.data() + (size_t)i * 256, &o, sizeof o < 256 ? sizeof o : 256);
    }
    auto buffer = [&](const void* p, UINT bytes, UINT bind) {
        D3D11_BUFFER_DESC b{bytes, D3D11_USAGE_DEFAULT, bind, 0, 0, 0};
        D3D11_SUBRESOURCE_DATA s{p, 0, 0};
        ID3D11Buffer* r = nullptr;
        d->CreateBuffer(&b, &s, &r);
        return r;
    };
    const float corners[] = {0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 1, 0}, view[] = {1, -1, 0, 0};
    const unsigned short order[] = {0, 1, 2, 2, 1, 3};
    ID3D11Buffer *vb = buffer(corners, sizeof corners, D3D11_BIND_VERTEX_BUFFER), *ib = buffer(order, sizeof order, D3D11_BIND_INDEX_BUFFER),
                 *b0 = buffer(view, sizeof view, D3D11_BIND_CONSTANT_BUFFER), *b1 = buffer(data.data(), (UINT)data.size(), D3D11_BIND_CONSTANT_BUFFER);
    std::string why;
    ID3DBlob *v = nullptr, *p = nullptr, *e = nullptr;
    if (joined) v = perf::shaders::build(kVs, false, 0, why), p = v ? perf::shaders::build(kPs, true, 0, why) : nullptr;
    else D3DCompile(kVs.data(), kVs.size(), nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &v, &e), D3DCompile(kPs.data(), kPs.size(), nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &p, &e);
    if (!v || !p || !vb || !ib || !b0 || !b1) return printf("no shaders or buffers: %s\n", e ? (char*)e->GetBufferPointer() : why.c_str()), picture;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* il = nullptr;
    d->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs), d->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps);
    const D3D11_INPUT_ELEMENT_DESC in{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    d->CreateInputLayout(&in, 1, v->GetBufferPointer(), v->GetBufferSize(), &il);
    D3D11_TEXTURE2D_DESC t{512, 512, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ID3D11Texture2D *target = nullptr, *read = nullptr;
    ID3D11RenderTargetView* rt = nullptr;
    d->CreateTexture2D(&t, nullptr, &target), d->CreateRenderTargetView(target, nullptr, &rt);
    t.Usage = D3D11_USAGE_STAGING, t.BindFlags = 0, t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d->CreateTexture2D(&t, nullptr, &read);
    const float black[4] = {};
    const D3D11_VIEWPORT port{0, 0, 512, 512, 0, 1};
    const UINT stride = 12, zero = 0;
    D3D11_RASTERIZER_DESC rd{D3D11_FILL_SOLID, D3D11_CULL_NONE};
    ID3D11RasterizerState* rs = nullptr;
    d->CreateRasterizerState(&rd, &rs);
    c->ClearRenderTargetView(rt, black), c->OMSetRenderTargets(1, &rt, nullptr), c->RSSetViewports(1, &port), c->RSSetState(rs);
    c->IASetVertexBuffers(0, 1, &vb, &stride, &zero), c->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0), c->IASetInputLayout(il);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST), c->VSSetShader(vs, nullptr, 0), c->PSSetShader(ps, nullptr, 0), c->VSSetConstantBuffers(0, 1, &b0);
    for (int i = 0; i < n;) {
        const int k = joined ? (n - i < 256 ? n - i : 256) : 1;
        const UINT first = (UINT)i * 16, size = (UINT)k * 16;
        c1->VSSetConstantBuffers1(1, 1, &b1, &first, &size), c1->PSSetConstantBuffers1(1, 1, &b1, &first, &size);
        if (joined) c->DrawIndexedInstanced(6, (UINT)k, 0, 0, 0);
        else c->DrawIndexed(6, 0, 0);
        i += k;
    }
    c->CopyResource(read, target);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(c->Map(read, 0, D3D11_MAP_READ, 0, &m))) {
        for (int y = 0; y < 512; ++y) picture.insert(picture.end(), (unsigned char*)m.pData + (size_t)y * m.RowPitch, (unsigned char*)m.pData + (size_t)y * m.RowPitch + 512 * 8);
        c->Unmap(read, 0);
    }
    return picture;   // the process ends soon: nothing is released
}

static void Refusals() {
    std::string out, why;
    std::vector<perf::shaders::Field> f;
    const auto refused = [&](std::string s, bool pixel, const char* what) { f.clear(), why.clear(); Check(!perf::shaders::transform(s, pixel, out, f, why) && !why.empty(), what); };
    const auto with = [](std::string s, const std::string& a, const std::string& b) { const size_t i = s.find(a); return i == std::string::npos ? std::string("?") : s.replace(i, a.size(), b); };
    refused("", false, "an empty text");
    refused("float4 main() : SV_TARGET { return 0; }", true, "no object constants");
    refused(kVs + kConstants, false, "object constants twice");
    refused(with(kVs, "register(b1)", "register(b2)"), false, "another register");
    refused(with(kVs, "float3 vTint;", "half3 vTint;"), false, "an unknown type");
    refused(with(kVs, "vList[ 3 ]", "vList[ COUNT ]"), false, "an array of unknown size");
    refused(with(kVs, "vList[ 3 ]", "vList[ 30 ]"), false, "constants that are too large");
    refused(with(kVs, "float4x4 WorldMatrix", "float4x4 Other"), false, "constants that do not begin with the matrix");
    refused(with(kVs, "main( VS_INPUT v )", "main( VS_INPUT v, uint i : SV_VertexID )"), false, "a second parameter");
    refused(with(kVs, "VS_OUTPUT main( VS_INPUT v )", "float4 main( VS_INPUT v ) : SV_POSITION"), false, "a bare result of the vertex shader");
    refused(kVs + "\nvoid main ( ) { }", false, "two entry points");
}

static void Cache() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    const std::wstring root = std::wstring(temp) + L"sp_shader_test_" + std::to_wstring(GetCurrentProcessId()), dir = root + L"\\shader_cache";
    const perf::ShaderCache cache(dir, "1.0.0"), other(dir, "1.0.1"), none;
    std::vector<uint8_t> code(5000), got;
    for (size_t i = 0; i < code.size(); ++i) code[i] = (uint8_t)(i * 31 >> 3);
    Check(!cache.Load("text", false, 7, got), "a missing file");
    Check(!none.Store("text", false, 7, code.data(), code.size()) && !none.Load("text", false, 7, got), "no folder");
    Check(cache.Store("text", false, 7, code.data(), code.size()) && cache.Load("text", false, 7, got) && got == code, "written and read");
    Check(!cache.Load("texu", false, 7, got) && !cache.Load("text", true, 7, got) && !cache.Load("text", false, 8, got) && !other.Load("text", false, 7, got), "another text, kind, flag, version");
    const std::wstring path = cache.PathOf("text", false, 7);
    const auto change = [&](long at, int cut) {   // one byte turned, or the file shortened
        cache.Store("text", false, 7, code.data(), code.size());
        FILE* f = _wfopen(path.c_str(), L"r+b");
        if (!f) return Check(false, "open the file");
        if (cut) _chsize_s(_fileno(f), cut);
        else fseek(f, at, SEEK_SET), at = fgetc(f), fseek(f, -1, SEEK_CUR), fputc(at ^ 0x10, f);
        fclose(f);
        Check(!cache.Load("text", false, 7, got) && got.empty(), "a damaged file is believed");
    };
    for (long at : {0L, 9L, 17L, 25L, 33L, 37L, 40L, 2000L, 5039L}) change(at, 0);
    for (int size : {1, 39, 40, 41, 5039}) change(0, size);
    Check(cache.Store("text", false, 7, code.data(), code.size()) && cache.Load("text", false, 7, got) && got == code, "a damaged file is replaced");
    for (int i = 0; i < 40; ++i) cache.Store("text" + std::to_string(i), i & 1, 7, code.data(), code.size());
    Check(cache.Trim(1 << 20) == 0, "nothing to trim");
    const int gone = cache.Trim(100'000);
    Check(gone == 32, "trimmed to half the limit");
    // a file where the folder should be: nothing can be written there
    const std::wstring blocked = root + L"\\blocked";
    if (FILE* f = _wfopen(blocked.c_str(), L"wb")) fclose(f);
    const perf::ShaderCache bad(blocked, "1.0.0");
    Check(!bad.Store("text", false, 7, code.data(), code.size()) && !bad.Load("text", false, 7, got) && bad.Trim(0) == 0, "a folder that cannot be made");
    cache.Trim(0);
    DeleteFileW(blocked.c_str());
    Check(RemoveDirectoryW(dir.c_str()) && RemoveDirectoryW(root.c_str()), "files left behind");
}

int main() {
    Refusals();
    Cache();
    ID3D11Device* d = nullptr;
    ID3D11DeviceContext* c = nullptr;
    ID3D11DeviceContext1* c1 = nullptr;
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &d, nullptr, &c)) || FAILED(c->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&c1))) {
        printf("no software renderer\n");
        return 2;
    }
    for (int n : {1, 256, 700}) {
        const auto a = Draw(d, c, c1, false, n), b = Draw(d, c, c1, true, n);
        size_t painted = 0, bad = 0;
        for (size_t i = 0; i < a.size() && i < b.size(); ++i) painted += a[i] != 0, bad += a[i] != b[i];
        Check(a.size() == 512 * 512 * 8 && a.size() == b.size() && painted > 100 && !bad, "the pictures differ");
        printf("%d objects: %zu bytes painted, %zu differ\n", n, painted, bad);
    }
    printf("shader: %d wrong\n", g_wrong);
    return g_wrong != 0;
}
