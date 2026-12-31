// WARP: OMSetRenderTargets can silently null PS t0. Test both the query and
// the next tape after the output was removed again. Deliberate #7/#9 must
// occur equally in native and replay, never in the inherited state.
#include "scene/recorder.hpp"
#include "scene/player.hpp"
#include <d3d11sdklayers.h>
#include <wrl/client.h>
#include <array>
#include <cstdio>
#include <cstdlib>

using Microsoft::WRL::ComPtr;
using namespace perf::scene;
namespace perf::scene { double Now() { return 0; } }
static int failures;
#define OK(x) do { if (FAILED(x)) { std::printf("D3D failure line %d: %s\n", __LINE__, #x); std::exit(2); } } while (0)
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

struct Rig {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext1> c;
    ComPtr<ID3D11InfoQueue> info;
    Shown shown;
    Rig() {
        ComPtr<ID3D11DeviceContext> first;
        constexpr UINT one = D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
        const auto create = [&](UINT flags) {
            return D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                      D3D11_SDK_VERSION, &d, nullptr, &first);
        };
        HRESULT hr = create(one | D3D11_CREATE_DEVICE_DEBUG);
        if (hr == DXGI_ERROR_SDK_COMPONENT_MISSING) hr = create(one);
        OK(hr);
        OK(first.As(&c));
        d.As(&info);
        if (info) info->ClearStoredMessages();
    }
    std::array<int,2> debug() {
        std::array<int,2> warnings{};
        if (!info) return warnings;
        for (UINT64 i=0; i<info->GetNumStoredMessages(); ++i) {
            SIZE_T size=0;
            OK(info->GetMessage(i,nullptr,&size));
            std::vector<unsigned char> bytes(size);
            auto* m = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
            OK(info->GetMessage(i,m,&size));
            if (m->Severity > D3D11_MESSAGE_SEVERITY_WARNING) continue;
            if (m->Severity == D3D11_MESSAGE_SEVERITY_WARNING && (m->ID == 7 || m->ID == 9)) ++warnings[m->ID == 9];
            else ++failures, std::printf("unexpected debug id=%d: %s\n",int(m->ID),m->pDescription);
        }
        info->ClearStoredMessages();
        return warnings;
    }
    void play(Tape& t) {
        size_t at=0;
        Play(t,0,t.cmds.size(),kFirst,c.Get(),d.Get(),&shown,at);
    }
    void test(bool same, UINT first, UINT mips, UINT dest, UINT samples) {
        constexpr auto format = DXGI_FORMAT_R8G8B8A8_UNORM;
        UINT n=0;
        OK(d->CheckMultisampleQualityLevels(format,samples,&n));
        if (!n) return;
        const bool ms = samples > 1;
        D3D11_TEXTURE2D_DESC tex{8,8,ms?1u:2u,1,format,{samples,0},D3D11_USAGE_DEFAULT,
                                D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET,0,0};
        ComPtr<ID3D11Texture2D> a,b,extra;
        OK(d->CreateTexture2D(&tex,nullptr,&a));
        OK(d->CreateTexture2D(&tex,nullptr,&extra));
        if (same) b=a;
        else OK(d->CreateTexture2D(&tex,nullptr,&b));
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format=format;
        sd.ViewDimension=ms ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
        if (!ms) sd.Texture2D={first,mips};
        D3D11_RENDER_TARGET_VIEW_DESC rd{};
        rd.Format=format;
        rd.ViewDimension=ms ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
        if (!ms) rd.Texture2D.MipSlice=dest;
        ComPtr<ID3D11ShaderResourceView> srv, keep;
        ComPtr<ID3D11RenderTargetView> out;
        OK(d->CreateShaderResourceView(a.Get(),&sd,&srv));
        OK(d->CreateShaderResourceView(extra.Get(),&sd,&keep));
        OK(d->CreateRenderTargetView(b.Get(),&rd,&out));
        const auto issue = [&](ID3D11DeviceContext1* ctx) {
            ctx->ClearState();
            ID3D11ShaderResourceView* views[]{srv.Get(),keep.Get()};
            ctx->PSSetShaderResources(0,2,views);
            ctx->OMSetRenderTargets(1,out.GetAddressOf(),nullptr);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
        };
        const auto bound = [&](ID3D11DeviceContext1* ctx) {
            ComPtr<ID3D11ShaderResourceView> zero,one;
            ctx->PSGetShaderResources(0,1,&zero);
            ctx->PSGetShaderResources(1,1,&one);
            CHECK(one.Get()==keep.Get());
            return zero.Get()==srv.Get();
        };
        issue(c.Get());
        const bool native = bound(c.Get());
        auto direct=debug();
        Tape t;
        t.serial=1;
        Recorder r(c.Get(),nullptr);
        r.tape=&t;
        r.owner=GetCurrentThreadId();
        issue(&r);
        const bool shadow = bound(&r);
        CHECK(t.cmds.size()==4);
        play(t);
        const bool actual = bound(c.Get());
        auto recorded=debug();
        Tape next;
        next.serial=2;
        r.tape=&next;
        r.WriteState();
        r.tape=nullptr;
        t.Clear();
        play(next);
        const bool inherited=bound(c.Get());
        auto later=debug();
        std::printf("same=%d mips=%u+%u dst=%u samples=%u native/now/first/next=%d/%d/%d/%d warnings(7,9)=%d,%d/%d,%d/%d,%d\n",
                same,first,mips,dest,samples,native,shadow,actual,inherited,direct[0],direct[1],
                recorded[0],recorded[1],later[0],later[1]);
        CHECK(direct==recorded && !later[0] && !later[1]);
        CHECK(native==shadow && native==actual && native==inherited);
        CHECK(native == !(same && first<=dest && dest-first<mips));
        c->ClearState();
    }
};
int main() {
    Rig r;
    r.test(true,0,2,0,1);
    r.test(true,0,2,1,1);
    r.test(true,1,1,1,1);
    r.test(true,0,1,1,1);
    r.test(true,1,1,0,1);
    r.test(false,0,2,0,1);
    r.test(true,0,1,0,4);
    r.test(false,0,1,0,4);
    std::printf("debug=%d failures=%d\n", r.info.Get()!=nullptr, failures);
    return failures ? 1 : 0;
}
