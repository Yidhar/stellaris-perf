// No game. Regressions for nested readback and camera false positives on WARP.
#include "scene/recorder.hpp"
#include "scene/moves.hpp"

#include <d3d11sdklayers.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>

using namespace perf::scene;
using Microsoft::WRL::ComPtr;
static int failures;
#define CHECK(x) do { if (!(x)) ++failures, std::printf("FAILED line %d: %s\n", __LINE__, #x); } while (0)
#define OK(x) do { if (FAILED(x)) { std::printf("D3D failure line %d: %s\n", __LINE__, #x); std::exit(2); } } while (0)

struct Lease final : Host {
    int depth = 0;
    void Sync() override { ++depth; }
    void SyncDone() override { --depth; }
    void Note(const char*) override {}
    void Cannot(const char*) override { CHECK(false); }
    void Gone() override { CHECK(false); }
};

static void Nested(ID3D11Device* device, ID3D11DeviceContext1* c, bool same, bool reverse) {
    const D3D11_TEXTURE2D_DESC desc{8, 8, 2, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0},
                                    D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
    ComPtr<ID3D11Texture2D> a, b;
    OK(device->CreateTexture2D(&desc, nullptr, &a));
    if (same) b = a;
    else OK(device->CreateTexture2D(&desc, nullptr, &b));
    Lease lease;
    Tape tape;
    Recorder recorder(c, &lease);
    recorder.owner = GetCurrentThreadId();
    recorder.tape = &tape;
    const UINT sub = same ? 1u : 0u;
    D3D11_MAPPED_SUBRESOURCE ma{}, mb{};
    OK(recorder.Map(a.Get(), 0, D3D11_MAP_READ, 0, &ma));
    OK(recorder.Map(b.Get(), sub, D3D11_MAP_READ, 0, &mb));
    CHECK(ma.pData && mb.pData && lease.depth == 2);
    if (reverse) recorder.Unmap(b.Get(), sub);
    else recorder.Unmap(a.Get(), 0);
    CHECK(lease.depth == 1);
    if (reverse) recorder.Unmap(a.Get(), 0);
    else recorder.Unmap(b.Get(), sub);
    std::printf("nested same=%d reverse=%d finalDepth=%d\n", same, reverse, lease.depth);
    CHECK(lease.depth == 0);
    // Leave the device balanced even when testing a recorder with the old bug.
    if (lease.depth) {
        if (reverse || !same) c->Unmap(a.Get(), 0);
        else c->Unmap(b.Get(), sub);
    }
}

static Camera Eye(float x) {
    Camera e{};
    e.system = 1;
    e.good = true;
    for (int i = 0; i < 4; ++i) e.inv_view[5*i] = e.view[5*i] = e.proj[5*i] = e.vp[5*i] = 1;
    e.inv_view[12] = e.position[0] = x;
    e.view[12] = e.vp[12] = -x;
    return e;
}

static void Candidate(ID3D11Device* device, UINT bind, bool packed, bool inverse) {
    // Vertex colour 0xffffffff is NaN when a 16-byte vertex is read as four floats.
    // A single NaN in each row poisons every dot product in that row.
    const Camera here = Eye(0), there = Eye(1);
    CameraPath path;
    path.Next(here, 1);
    path.Next(there, 1);
    path.At(.5f);
    float data[20]{};
    if (packed) {
        const uint32_t white = 0xffffffffu;
        for (int i = 0; i < 4; ++i) {
            data[i*4] = float(i + 1);
            memcpy(&data[i*4 + 3], &white, sizeof white);
        }
    } else memcpy(data, inverse ? there.inv_view : there.vp, 64);
    D3D11_BUFFER_DESC desc{sizeof data, D3D11_USAGE_DYNAMIC, bind, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ComPtr<ID3D11Buffer> buffer;
    OK(device->CreateBuffer(&desc, nullptr, &buffer));
    Cmd cmd{kWrite};
    cmd.p = buffer.Get(), cmd.q = data, cmd.a = cmd.d = sizeof data;
    path.Mark(cmd);
    float out[20]{};
    if (cmd.stage & kCameraIn) path.Fill(cmd, out);
    else memcpy(out, data, sizeof out);
    const bool camera = bind == D3D11_BIND_CONSTANT_BUFFER && !packed;
    const bool edited = memcmp(data, out, sizeof data) != 0;
    std::printf("camera bind=%u packed=%d inv=%d marked=%u edited=%d\n",
                bind, packed, inverse, unsigned(cmd.stage & kCameraIn), edited);
    CHECK(bool(cmd.stage & kCameraIn) == camera && edited == camera);
    if (camera) CHECK(out[12] == (inverse ? .5f : -.5f));
}

static void Singular() {
    CameraPath path;
    Camera next = Eye(1);
    next.proj[0] = next.vp[0] = 0;
    path.Next(Eye(0), 1);
    path.Next(next, 1);
    path.At(.5f);
    CHECK(path.exact && path.now.position[0] == next.position[0]);
}

// Observe only the existing command stream. Neither the number of writes
// nor their original coalescing is allowed to change (including case C).
static void AppendCounts(ID3D11Device* device, ID3D11DeviceContext1* ctx) {
    using namespace perf::gpu_trace;
    ComPtr<ID3D11Buffer> vb, dst;
    D3D11_BUFFER_DESC desc{256, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE};
    OK(device->CreateBuffer(&desc, nullptr, &vb));
    desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    OK(device->CreateBuffer(&desc, nullptr, &dst));
    Lease lease;
    Recorder r(ctx, &lease);
    Tape t;
    r.tape = &t;
    r.owner = GetCurrentThreadId();
    auto begin = [&] { t.Clear(); ++t.serial; };
    auto put = [&](bool discard, UINT word) {
        D3D11_MAPPED_SUBRESOURCE m{};
        OK(r.Map(vb.Get(), 0, discard ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &m));
        static_cast<UINT*>(m.pData)[word] = word + 123;
        r.Unmap(vb.Get(), 0);
        return m.pData;
    };
    auto expect = [](unsigned cross, unsigned split, unsigned early) {
        CHECK(appendCross.total.load() == cross);
        CHECK(appendSplit.total.load() == split);
        CHECK(appendEarly.total.load() == early);
    };
    begin(); put(true, 0); put(false, 2); put(false, 4); expect(0,0,0);
    begin(); put(false, 7); put(false, 8); expect(1,0,0);  // B
    begin(); auto data = put(false, 0);
    t.played = t.cmds.size();  // the exact one-based Sync boundary
    CHECK(put(false, 7) == data && put(false, 8) == data && t.cmds.size() == 1);
    expect(2,1,0); // C: one split, not one per Map
    begin(); D3D11_BOX box{0,0,0,4,1,1};
    r.CopySubresourceRegion(dst.Get(),0,0,0,0,vb.Get(),0,&box);
    put(false,7); put(false,8); expect(3,1,1); // D
    CHECK(appendCross.firstSerial == 2 && appendSplit.firstSerial == 3 && appendEarly.firstSerial == 4);
    CHECK(appendCross.firstBytes == 256 && appendSplit.firstBytes == 256 && appendEarly.firstBytes == 256);
    ID3D11Buffer* p = vb.Get();
    const UINT stride = 16, off = 0;
    begin(); r.IASetVertexBuffers(0,1,&p,&stride,&off);
    r.IASetVertexBuffers(0,1,nullptr,&stride,&off); r.Draw(3,0);
    put(true,0); put(false,7); expect(3,1,1); // replaced before any use
    begin(); r.IASetVertexBuffers(0,1,&p,&stride,&off); r.Draw(3,0);
    put(true,0); put(false,7); expect(3,1,2); // first write was DISCARD
    begin(); r.IASetIndexBuffer(p, DXGI_FORMAT_R16_UINT,0); r.Draw(3,0);
    put(true,0); put(false,7); expect(3,1,2); // non-indexed
    begin(); r.CopyResource(p,dst.Get()); put(false,7); expect(3,1,2);
    begin(); r.Draw(3,0); r.IASetVertexBuffers(0,1,&p,&stride,&off); r.ClearState(); r.Draw(3,0);
    put(true,0); put(false,7); expect(3,1,2);
    begin(); r.CopyResource(p,dst.Get()); t.played = t.cmds.size();
    put(false,7); expect(3,2,2);  // copy was already played
    begin(); r.IASetVertexBuffers(0,1,&p,&stride,&off); r.Draw(0,0);
    put(true,0); put(false,7); expect(3,2,2); // zero vertices
    begin(); r.IASetVertexBuffers(0,1,&p,&stride,&off); r.Draw(3,0);
    put(true,0); put(false,1); put(true,2); put(false,3); expect(3,2,3);
    std::printf("append cross=%llu split=%llu early=%llu first=%llu/%llu/%llu bytes=%u\n",
                appendCross.total.load(), appendSplit.total.load(), appendEarly.total.load(),
                appendCross.firstSerial, appendSplit.firstSerial, appendEarly.firstSerial, appendEarly.firstBytes);
}

int main() {
    constexpr UINT one = D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> first;
    ComPtr<ID3D11DeviceContext1> c;
    const auto create = [&](UINT flags) {
        return D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                 D3D11_SDK_VERSION, &device, nullptr, &first);
    };
    HRESULT hr = create(one | D3D11_CREATE_DEVICE_DEBUG);
    if (hr == DXGI_ERROR_SDK_COMPONENT_MISSING) hr = create(one);
    OK(hr);
    OK(first.As(&c));
    ComPtr<ID3D11InfoQueue> info;
    device.As(&info);
    if (info) info->ClearStoredMessages();
    for (bool same : {false, true}) for (bool reverse : {false, true})
        Nested(device.Get(), c.Get(), same, reverse);
    Candidate(device.Get(), D3D11_BIND_VERTEX_BUFFER, true, false);
    Candidate(device.Get(), D3D11_BIND_INDEX_BUFFER, false, false);
    Candidate(device.Get(), D3D11_BIND_CONSTANT_BUFFER, true, false);
    Candidate(device.Get(), D3D11_BIND_CONSTANT_BUFFER, false, false);
    Candidate(device.Get(), D3D11_BIND_CONSTANT_BUFFER, false, true);
    Singular();
    AppendCounts(device.Get(), c.Get());
    int messages = 0;
    if (info) for (UINT64 i = 0; i < info->GetNumStoredMessages(); ++i) {
        SIZE_T size = 0;
        OK(info->GetMessage(i, nullptr, &size));
        std::vector<unsigned char> bytes(size);
        auto* m = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        OK(info->GetMessage(i, m, &size));
        if (m->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
            ++messages;
            std::printf("debug id=%d: %s\n", int(m->ID), m->pDescription);
        }
    }
    std::printf("debug=%d warningsOrWorse=%d failures=%d\n", info.Get() != nullptr, messages, failures);
    return failures || messages;
}
