#include "scene/icons.hpp"
#include <cstdio>
#include <wrl/client.h>
#include <d3d11sdklayers.h>
using namespace perf::scene;
using namespace perf::scene::icons;
using Microsoft::WRL::ComPtr;
#define REQ(x) do { if (!(x)) { printf("failed: %d %s\n", __LINE__, #x); return 1; } } while(0)

int main() {
    auto path = std::make_unique<Path>();
    auto f = std::make_unique<Tape>();
    auto& t = *f;
    t.camera.system = 23;
    t.camera.good = true;
    t.camera.vp[0] = t.camera.vp[5] = t.camera.vp[15] = 1;
    t.serial = 1;
    auto& z = t.icons;
    z.n = 1;
    z.w = 800; z.h = 600;
    auto& a = z.groups[0];
    a = {1ull<<32, {0,0,0}, 400,300, 5,-3,true};
    path->Next(t,1,false);
    auto item = [&]() -> Path::Link& {return path->frames[path->index].entries[0];};
    REQ(!item().pair);
    t.serial++;
    t.camera.vp[12] = .1f;
    a.x = 440;
    path->Next(t,1,true);
    auto mid = t.camera;
    mid.vp[12] = .05f;
    path->At(mid,.5f,false);
    REQ(item().pair && std::abs(item().delta.x+20.5f)<.001f);
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11DeviceContext1> r;
    auto open = [&](UINT flags) {
        return D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,flags,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c);
    };
    REQ(SUCCEEDED(open(D3D11_CREATE_DEVICE_DEBUG)) || SUCCEEDED(open(0)));
    REQ(SUCCEEDED(c.As(&r)));
    D3D11_VIEWPORT v{0,0,800,600,0,1}, test{};
    D3D11_RECT box{400,256,500,320}, sc{};
    r->RSSetViewports(1,&v);
    r->RSSetScissorRects(1,&box);
    Cmd vp{kViewports}, rect{kScissors};
    vp.a = rect.a = 1;
    vp.p = &v; rect.p = &box;
    Canvas span(path.get(), r.Get());
    span.State(vp); span.State(rect);
    span.Draw(1);
    UINT n = 1;
    r->RSGetViewports(&n,&test);
    REQ(n==1 && std::abs(test.TopLeftX+20.5f)<.001f);
    span.Draw(1); span.Draw(0);
    r->RSGetViewports(&n,&test); r->RSGetScissorRects(&n,&sc);
    REQ(!memcmp(&test,&v,sizeof v) && !memcmp(&sc,&box,sizeof box));
    path->At(t.camera,1,true);
    REQ(!item().delta.x && !item().delta.y);
    ++t.serial;
    a.p.x = .05f; a.x = 460;
    path->Next(t,1,false);
    path->At(t.camera,.5f,true);
    REQ(item().pair && std::abs(item().delta.x+10.5f)<.001f);
    ++t.serial;
    t.camera.proj[10] = .9999f; t.camera.proj[14] = -10;
    path->Next(t,1,false);
    REQ(item().pair);  // depth-only change
    ++t.serial; t.camera.proj[0] += .25f;
    path->Next(t,1,true);
    REQ(!item().pair); // real horizontal FOV change
    ++t.serial; a.id += 1<<24;
    path->Next(t,1,false);
    REQ(!item().pair);
    ++t.serial; z.n=2; z.groups[1]=a;
    path->Next(t,1,false);
    REQ(!item().pair);
    ++t.serial; z.n=1;
    path->Next(t,1,false);
    REQ(!item().pair);
    ++t.serial; ++a.dy;
    path->Next(t,1,false);
    REQ(!item().pair);
    ++t.serial; ++t.camera.system;
    path->Next(t,1,false);
    REQ(!item().pair);
    ++t.serial; t.camera.vp[15] = -1;
    path->Next(t,1,false);
    REQ(!item().pair);
    ++t.serial; t.camera.vp[15] = 1; a.p.x=2;
    path->Next(t,1,false);
    REQ(!item().pair);
    ++t.serial; z.bad=true;
    path->Next(t,1,false);
    REQ(!path->serial);
    // Same screen column but members at different depths. A per-object
    // shift would pull it apart. The row baseline must not change.
    z.Clear(); z.w=800; z.h=600; z.n=3;
    auto& cam=t.camera;
    cam.vp[12]=0; cam.vp[11]=1;
    for (unsigned j=0;j<3;++j) {
        auto& g=z.groups[j];
        g={ (uint64_t(j+1)<<32) | (100+j), {0,0,float(j)}, 400,240+40.f*j,0,0,true };
        g.count=3; g.row=static_cast<unsigned short>(j);
        g.sx=g.x; g.sy=g.y; g.weight=1; g.w=110; g.h=40;
    }
    ++t.serial; path->Next(t,1,false);
    ++t.serial; path->Next(t,1,true);
    mid=cam;mid.vp[12]=.1f;
    path->At(mid,.5f,false);
    auto column=[&](bool paired) {
        auto& frame=path->frames[path->index];
        for (unsigned k=0;k<3;++k) {
            auto& e=frame.entries[k];
            if (e.pair!=paired || e.delta.x!=item().delta.x || e.delta.y!=item().delta.y) return false;
        }
        return true;
    };
    REQ(column(true));
    REQ(std::abs(item().delta.x-((40.f+20.f+40.f/3.f)/3.f-.5f))<.001f);
    for (unsigned tag : {1u,2u,3u,2u,1u}) {
        span.Draw(tag); r->RSGetViewports(&n,&test);
        REQ(n==1 && test.TopLeftX==item().delta.x && test.TopLeftY==item().delta.y);
    }
    span.Draw(0); r->RSGetViewports(&n,&test);
    REQ(n==1 && !memcmp(&test,&v,sizeof v));
    ++t.serial; std::swap(z.groups[0].id,z.groups[1].id);
    path->Next(t,1,true); path->At(mid,.5f,false);
    REQ(column(true));  // both identities known: only one translation in the new order
    ++t.serial; path->Next(t,1,true); path->At(mid,.5f,false);
    REQ(column(true));
    ++t.serial; z.groups[2].id=0;
    path->Next(t,1,true); path->At(mid,.5f,false);
    REQ(column(false));
    ++t.serial; z.groups[2].id=727; z.groups[2].row=1;
    path->Next(t,1,true); path->At(mid,.5f,false);
    REQ(column(false));
    ComPtr<ID3D11InfoQueue> info;
    if (SUCCEEDED(d.As(&info))) {
        for (UINT64 k=0;k<info->GetNumStoredMessages();++k) {
            size_t bytes = 0; info->GetMessage(k,nullptr,&bytes);
            std::vector<char> b(bytes);
            auto* m = reinterpret_cast<D3D11_MESSAGE*>(b.data());
            REQ(SUCCEEDED(info->GetMessage(k,m,&bytes)) && m->Severity>D3D11_MESSAGE_SEVERITY_WARNING);
        }
    }
    puts("scene icon projection, pairing, rejection and WARP state restoration OK");
    return 0;
}
