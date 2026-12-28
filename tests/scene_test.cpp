// The frames the main thread writes down and the scene thread plays (perf/src/scene): on the software renderer, against the
// same calls made at once. No game needed.
#include "../perf/src/scene/recorder.hpp"
#include "../perf/src/scene/player.hpp"

#include <d3dcompiler.h>
#include "../perf/include/perf_retry.hpp"

#include <cstdio>
#include <thread>
#include <vector>

using namespace perf::scene;
namespace perf::scene { double Now() { return 0; } }

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) ++g_failed, printf("FAILED line %d: %s\n", __LINE__, #x); } while (0)

struct Rig : Host {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext1* context = nullptr;
    Recorder* recorder = nullptr;
    Shown* shown = nullptr;
    int notes = 0, refused = 0, gone = 0;
    size_t at = 0;
    void Sync() override { Tape& t = *recorder->tape; Play(t, t.played, t.cmds.size(), kFirst, context, device, shown, at), t.played = t.cmds.size(); }
    void SyncDone() override {}
    void Note(const char*) override { ++notes; }
    void Cannot(const char*) override { ++refused; }
    void Gone() override { ++gone; }
};

constexpr int kSize = 64;
struct Things {
    ID3D11Texture2D *target, *read, *picture;
    ID3D11RenderTargetView* view;
    ID3D11ShaderResourceView* sampled;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11InputLayout* layout;
    ID3D11Buffer *camera, *objects, *vertices, *indices, *stream;
    ID3D11SamplerState* sampler;
    ID3D11RasterizerState* raster;
};
static const char kCode[] = R"(
cbuffer Camera : register(b0) { row_major float4x4 vp; };
struct One { row_major float4x4 world; float4 color; };
cbuffer Objects : register(b1) { One o[64]; };
Texture2D t : register(t0); SamplerState s : register(s0);
struct V { float4 p : SV_Position; float4 c : COLOR; float2 u : TEXCOORD; };
V vs(float2 p : POSITION, uint i : SV_InstanceID) { V r; r.p = mul(mul(float4(p, 0, 1), o[i].world), vp); r.c = o[i].color; r.u = p * .5 + .5; return r; }
float4 ps(V v) : SV_Target { return v.c * t.Sample(s, v.u); }
)";

static Things Make(ID3D11Device* d) {
    Things x{};
    D3D11_TEXTURE2D_DESC t{kSize, kSize, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    d->CreateTexture2D(&t, nullptr, &x.target), d->CreateRenderTargetView(x.target, nullptr, &x.view);
    t.Usage = D3D11_USAGE_STAGING, t.BindFlags = 0, t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d->CreateTexture2D(&t, nullptr, &x.read);
    t = {4, 4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    d->CreateTexture2D(&t, nullptr, &x.picture), d->CreateShaderResourceView(x.picture, nullptr, &x.sampled);
    ID3DBlob *v = nullptr, *p = nullptr, *e = nullptr;
    D3DCompile(kCode, sizeof kCode - 1, nullptr, nullptr, nullptr, "vs", "vs_4_0", 0, 0, &v, &e);
    D3DCompile(kCode, sizeof kCode - 1, nullptr, nullptr, nullptr, "ps", "ps_4_0", 0, 0, &p, &e);
    if (!v || !p) { printf("shader: %s\n", e ? (const char*)e->GetBufferPointer() : ""); exit(1); }
    d->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &x.vs), d->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &x.ps);
    const D3D11_INPUT_ELEMENT_DESC in{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    d->CreateInputLayout(&in, 1, v->GetBufferPointer(), v->GetBufferSize(), &x.layout);
    const auto buffer = [&](UINT bytes, UINT bind) { D3D11_BUFFER_DESC b{bytes, D3D11_USAGE_DYNAMIC, bind, D3D11_CPU_ACCESS_WRITE, 0, 0}; ID3D11Buffer* r = nullptr; d->CreateBuffer(&b, nullptr, &r); return r; };
    x.camera = buffer(64, D3D11_BIND_CONSTANT_BUFFER), x.objects = buffer(64 * 80, D3D11_BIND_CONSTANT_BUFFER);
    x.vertices = buffer(4096, D3D11_BIND_VERTEX_BUFFER), x.indices = buffer(64, D3D11_BIND_INDEX_BUFFER), x.stream = buffer(4096, D3D11_BIND_VERTEX_BUFFER);
    D3D11_SAMPLER_DESC s{};
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    d->CreateSamplerState(&s, &x.sampler);
    D3D11_RASTERIZER_DESC r{};
    r.FillMode = D3D11_FILL_SOLID, r.CullMode = D3D11_CULL_NONE, r.DepthClipEnable = TRUE;
    d->CreateRasterizerState(&r, &x.raster);
    return x;
}
struct Object { float world[16], color[4]; };
static Object At(float x, float y, float size, float r, float g, float b) { return {{size, 0, 0, 0, 0, size, 0, 0, 0, 0, 1, 0, x, y, 0, 1}, {r, g, b, 1}}; }

// The same calls on the real context and on the recorder; `c` is one or the other.
static void Draw(ID3D11DeviceContext1* c, const Things& x, const Camera& camera, const std::vector<Object>& objects, uint32_t shade, uint64_t* names) {
    const float clear[4] = {.1f, .2f, .3f, 1};
    c->OMSetRenderTargets(1, &x.view, nullptr);
    const D3D11_VIEWPORT v{0, 0, kSize, kSize, 0, 1};
    c->RSSetViewports(1, &v), c->RSSetState(x.raster);
    c->ClearRenderTargetView(x.view, clear);
    uint32_t pixels[16];
    for (int i = 0; i < 16; ++i) pixels[i] = 0xff000000 | (i & 1 ? 0xffffff : shade);
    c->UpdateSubresource(x.picture, 0, nullptr, pixels, 16, 0);
    const auto put = [&](ID3D11Buffer* b, const void* data, size_t bytes, D3D11_MAP how = D3D11_MAP_WRITE_DISCARD, size_t at = 0) {
        D3D11_MAPPED_SUBRESOURCE m{};
        c->Map(b, 0, how, 0, &m);
        if (names && b == x.objects) {
            auto* r = static_cast<Recorder*>(c);
            Tape& t = *r->tape;
            Cmd& k = t.cmds.back();
            k.stage |= kBodiesIn, k.e = (uint32_t)t.bodies.size();
            t.bodies.push_back({m.pData, (int)objects.size(), 80, names});
        }
        memcpy((char*)m.pData + at, data, bytes);
        c->Unmap(b, 0);
    };
    std::vector<Object> all(objects);
    all.resize(64);
    put(x.camera, camera.vp, 64), put(x.objects, all.data(), all.size() * sizeof(Object));
    const float quad[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
    const uint16_t order[6] = {0, 1, 2, 2, 1, 3};
    put(x.vertices, quad, sizeof quad), put(x.indices, order, sizeof order);
    const UINT stride = 8, zero = 0;
    c->IASetInputLayout(x.layout), c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->IASetVertexBuffers(0, 1, &x.vertices, &stride, &zero), c->IASetIndexBuffer(x.indices, DXGI_FORMAT_R16_UINT, 0);
    c->VSSetShader(x.vs, nullptr, 0), c->PSSetShader(x.ps, nullptr, 0);
    ID3D11Buffer* both[2] = {x.camera, x.objects};
    c->VSSetConstantBuffers(0, 2, both);
    c->PSSetShaderResources(0, 1, &x.sampled), c->PSSetSamplers(0, 1, &x.sampler);
    c->DrawIndexedInstanced(6, (UINT)objects.size(), 0, 0, 0);
    // a buffer written piece by piece, and one written twice with a draw in between
    const float corner[6] = {-.9f, -.9f, -.7f, -.9f, -.9f, -.7f}, other[6] = {.9f, .9f, .7f, .9f, .9f, .7f};
    put(x.stream, corner, sizeof corner);
    c->IASetVertexBuffers(0, 1, &x.stream, &stride, &zero);
    put(x.stream, other, sizeof other, D3D11_MAP_WRITE_NO_OVERWRITE, 64);
    c->Draw(3, 0), c->Draw(3, 8);
    Object again = At(0, .4f, .5f, 1, 1, 0);
    all.assign(64, again);
    put(x.objects, all.data(), all.size() * sizeof(Object));
    c->Draw(3, 0);
}
static std::vector<uint32_t> See(ID3D11DeviceContext1* c, const Things& x) {
    std::vector<uint32_t> r(kSize * kSize);
    c->CopyResource(x.read, x.target);
    D3D11_MAPPED_SUBRESOURCE m{};
    c->Map(x.read, 0, D3D11_MAP_READ, 0, &m);
    for (int y = 0; y < kSize; ++y) memcpy(&r[(size_t)y * kSize], (char*)m.pData + (size_t)y * m.RowPitch, kSize * 4);
    c->Unmap(x.read, 0);
    return r;
}
static Camera Eye(float x, float y) {
    Camera c{};
    for (int i = 0; i < 4; ++i) c.view[i * 5] = c.proj[i * 5] = c.inv_view[i * 5] = 1;
    c.inv_view[12] = x, c.inv_view[13] = y, c.position[0] = x, c.position[1] = y;
    c.view[12] = -x, c.view[13] = -y;
    Multiply(c.view, c.proj, c.vp);
    c.system = 7, c.good = true;
    return c;
}
static long Refs(IUnknown* p) { p->AddRef(); return (long)p->Release(); }

int main() {
    {
        using namespace perf::retry;
        Backoff r, other;
        uint64_t t = 1ull << 34;
        CHECK(r.Ready(t) && !r.Success(t));
        for (auto seconds : {2u, 4u, 8u, 16u, 32u, 60u, 60u}) {
            CHECK(r.Fail(t) == seconds);
            t += 1000ull * seconds;
            CHECK(!r.Ready(t - 1) && r.Ready(t) && other.Ready(t - 1));
        }
        CHECK(r.Success(t) && !r.Success(t + 59999) && r.Delay() == 60);
        r.Interrupt();
        CHECK(!r.Success(t + 70000) && r.Delay() == 60);
        CHECK(!r.Success(t + 130000) && !r.Delay());
        CHECK(r.Fail(t + 130001) == 2);
        r.Reset();
        CHECK(r.Ready(t) && !r.Delay() && !r.Success(t));
        CHECK(!Permanent(DXGI_STATUS_OCCLUDED) && !Permanent(DXGI_ERROR_WAIT_TIMEOUT));
        CHECK(!Permanent(E_OUTOFMEMORY) && !Permanent(E_FAIL));
        CHECK(Permanent(DXGI_ERROR_DEVICE_REMOVED) && Permanent(DXGI_ERROR_DEVICE_RESET));
        CHECK(Permanent(DXGI_ERROR_DEVICE_HUNG) && Permanent(E_NOINTERFACE));
    }
    {
        using namespace perf::retry;
        // A visibility pause is not a failure. It preserves the last level
        // but cannot grow it, even while we receive thousands of polls.
        Backoff r;
        WindowGate w;
        uint64_t t = 1ull << 34;
        for (bool covered : {false, true}) {
            CHECK(w.Pause(covered));
            for (int i = 0; i < 900; ++i, t += 100) {
                CHECK(!w.Observe(r, t, true, false));
                CHECK(!w.PollDue(t + 99) && !w.Pause(covered));
                CHECK(r.Ready(t) && !r.Delay());
            }
            CHECK(w.PollDue(t) && w.Observe(r, t, false, false));
            w.Starting(t);
            CHECK(w.First() && w.Presented(t + 50));
            CHECK(!w.First() && !w.Presented(t + 60));
            CHECK(!w.Observe(r, t + 1049, false, true));
            CHECK(w.Observe(r, t + 1050, false, true));
            t += 1100;
        }
        for (bool restore : {false, true}) {
            w.Reset();
            r.Reset();
            for (auto delay : {2u, 4u, 8u, 16u}) {
                w.NewFailure();
                CHECK(r.Fail(t) == delay);
                if (delay != 16) t += 1000ull * delay;
            }
            CHECK(!w.Observe(r, t, restore, false));
            CHECK(!w.Observe(r, t + 100, restore, false));
            CHECK(w.Observe(r, t + 200, false, !restore));
            CHECK(r.Ready(t + 200) && r.Delay() == 16);
            w.Starting(t + 200);
            w.NewFailure();
            CHECK(r.Fail(t + 250) == 32);
            CHECK(!w.Observe(r, t + 350, false, true));   // still foreground
            CHECK(!w.Observe(r, t + 450, false, false));
            CHECK(!w.Observe(r, t + 550, false, true));   // throttle the next edge
            CHECK(w.Observe(r, t + 1200, false, true));
            CHECK(r.Delay() == 32 && r.Success(t + 1200));
            r.Interrupt();
            CHECK(!r.Success(t + 91200) && r.Delay() == 32);
            CHECK(!r.Success(t + 151200) && !r.Delay());
        }
    }
    Rig rig;
    ID3D11DeviceContext* first = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &rig.device, nullptr, &first))) return printf("no software renderer\n"), 1;
    first->QueryInterface(IID_PPV_ARGS(&rig.context));
    const Things x = Make(rig.device);
    Recorder recorder(rig.context, &rig);
    Shown shown;
    rig.recorder = &recorder, rig.shown = &shown;
    recorder.owner = GetCurrentThreadId();
    const std::vector<Object> before = {At(-.4f, 0, .2f, 1, 0, 0), At(.4f, .2f, .2f, 0, 1, 0)}, after = {At(0, 0, .2f, 1, 0, 0), At(.4f, -.2f, .2f, 0, 1, 0)}, half = {At(-.2f, 0, .2f, 1, 0, 0), At(.4f, 0, .2f, 0, 1, 0)};
    const Camera here = Eye(0, 0), there = Eye(.5f, .25f), between = Eye(.25f, .125f);
    std::vector<uint64_t> names = {11, 12};
    const auto direct = [&](const Camera& c, const std::vector<Object>& o, uint32_t shade) { rig.context->ClearState(), Draw(rig.context, x, c, o, shade, nullptr); return See(rig.context, x); };
    const auto was = direct(here, before, 0x808080), is = direct(there, after, 0x404040), middle = direct(between, half, 0x404040);
    CHECK(was != is && is != middle);

    // ---- played once and several times it is the picture of the calls themselves
    Tape a, b, c;
    const auto record = [&](Tape& t, const Camera& camera, const std::vector<Object>& o, uint32_t shade, uint64_t serial) {
        t.Clear(), t.serial = serial, recorder.tape = &t;
        recorder.WriteState();
        Draw(&recorder, x, camera, o, shade, names.data());
        t.camera = camera, recorder.tape = nullptr;
    };
    const auto install = [&](Tape& t, float alpha) {
        shown.moves.Next(t, alpha), shown.path.Next(t.camera, alpha);
        for (Cmd& k : t.cmds) if (k.op == kWrite) shown.path.Mark(k);
        shown.tape = &t;
    };
    const auto play = [&](Tape& t, float alpha, bool fresh) {
        shown.moves.alpha = alpha, shown.path.At(alpha), shown.fleet.Begin();
        Play(t, 0, t.cmds.size(), fresh ? kFirst : kAgain, rig.context, rig.device, &shown, rig.at);
        return See(rig.context, x);
    };
    rig.context->ClearState();
    recorder.ReadState();
    record(a, here, before, 0x808080, 1);
    CHECK(rig.notes == 0 && rig.refused == 0);
    install(a, 1);
    CHECK(play(a, 1, true) == was);
    CHECK(play(a, 1, false) == was);

    // ---- between two frames: everything half way, the camera too; at the end exactly the new frame
    record(b, there, after, 0x404040, 2);
    install(b, 1);
    CHECK(play(b, 0, true) != is);
    const auto seen = play(b, .5f, false);
    int off = 0;
    for (size_t i = 0; i < seen.size(); ++i) for (int k = 0; k < 32; k += 8) off += abs((int)(seen[i] >> k & 255) - (int)(middle[i] >> k & 255)) > 2;
    CHECK(off <= kSize * kSize / 50);   // edges
    CHECK(play(b, 1, false) == is);

    // ---- an object of another name does not come from the old one's place, one that jumps is not dragged along
    names = {21, 12};
    record(c, there, before, 0x404040, 3);
    install(c, 1);
    const auto stranger = play(c, .01f, true);
    std::vector<Object> mixed = {before[0], after[1]};
    CHECK(stranger == direct(there, mixed, 0x404040) || [&] { int n = 0; const auto d = direct(there, mixed, 0x404040); for (size_t i = 0; i < d.size(); ++i) n += d[i] != stranger[i]; return n < 80; }());
    names = {21, 12}, shown.moves.jump = .1f;
    record(a, there, after, 0x404040, 4);
    install(a, 1);
    CHECK(play(a, .3f, true) == is);

    // ---- the state the recording ends with is the state the context gets
    {
        Tape rest;
        recorder.tape = &rest, recorder.WriteState(), recorder.tape = nullptr;
        rig.context->ClearState();
        Play(rest, 0, rest.cmds.size(), kFirst, rig.context, rig.device, nullptr, rig.at);
        ID3D11VertexShader* vs = nullptr;
        ID3D11Buffer* cb[2] = {};
        ID3D11RenderTargetView* target = nullptr;
        ID3D11ShaderResourceView* sampled = nullptr;
        rig.context->VSGetShader(&vs, nullptr, nullptr), rig.context->VSGetConstantBuffers(0, 2, cb), rig.context->OMGetRenderTargets(1, &target, nullptr), rig.context->PSGetShaderResources(0, 1, &sampled);
        CHECK(vs == x.vs && cb[0] == x.camera && cb[1] == x.objects && target == x.view && sampled == x.sampled);
        for (IUnknown* p : {(IUnknown*)vs, (IUnknown*)cb[0], (IUnknown*)cb[1], (IUnknown*)target, (IUnknown*)sampled}) if (p) p->Release();
    }

    // ---- reading back plays what there is first; what cannot be repeated is refused; another thread is noticed and served
    {
        a.Clear(), a.serial = 5, recorder.tape = &a;
        recorder.WriteState();
        const float red[4] = {1, 0, 0, 1};
        recorder.ClearRenderTargetView(x.view, red);
        const auto now = See(&recorder, x);
        CHECK(now[0] == 0xff0000ff && a.direct == 1 && rig.notes == 1);
        const auto fits = a.direct;
        recorder.DispatchIndirect(x.indices, 0);
        CHECK(rig.refused == 1 && a.direct == fits + 1);
        CHECK(!recorder.foreign);
        const size_t commands = a.cmds.size();
        std::thread([&] { recorder.SetPredication(nullptr, FALSE); }).join();
        CHECK(recorder.foreign && a.cmds.size() == commands);
        recorder.tape = nullptr;
    }

    // ---- the frame shown, after a part of the next was played for the main thread: its buffers are written again, no
    // question is asked twice, and the next part of the new frame finds its own data again
    {
        names = {21, 12};
        ID3D11Query* query = nullptr;
        const D3D11_QUERY_DESC what{D3D11_QUERY_OCCLUSION, 0};
        rig.device->CreateQuery(&what, &query);
        rig.context->ClearState(), recorder.ReadState();
        record(a, here, before, 0x808080, 21);
        recorder.tape = &a, recorder.Begin(query), recorder.Draw(3, 0), recorder.End(query), recorder.tape = nullptr;
        shown.moves.jump = 400, install(a, 1);
        const auto show = [&](Tape& t, bool fresh, bool part, size_t to) {
            const Turn turn = shown.Next(t, fresh, part);
            shown.moves.alpha = 1, shown.path.At(1), shown.fleet.Begin();
            Play(t, turn.from, to, turn.how, rig.context, rig.device, &shown, rig.at);
            if (part) t.played = to;
            return turn;
        };
        CHECK(show(a, true, false, a.cmds.size()).how == kFirst);
        const auto old = See(rig.context, x);
        CHECK(show(a, false, false, a.cmds.size()).how == kAgain && See(rig.context, x) == old);
        UINT64 seen_by_query = 0;
        while (rig.context->GetData(query, &seen_by_query, sizeof seen_by_query, 0) == S_FALSE) {}
        record(b, there, after, 0x404040, 22);
        Turn turn = show(b, true, true, b.cmds.size() / 2);   // plain data, as the camera of a frame that is not matched yet
        CHECK(turn.from == 0 && turn.how == kFirst);
        rig.context->ClearState(), rig.context->Begin(query);   // open: it would be ended by a second End
        turn = show(a, false, false, a.cmds.size());
        CHECK(turn.from == 0 && turn.how == kRewrite && See(rig.context, x) == old);
        rig.context->End(query);
        UINT64 whole = 0;
        while (rig.context->GetData(query, &whole, sizeof whole, 0) == S_FALSE) {}
        CHECK(whole > seen_by_query);
        CHECK(show(a, false, false, a.cmds.size()).how == kAgain && See(rig.context, x) == old);
        turn = show(b, true, true, b.cmds.size());
        CHECK(turn.from == 0 && turn.how == kFirst);           // the old one came between
        CHECK(show(b, true, true, b.cmds.size()).from == b.cmds.size());
        b.played = 0, install(b, 1);
        CHECK(show(b, true, false, b.cmds.size()).how == kFirst && See(rig.context, x) == direct(there, after, 0x404040));
        rig.context->ClearState();
        query->Release();
    }

    // ---- questions beyond what Direct3D has, and references: the engine's own is the last
    {
        a.Clear(), a.serial = 30, recorder.tape = &a;
        ID3D11Buffer* many[40];
        UINT s40[40], o40[40];
        memset(many, 0xff, sizeof many);
        recorder.IAGetVertexBuffers(0, 40, many, s40, o40);
        CHECK(!many[32] && !many[39] && !s40[39]);
        memset(many, 0xff, sizeof many), recorder.VSGetConstantBuffers(8, 20, many);
        CHECK(!many[6] && !many[19]);
        for (ID3D11Buffer* p : many) if (p && p != (ID3D11Buffer*)~0ull) p->Release();
        const UINT stride = 8, zero = 0;
        recorder.IASetVertexBuffers(31, 1, &x.vertices, &stride, &zero);
        ID3D11Buffer* last = nullptr;
        recorder.IAGetVertexBuffers(31, 1, &last, nullptr, nullptr);
        CHECK(last == x.vertices);
        if (last) last->Release();
        recorder.tape = nullptr;
        ID3D11DeviceContext1* more = nullptr;
        recorder.AddRef(), recorder.QueryInterface(IID_PPV_ARGS(&more));
        CHECK(more == &recorder && recorder.Release() == 2 && more->Release() == 1 && rig.gone == 0);
        const long before_it = Refs(rig.context);
        rig.context->AddRef();                                   // the engine's own
        recorder.Release();
        CHECK(rig.gone == 1 && Refs(rig.context) == before_it);
    }

    // ---- nothing is held when the frames are gone, memory is given back when far less is needed
    rig.context->ClearState(), rig.context->Flush();
    a.Clear(), b.Clear(), c.Clear();
    CHECK(Refs(x.camera) == 1 && Refs(x.objects) == 1 && Refs(x.picture) == 1);
    Arena memory;
    for (int i = 0; i < 20; ++i) CHECK(((uintptr_t)memory.Get(3 << 20) & 63) == 0);
    void* p = memory.Get(1000);
    memory.Shrink(p, 1000, 100);
    CHECK((char*)memory.Get(16) == (char*)p + 128);
    for (int i = 0; i < 4; ++i) {   // big ones of which little is used cost their size once
        void* big = memory.Get(16 << 20);
        memset(big, 1, 16 << 20), memory.Shrink(big, 16 << 20, 1 << 20);
    }
    CHECK(memory.Used() < 65 << 20 && memory.Backed() <= 81 << 20);
    memory.Reset();
    CHECK(memory.Backed() > 60 << 20);          // for the next frame
    for (int i = 0; i < 401; ++i) memset(memory.Get(1000), 1, 1000), memory.Reset();
    CHECK(memory.Backed() <= 8 << 20);
    memset(memory.Get(32 << 20), 1, 32 << 20);   // and taken again
    printf(g_failed ? "%d checks FAILED\n" : "all checks passed\n", g_failed);
    return g_failed != 0;
}
