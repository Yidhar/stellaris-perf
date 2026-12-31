// WARP only. Exercise the renderer's real tape and the production scoped
// ImGui slot swap. No game, window, user input, adapter or swap chain needed.
#include "scene/recorder.hpp"
#include "scene/player.hpp"
#include "scene/imgui.hpp"
#include <d3dcompiler.h>
#include <d3d11sdklayers.h>
#include <wrl/client.h>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <vector>

namespace perf::scene { double Now() { return 0; } }

namespace {
using namespace perf::scene;
using Microsoft::WRL::ComPtr;
using Context = ID3D11DeviceContext;
using Picture = std::vector<uint32_t>;
constexpr UINT W = 64, H = 48;
constexpr D3D11_RECT panels[] = {{4, 8, 23, 28}, {27, 6, 43, 16}};
constexpr unsigned panelPixels = 19 * 20 + 16 * 10;
constexpr float red[] = {1, 0, 0, 1}, green[] = {0, 1, 0, 1};
unsigned failures{};

void check(bool ok, const char* what, int line) {
    if (!ok) { std::printf("FAIL line=%d %s\n", line, what); ++failures; }
}
void require(HRESULT hr, const char* what, int line) {
    if (FAILED(hr)) {
        std::printf("D3D error line=%d hr=%08lX %s\n", line, static_cast<unsigned long>(hr), what);
        std::exit(2);
    }
}
#define TEST86(expr) check(!!(expr), #expr, __LINE__)
#define OK86(expr) require((expr), #expr, __LINE__)

struct NoBorrow final : Host {
    void Sync() override { TEST86(false); }
    void SyncDone() override { TEST86(false); }
    void Note(const char*) override { TEST86(false); }
    void Cannot(const char*) override { TEST86(false); }
    void Gone() override { TEST86(false); }
};

ComPtr<ID3DBlob> shader(const char* entry, const char* profile) {
    static const char text[] = R"(
        cbuffer Paint : register(b0) { float4 ink; }
        float4 Full(uint id : SV_VertexID) : SV_Position {
            return float4(float2((id << 1) & 2, id & 2) * float2(2, -2) + float2(-1, 1), 0, 1);
        }
        float4 Sea() : SV_Target { return float4(0, 0, 1, 1); }
        float4 Panel() : SV_Target { return ink; }
    )";
    ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(text, sizeof text - 1, nullptr, nullptr, nullptr,
                                  entry, profile, 0, 0, &code, &errors);
    if (FAILED(hr) && errors) std::printf("%s\n", static_cast<const char*>(errors->GetBufferPointer()));
    OK86(hr);
    return code;
}

struct Lab {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext1> real;
    ComPtr<ID3D11InfoQueue> info;
    ComPtr<ID3D11Texture2D> output, staging;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> sea, panel;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> indices, tint;
    NoBorrow host;
    std::unique_ptr<Recorder> recorder;
    std::unique_ptr<Shown> shown;
    Context* cached{}; // the backend, initialized before recording
    uint64_t serial{};

    Lab() {
        ComPtr<Context> base;
        auto open = [&](UINT options) {
            return D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                options | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS,
                nullptr, 0, D3D11_SDK_VERSION, device.ReleaseAndGetAddressOf(), nullptr, base.ReleaseAndGetAddressOf());
        };
        const HRESULT debug = open(D3D11_CREATE_DEVICE_DEBUG);
        if (FAILED(debug)) OK86(open(0));
        else OK86(device.As(&info));
        OK86(base.As(&real));
        std::printf("WARP debug=%d debug_hr=%08lX pixels=%u\n", int(info.Get() != nullptr),
                    static_cast<unsigned long>(debug), W * H);
        cached = real.Get();
        recorder = std::make_unique<Recorder>(real.Get(), &host);
        recorder->owner = GetCurrentThreadId();
        shown = std::make_unique<Shown>();
        D3D11_TEXTURE2D_DESC d{W, H, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1,0},
                               D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        OK86(device->CreateTexture2D(&d, nullptr, &output));
        OK86(device->CreateRenderTargetView(output.Get(), nullptr, &target));
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        OK86(device->CreateTexture2D(&d, nullptr, &staging));
        auto v = shader("Full", "vs_4_0");
        OK86(device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs));
        auto b = shader("Sea", "ps_4_0");
        OK86(device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &sea));
        auto p = shader("Panel", "ps_4_0");
        OK86(device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &panel));
        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_NONE;
        rs.ScissorEnable = rs.DepthClipEnable = TRUE;
        OK86(device->CreateRasterizerState(&rs, &raster));
        const UINT values[] = {0, 1, 2};
        D3D11_SUBRESOURCE_DATA initial{values, 0, 0};
        D3D11_BUFFER_DESC ib{sizeof values, D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0};
        OK86(device->CreateBuffer(&ib, &initial, &indices));
        D3D11_BUFFER_DESC cb{sizeof red, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        OK86(device->CreateBuffer(&cb, nullptr, &tint));
    }

    // Full blue scene on black, using the same immutable index buffer for UI.
    void sceneDraw(Context* c) {
        c->ClearState();
        c->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        const float black[] = {0, 0, 0, 1};
        c->ClearRenderTargetView(target.Get(), black);
        const D3D11_VIEWPORT vp{0, 0, float(W), float(H), 0, 1};
        const D3D11_RECT full{0, 0, LONG(W), LONG(H)};
        c->RSSetViewports(1, &vp);
        c->RSSetScissorRects(1, &full);
        c->RSSetState(raster.Get());
        c->IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R32_UINT, 0);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(vs.Get(), nullptr, 0);
        c->PSSetShader(sea.Get(), nullptr, 0);
        c->DrawIndexed(3, 0, 0);
    }
    Picture pixels() {
        Picture result(W * H);
        real->CopyResource(staging.Get(), output.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        OK86(real->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
        for (unsigned y=0; y<H; ++y)
            std::memcpy(result.data()+y*W, static_cast<const unsigned char*>(m.pData)+y*m.RowPitch, W*4);
        real->Unmap(staging.Get(), 0);
        return result;
    }
    void begin(Tape& t) {
        t.serial = ++serial;
        recorder->tape = &t;
        sceneDraw(recorder.get());
    }
    void play(Tape& t, size_t start, size_t end, How how) {
        size_t cursor = start;
        shown->tape = &t;
        shown->counts = {};
        Play(t, start, end, how, real.Get(), device.Get(), shown.get(), cursor);
        TEST86(!shown->counts.error);
    }
    Turn next(Tape& t, How expected) {
        auto turn = shown->Next(t, expected == kFirst, false);
        TEST86(turn.how == expected && turn.from == 0);
        return turn;
    }
    void whole(Tape& t, How expected) {
        const auto turn = next(t, expected);
        play(t, turn.from, t.cmds.size(), turn.how);
    }
    void reset() {
        TEST86(cached == real.Get());
        TEST86(!recorder->foreign.load());
        recorder->tape = nullptr;
        shown->tape = nullptr;
        shown->played = nullptr;
        shown->played_serial = 0;
        real->ClearState();
    }
    void diagnostics() {
        real->ClearState(); real->Flush();
        OK86(device->GetDeviceRemovedReason());
        if (!info) return;
        const auto n = info->GetNumStoredMessages();
        unsigned bad = 0;
        for (UINT64 i=0; i<n; ++i) {
            SIZE_T len = 0;
            OK86(info->GetMessage(i,nullptr,&len));
            std::vector<unsigned char> raw(len);
            auto* msg = reinterpret_cast<D3D11_MESSAGE*>(raw.data());
            OK86(info->GetMessage(i,msg,&len));
            if (msg->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
                ++bad; std::printf("D3D11 severity=%d id=%d %s\n",int(msg->Severity),int(msg->ID),msg->pDescription);
            }
        }
        std::printf("WARP warning_or_worse=%u dropped=%llu\n", bad,info->GetNumMessagesDiscardedByMessageCountLimit());
        TEST86(!bad && !info->GetNumMessagesDiscardedByMessageCountLimit());
    }
};

struct Callback {
    Lab& lab;
    Context** slot;
    Context* expected;
    const float* ink;
    unsigned calls{};
    // Optional deterministic preemption: A has bound its state, and the
    // main thread has just set B's PS/CB/scissor but not yet drawn/restored.
    Tape* interrupted{};
    size_t cut{};
    How how{};
    Picture atCut;
    static void run(void* arg) {
        auto& x = *static_cast<Callback*>(arg);
        ++x.calls;
        Context* c = *x.slot;
        TEST86(c == x.expected);
        ComPtr<ID3D11PixelShader> prior;
        ComPtr<ID3D11Buffer> cb;
        UINT n = 1;
        D3D11_RECT priorClip{};
        c->PSGetShader(&prior, nullptr, nullptr);
        c->PSGetConstantBuffers(0, 1, &cb);
        c->RSGetScissorRects(&n, &priorClip);
        TEST86(n == 1 && prior.Get() == x.lab.sea.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        OK86(c->Map(x.lab.tint.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
        std::memcpy(m.pData, x.ink, sizeof red);
        c->Unmap(x.lab.tint.Get(), 0);
        c->PSSetConstantBuffers(0, 1, x.lab.tint.GetAddressOf());
        c->PSSetShader(x.lab.panel.Get(), nullptr, 0);
        c->RSSetScissorRects(1, &panels[0]);
        if (x.interrupted) {
            x.lab.play(*x.interrupted, x.cut, x.interrupted->cmds.size(), x.how);
            x.atCut = x.lab.pixels(); // A only, BEFORE any Draw from B
        }
        c->DrawIndexed(3, 0, 0);
        c->RSSetScissorRects(1, &panels[1]);
        c->DrawIndexed(3, 0, 0);
        c->RSSetScissorRects(n, &priorClip);
        c->PSSetShader(prior.Get(), nullptr, 0);
        c->PSSetConstantBuffers(0, 1, cb.GetAddressOf());
    }
    void invoke(bool fixed) {
        TEST86(*slot == lab.real.Get());
        if (fixed) {
            const unsigned count = imgui::Invoke(slot, *lab.recorder, &run, this);
            TEST86(count == 2);
        } else run(this);
        TEST86(calls == 1 && *slot == lab.real.Get());
    }
};

unsigned difference(const Picture& a, const Picture& b) {
    TEST86(a.size()==W*H && b.size()==a.size());
    if (a.size()!=b.size()) return UINT_MAX;
    unsigned changed=0;
    for (size_t i=0;i<a.size();++i) changed += a[i]!=b[i];
    return changed;
}
const char* name(How h) { return h==kFirst ? "kFirst" : h==kAgain ? "kAgain" : "kRewrite"; }
void measure(const char* test, bool fixed, How h, const Picture& ref, const Picture& actual, unsigned oldDiff) {
    const auto d=difference(ref,actual);
    std::printf("case=%s path=%s how=%s differing_pixels=%u/%u\n",
                test,fixed?"scoped":"cached",name(h),d,W*H);
    TEST86(d==(fixed?0u:oldDiff));
}

// Intervening tape reuses the SAME dynamic cbuffer and writes it green;
// kRewrite must really upload the first tape's red data again.
void overwrite(Lab& g, Tape& other, const Picture& greenRef) {
    g.begin(other);
    Context* c=g.recorder.get();
    Callback upload{g,&c,c,green};
    Callback::run(&upload);
    g.recorder->tape=nullptr;
    g.whole(other,kFirst);
    TEST86(!difference(greenRef,g.pixels()));
}

void lost(Lab& g, bool fixed, const Picture& emptyRef, const Picture& fullRef, const Picture& greenRef) {
    Tape a, other;
    g.sceneDraw(g.real.Get()); // a perfectly valid previous picture
    g.begin(a);
    Callback ui{g,&g.cached,fixed?static_cast<Context*>(g.recorder.get()):g.real.Get(),red};
    ui.invoke(fixed);
    g.recorder->tape=nullptr;
    // Stale slot really did draw the two panels, but only on the old image.
    TEST86(!difference(fixed?emptyRef:fullRef,g.pixels()));
    for (How h : {kFirst,kAgain,kRewrite}) {
        if (h==kRewrite) overwrite(g,other,greenRef);
        g.whole(a,h);
        measure("lost",fixed,h,fullRef,g.pixels(),panelPixels);
    }
    g.reset();
}

void interleaved(Lab& g, bool fixed, const Picture& emptyRef, const Picture& greenRef) {
    Tape a, other;
    g.begin(a);
    g.recorder->tape=nullptr;
    TEST86(!a.cmds.empty() && a.cmds.back().op==kDrawIndexed);
    const auto cut=a.cmds.size()-1;
    for (How h : {kFirst,kAgain,kRewrite}) {
        if (h==kRewrite) overwrite(g,other,greenRef);
        auto turn=g.next(a,h);
        g.play(a,turn.from,cut,turn.how); // binds A's blue PS, full-size clip
        Tape next;
        g.begin(next);                    // setup for B is only recorded
        Callback ui{g,&g.cached,fixed?static_cast<Context*>(g.recorder.get()):g.real.Get(),red};
        ui.interrupted=&a;ui.cut=cut;ui.how=turn.how;
        ui.invoke(fixed);
        g.recorder->tape=nullptr;
        // A's black clear is still visible outside the red scissor in the
        // broken run. In the fixed run A fills every pixel in blue.
        measure("interleaved",fixed,h,emptyRef,ui.atCut,W*H);
        if (!fixed && ui.atCut.size()==W*H) {
            TEST86(ui.atCut[0]==0xff000000u);
            TEST86(ui.atCut[8*W+4]==0xff0000ffu);
        }
    }
    g.reset();
}
// Two distinct class instances. Passing a larger capacity (ImGui uses
// 256) must not be confused with the actual number of active interfaces.
void classes(Lab& g) {
    auto& r = *g.recorder;
    const char hlsl[] = R"(
        interface IColor { float4 Get(); };
        class R : IColor { float4 Get(){ return float4(1,0,0,1); } };
        class G : IColor { float4 Get(){ return float4(0,1,0,1); } };
        IColor first; IColor second;
        float4 main() : SV_Target { return first.Get() + second.Get(); }
    )";
    ComPtr<ID3DBlob> bin;
    OK86(D3DCompile(hlsl, sizeof(hlsl)-1, nullptr, nullptr, nullptr, "main", "ps_5_0",
                    0, 0, &bin, nullptr));
    ComPtr<ID3D11ClassLinkage> link;
    OK86(g.device->CreateClassLinkage(&link));
    ComPtr<ID3D11PixelShader> ps;
    OK86(g.device->CreatePixelShader(bin->GetBufferPointer(), bin->GetBufferSize(), link.Get(), &ps));
    ComPtr<ID3D11ClassInstance> a, b;
    OK86(link->CreateClassInstance("R", 0, 0, 0, 0, &a));
    OK86(link->CreateClassInstance("G", 0, 0, 0, 0, &b));
    ID3D11ClassInstance* pair[]{a.Get(), b.Get()};
    Tape t, next;
    g.real->ClearState();
    g.real->PSSetShader(ps.Get(), pair, 2);
    r.ReadState();
    r.tape = &t;
    r.WriteState();
    g.real->ClearState(); // only the tape is allowed to answer
    constexpr UINT many=256;
    for (UINT cap : {0u,1u,2u,many}) {
        ID3D11ClassInstance* got[many]{};
        UINT n=cap;
        r.PSGetShader(nullptr, got, &n);
        TEST86(n == std::min(2u,cap));
        for (UINT i=0; i<n; ++i) { TEST86(got[i]==pair[i]); got[i]->Release(); }
        n=cap;
        r.PSGetShader(nullptr, nullptr, &n);
        TEST86(n==2);
    }
    r.PSGetShader(nullptr, nullptr, nullptr);
    ID3D11ClassInstance* reverse[]{b.Get(), a.Get()};
    r.PSSetShader(ps.Get(), reverse, 2);
    reverse[0]=reverse[1]=nullptr;
    r.tape=&next;
    r.WriteState();
    t.Clear();
    memset(t.memory.Get(512), 0, 512);
    r.tape=nullptr;
    g.whole(next,kFirst);
    ID3D11ClassInstance* got[many]{};
    UINT n=many;
    ComPtr<ID3D11PixelShader> actual;
    g.real->PSGetShader(&actual, got, &n);
    TEST86(n==2 && actual.Get()==ps.Get() && got[0]==b.Get() && got[1]==a.Get());
    for (UINT i=0; i<n; ++i) got[i]->Release();
    g.reset();
}
static void trap(void*) { RaiseException(0xe0000086, 0, 0, nullptr); }
static bool unwind(Context** slot, Recorder& r) {
    __try { imgui::Invoke(slot, r, trap, nullptr); }
    __except (GetExceptionCode()==0xe0000086 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return true;
    }
    return false;
}
static void clearSlot(void* arg) {
    imgui::Restore();
    auto** slot = static_cast<Context**>(arg);
    *slot = nullptr; // a callback shut down the backend
}
void ownership(Lab& g) {
    auto& r=*g.recorder;
    Tape t;
    r.tape=&t;
    r.ClearState();
    auto* real = static_cast<Context*>(g.real.Get());
    Context* slot=real;
    TEST86(unwind(&slot,r) && slot==real && !imgui::inside);
    imgui::Invoke(&slot,r,clearSlot,&slot);
    TEST86(!slot && !imgui::inside);
    auto refs=[](IUnknown* p) { p->AddRef(); return p->Release(); };
    const auto n=refs(real);
    const auto extra=r.count.more.load();
    slot=&r;
    slot->AddRef();
    TEST86(imgui::Normalize(&slot,r));
    TEST86(slot==real && refs(real)==n+1 && r.count.more.load()==extra);
    TEST86(!imgui::Normalize(&slot,r));
    slot->Release();
    TEST86(refs(real)==n);
    const D3D11_RECT sc[2]{{1,2,6,7},{4,4,10,12}};
    const D3D11_VIEWPORT vp[2]{{0,0,8,8,0,1},{1,1,7,7,0,1}};
    r.RSSetScissorRects(2,sc);
    r.RSSetViewports(2,vp);
    for(UINT cap:{0u,1u,2u,16u}) {
        D3D11_RECT rect[16]{};
        D3D11_VIEWPORT view[16]{};
        rect[2].left=99;
        view[2].TopLeftX=99;
        UINT k=cap, j=cap;
        r.RSGetScissorRects(&k,rect);
        r.RSGetViewports(&j,view);
        TEST86(k==std::min(cap,2u) && j==k);
        TEST86(!memcmp(sc,rect,sizeof(*sc)*k) && !memcmp(vp,view,sizeof(*vp)*k));
        TEST86(rect[2].left==(cap>2?0:99) && view[2].TopLeftX==(cap>2?0:99));
        r.RSGetScissorRects(&k,nullptr);
        r.RSGetViewports(&j,nullptr);
        TEST86(k==2 && j==2);
    }
    // Clear and restore the same VS b0 pointer the way the backend does.
    ComPtr<ID3D11Buffer> big;
    D3D11_BUFFER_DESC desc{512,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
    OK86(g.device->CreateBuffer(&desc,nullptr,&big));
    UINT start=16,length=16;
    r.VSSetConstantBuffers1(0,1,big.GetAddressOf(),&start,&length);
    slot=real;
    imgui::Invoke(&slot,r,[](void* p) {
        auto* c=*static_cast<Context**>(p);
        ComPtr<ID3D11Buffer> cb;
        c->VSGetConstantBuffers(0,1,&cb);
        c->VSSetConstantBuffers(0,1,cb.GetAddressOf());
    },&slot);
    start=length=0;
    r.VSGetConstantBuffers1(0,1,nullptr,&start,&length);
    TEST86(start==16 && length==16 && slot==real);
    r.tape=nullptr;
    g.reset();
}


} // namespace

int main() {
    Lab g;
    g.sceneDraw(g.real.Get());
    const auto sea=g.pixels();
    for(auto p:sea)TEST86(p==0xffff0000u);
    Callback ui{g,&g.cached,g.real.Get(),red};
    Callback::run(&ui);
    const auto redRef=g.pixels();
    g.sceneDraw(g.real.Get());
    Callback second{g,&g.cached,g.real.Get(),green};
    Callback::run(&second);
    const auto greenRef=g.pixels();
    TEST86(difference(sea,redRef)==panelPixels);
    TEST86(difference(redRef,greenRef)==panelPixels);
    for(bool fixed:{false,true}) {
        lost(g,fixed,sea,redRef,greenRef);
        interleaved(g,fixed,sea,greenRef);
    }
    classes(g);
    ownership(g);
    g.diagnostics();
    std::printf("scene_imgui pixel checks: failures=%u\n",failures);
    return failures?1:0;
}
