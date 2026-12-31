#pragma once
// Plays a frame that was written down (tape.hpp) on the real context, with the camera and the objects where they are to be now.
#include "perf_gpu_trace.hpp"
#include "fleet.hpp"
#include "moves.hpp"
#include "tape.hpp"
#include "tiled.hpp"
#include "icons.hpp"

namespace perf::scene {
// kFirst: never played before. kAgain: what cannot turn out differently is left out. kRewrite: another frame was played in
// between, and the buffers hold its data: everything is written again, but no question is asked twice.
enum How : int { kAgain = 0, kFirst = 1, kRewrite = 2 };
struct Turn { size_t from; How how; };

struct Shown {   // what it knows of the frame it shows and of the one before; made when a system comes into view, gone when it is left
    Moves moves;
    Fleet fleet;
    CameraPath path;
    icons::Path pins;
    tiled::Twin light;
    gpu_trace::Counts counts;       // one Guard, including any retries past a failed command
    Tape* tape = nullptr;
    double installed = 0, span = 1. / 30, last_arrival = 0;
    const Tape* played = nullptr;   // the frame played last, wholly or in part
    uint64_t played_serial = 0;
    // From where and how the frame is to be played now. part: for the main thread, which waits for what it wrote down so far.
    Turn Next(const Tape& t, bool fresh, bool part) {
        const bool same = played == &t && played_serial == t.serial;
        played = &t, played_serial = t.serial;
        if (part) return {same ? t.played : 0, kFirst};
        return {0, fresh ? kFirst : same ? kAgain : kRewrite};
    }
    double Alpha(double now) const { return installed ? std::clamp((now - installed) / (span * 1.05), 0., 1.) : 1; }
};

inline void Write(const Tape& t, const Cmd& c, ID3D11DeviceContext1* r, Shown& s, size_t at) {
    D3D11_MAPPED_SUBRESOURCE x;
    if (!Issued{s.counts, at}.Discard(r, (ID3D11Resource*)c.p, c.d, x)) return;
    if (c.stage & kBodiesIn) s.moves.Fill(t, c, x.pData);
    else if (c.stage & kCameraIn) s.path.Fill(c, x.pData);
    else memcpy(x.pData, c.q, c.a);
    r->Unmap((ID3D11Resource*)c.p, 0);
}

// The commands [from, to) of a frame.
// s: null for a tape of nothing but state. at: the command being played.
inline void Play(Tape& t, size_t from, size_t to, How how, ID3D11DeviceContext1* r, ID3D11Device* device, Shown* s, size_t& at) {
    gpu_trace::Counts unused;
    auto& counts = s ? s->counts : unused;   // restoring state after join is not a picture
    if (s) s->light.Begin();
    const bool shift = s && s->tape == &t && s->pins.serial == t.serial && t.icons.tagged && !from;
    icons::Canvas ui(shift ? &s->pins : nullptr, r);
    for (size_t k = from; k < to; ++k) {
        at = k;
        if (s) gpu_trace::Cursor(k);
        const Cmd& c = t.cmds[k];
        auto* restore = s && c.stage == tiled::kTile ? s->light.Bind(c, s->path, device, r, {counts, k}) : nullptr;
        const auto one = [&] { return c.b == 1 ? (void* const*)&c.p : (void* const*)c.p; };
        if (shift) {
            if (c.op >= kDraw && c.op <= kDrawAuto) ui.Draw(c.stage);
            else if (c.op == kViewports || c.op == kScissors || c.op == kClearState) ui.State(c);
            else if (c.op == kTargets || c.op >= kCraftHulls) ui.Reset();
        }
        switch (c.op) {
        case kClearState: r->ClearState(); break;
        case kLayout: r->IASetInputLayout((ID3D11InputLayout*)c.p); break;
        case kVertex:
            if (c.b == 1) r->IASetVertexBuffers(c.a, 1, (ID3D11Buffer* const*)&c.p, &c.c, &c.d);
            else r->IASetVertexBuffers(c.a, c.b, (ID3D11Buffer* const*)c.p, (UINT*)c.q, (UINT*)c.q + c.b);
            break;
        case kIndex: r->IASetIndexBuffer((ID3D11Buffer*)c.p, (DXGI_FORMAT)c.a, c.b); break;
        case kTopology: r->IASetPrimitiveTopology((D3D11_PRIMITIVE_TOPOLOGY)c.a); break;
        case kShader:
            if (c.a && how == kFirst)
                gpu_trace::Step(gpu_trace::Track::Shader, c.a == 2 ? "shader.exhaust.play" : "shader.mesh.play", 0, t.serial);
            switch (c.stage) {
            case VS: r->VSSetShader((ID3D11VertexShader*)c.p, (ID3D11ClassInstance* const*)c.q, c.b); break;
            case PS: r->PSSetShader((ID3D11PixelShader*)c.p, (ID3D11ClassInstance* const*)c.q, c.b); break;
            case GS: r->GSSetShader((ID3D11GeometryShader*)c.p, (ID3D11ClassInstance* const*)c.q, c.b); break;
            case HS: r->HSSetShader((ID3D11HullShader*)c.p, (ID3D11ClassInstance* const*)c.q, c.b); break;
            case DS: r->DSSetShader((ID3D11DomainShader*)c.p, (ID3D11ClassInstance* const*)c.q, c.b); break;
            case CS: r->CSSetShader((ID3D11ComputeShader*)c.p, (ID3D11ClassInstance* const*)c.q, c.b); break;
            }
            break;
#define EACH(what, ...) switch (c.stage) { case VS: r->VS##what(__VA_ARGS__); break; case PS: r->PS##what(__VA_ARGS__); break; case GS: r->GS##what(__VA_ARGS__); break; \
                                       case HS: r->HS##what(__VA_ARGS__); break; case DS: r->DS##what(__VA_ARGS__); break; case CS: r->CS##what(__VA_ARGS__); break; }
        case kConstants: EACH(SetConstantBuffers, c.a, c.b, (ID3D11Buffer* const*)one()) break;
        case kConstants1: EACH(SetConstantBuffers1, c.a, c.b, (ID3D11Buffer* const*)c.p, (UINT*)c.q, (UINT*)c.q + c.b) ++counts.cb1; break;
        case kResources: EACH(SetShaderResources, c.a, c.b, (ID3D11ShaderResourceView* const*)one()) break;
        case kSamplers: EACH(SetSamplers, c.a, c.b, (ID3D11SamplerState* const*)one()) break;
#undef EACH
        case kTargets: r->OMSetRenderTargets(c.a, (ID3D11RenderTargetView* const*)c.p, (ID3D11DepthStencilView*)c.q); break;
        case kBlend: r->OMSetBlendState((ID3D11BlendState*)c.p, (const float*)c.q, c.a); break;
        case kDepth: r->OMSetDepthStencilState((ID3D11DepthStencilState*)c.p, c.a); break;
        case kRaster: r->RSSetState((ID3D11RasterizerState*)c.p); break;
        case kViewports: r->RSSetViewports(c.a, (const D3D11_VIEWPORT*)c.p); break;
        case kScissors: r->RSSetScissorRects(c.a, (const D3D11_RECT*)c.p); break;
        case kDraw: r->Draw(c.a, c.b); ++counts.draws; break;
        case kDrawIndexed: r->DrawIndexed(c.a, c.b, (INT)c.c); ++counts.draws; break;
        case kDrawInstanced: r->DrawInstanced(c.a, c.b, c.c, c.d); ++counts.draws; break;
        case kDrawIndexedInstanced: r->DrawIndexedInstanced(c.a, c.b, c.c, (INT)c.d, c.e); ++counts.draws; break;
        case kDrawAuto: r->DrawAuto(); ++counts.draws; break;
        case kDispatch: r->Dispatch(c.a, c.b, c.c); break;
        case kClearTarget: r->ClearRenderTargetView((ID3D11RenderTargetView*)c.p, (const float*)c.q); break;
        case kClearDepth: { float z; memcpy(&z, &c.b, 4); r->ClearDepthStencilView((ID3D11DepthStencilView*)c.p, c.a, z, (UINT8)c.c); break; }
        case kUavs: r->CSSetUnorderedAccessViews(c.a, c.b, (ID3D11UnorderedAccessView* const*)c.p, nullptr); break;
        case kWrite: if (how || c.stage) Write(t, c, r, *s, k); break;
        case kUpdate:
            if (!how && !(c.stage & kRewritten)) break;
            if (c.stage & kBoxed) { const auto* b = (const D3D11_BOX*)c.q; r->UpdateSubresource((ID3D11Resource*)c.p, c.a, b, *(void**)(b + 1), c.b, c.c); }
            else r->UpdateSubresource((ID3D11Resource*)c.p, c.a, nullptr, c.q, c.b, c.c);
            break;
        case kCopy: r->CopyResource((ID3D11Resource*)c.p, (ID3D11Resource*)c.q); break;
        case kCopyRegion: {
            const auto* a = (const UINT*)c.q;
            auto* const* two = (ID3D11Resource* const*)c.p;
            r->CopySubresourceRegion(two[0], c.a, a[0], a[1], a[2], two[1], c.b, a[3] ? (const D3D11_BOX*)(a + 4) : nullptr);
            break;
        }
        case kResolve: r->ResolveSubresource((ID3D11Resource*)c.p, c.a, (ID3D11Resource*)c.q, c.b, (DXGI_FORMAT)c.c); break;
        case kMips: r->GenerateMips((ID3D11ShaderResourceView*)c.p); break;
        case kBegin: if (how == kFirst) r->Begin((ID3D11Asynchronous*)c.p); break;
        case kEnd: if (how == kFirst) r->End((ID3D11Asynchronous*)c.p); break;
        case kCraftHulls: { const CraftDraw& d = t.craft_draws[c.a]; s->fleet.Hulls(t.looks[d.view], d, s->path.now, s->moves.alpha, device, r, s->moves.pool, {counts, k}); break; }
        case kCraftRecords: { const FlameSets& f = t.flame_sets[c.a]; s->fleet.Records(t.looks[f.view], f, (ID3D11Buffer*)c.p, c.b, s->path.now, s->moves.alpha, r, s->moves.pool, {counts, k}); break; }
        case kCraftFlames: if (const int n = s->fleet.Flames((int)c.b, (int)c.c)) r->DrawIndexedInstanced(c.a, (UINT)n, 0, 0, 0), ++counts.draws; break;
        case kCraftTrails: s->fleet.Trails(s->moves.alpha, device, r, s->moves.pool, {counts, k}); break;
        }
        if (restore) r->PSSetConstantBuffers(0, 1, &restore);
    }
    ui.Reset();
}
}  // namespace perf::scene
