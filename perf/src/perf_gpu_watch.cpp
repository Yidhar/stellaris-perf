#ifdef PERF_TEST_FAULTS
// Observe the actual immediate context, including pointers cached before the
// recorder took over. Do not instrument DXGI or the shared D3D runtime table.
// The SDK's C interface gives every forwarder its exact signature.
#define CINTERFACE
#define D3D11_NO_HELPERS
#include <d3d11_4.h>
#include <intrin.h>
#include "perf_gpu_watch.hpp"
#include "perf_fault.hpp"
#include "perf_scene.hpp"
#include "perf_tweaks.hpp"
#pragma comment(lib, "dxguid.lib")

namespace perf::gpu_watch {
namespace {
using Context = ID3D11DeviceContext4;
using Table = ID3D11DeviceContext4Vtbl;
Table original{}, observed{};
Context* watched{};
Table* saved{};
const int* depth{};
DWORD owner{};
int testing{}, version{};
bool old{};
struct Site { const char* method; void* caller; uint64_t count; };
struct Report {
    uint64_t bypass{}, sync{}, present{}, excess{};
    unsigned used{};
    Site sites[64]{};
} report;

// Only the owner writes, and only between Start and Stop. No logging, locks
// or allocations on a context call. Record the module/RVA after joining.
void Visit(const char* name, void* pc) noexcept {
    if (testing) { ++report.present; return; }
    if (*depth) { ++report.sync; return; }
    ++report.bypass;
    for (unsigned i = 0; i < report.used; ++i) {
        auto& s = report.sites[i];
        if (s.caller == pc && s.method == name) { ++s.count; return; }
    }
    if (report.used == _countof(report.sites)) { ++report.excess; return; }
    report.sites[report.used++] = Site{name, pc, 1};
}

template<auto Member, typename Signature> struct Method;
template<auto Member, typename R, typename... Args>
struct Method<Member, R (STDMETHODCALLTYPE *)(Context*, Args...)> {
    inline static const char* name;
    static R STDMETHODCALLTYPE Call(Context* self, Args... args) {
        if (GetCurrentThreadId() == owner && self == watched && scene::Recording())
            Visit(name, _ReturnAddress());
        return (original.*Member)(self, args...);
    }
};

// The base and extended methods share one pointer on D3D11. Only read the
// prefix supported on this object. IUnknown and ID3D11DeviceChild are not
// context commands: the recorder itself forwards GetDevice, for example.
bool Same(REFIID iid) noexcept {
    Context* p = nullptr;
    if (FAILED(saved->QueryInterface(watched, iid, reinterpret_cast<void**>(&p)))) return false;
    const bool same = p == watched;
    p->lpVtbl->Release(p);
    return same;
}
void Prepare() noexcept {
    version = Same(IID_ID3D11DeviceContext4) ? 4 : Same(IID_ID3D11DeviceContext3) ? 3 :
              Same(IID_ID3D11DeviceContext2) ? 2 : 1;
    const size_t size = version == 4 ? sizeof(Table) : version == 3 ? sizeof(ID3D11DeviceContext3Vtbl) :
                        version == 2 ? sizeof(ID3D11DeviceContext2Vtbl) : sizeof(ID3D11DeviceContext1Vtbl);
    memcpy(&original, saved, size);
    observed = original;
#define TRACK(m) do { using F = Method<&Table::m, decltype(Table::m)>; F::name = #m; observed.m = F::Call; } while (false)
#define STAGE(s) TRACK(s##SetConstantBuffers); TRACK(s##SetShaderResources); TRACK(s##SetShader); TRACK(s##SetSamplers); \
                 TRACK(s##GetConstantBuffers); TRACK(s##GetShaderResources); TRACK(s##GetShader); TRACK(s##GetSamplers); \
                 TRACK(s##SetConstantBuffers1); TRACK(s##GetConstantBuffers1)
    STAGE(VS); STAGE(PS); STAGE(HS); STAGE(DS); STAGE(GS); STAGE(CS);
#undef STAGE
    TRACK(Draw); TRACK(DrawIndexed); TRACK(DrawIndexedInstanced); TRACK(DrawInstanced); TRACK(DrawAuto);
    TRACK(DrawIndexedInstancedIndirect); TRACK(DrawInstancedIndirect); TRACK(Dispatch); TRACK(DispatchIndirect);
    TRACK(Map); TRACK(Unmap); TRACK(Begin); TRACK(End); TRACK(GetData); TRACK(SetPredication); TRACK(GetPredication);
    TRACK(IASetInputLayout); TRACK(IASetVertexBuffers); TRACK(IASetIndexBuffer); TRACK(IASetPrimitiveTopology);
    TRACK(IAGetInputLayout); TRACK(IAGetVertexBuffers); TRACK(IAGetIndexBuffer); TRACK(IAGetPrimitiveTopology);
    TRACK(OMSetRenderTargets); TRACK(OMSetRenderTargetsAndUnorderedAccessViews); TRACK(OMSetBlendState); TRACK(OMSetDepthStencilState);
    TRACK(OMGetRenderTargets); TRACK(OMGetRenderTargetsAndUnorderedAccessViews); TRACK(OMGetBlendState); TRACK(OMGetDepthStencilState);
    TRACK(SOSetTargets); TRACK(SOGetTargets); TRACK(CSSetUnorderedAccessViews); TRACK(CSGetUnorderedAccessViews);
    TRACK(RSSetState); TRACK(RSSetViewports); TRACK(RSSetScissorRects); TRACK(RSGetState); TRACK(RSGetViewports); TRACK(RSGetScissorRects);
    TRACK(CopySubresourceRegion); TRACK(CopyResource); TRACK(UpdateSubresource); TRACK(CopyStructureCount);
    TRACK(ClearRenderTargetView); TRACK(ClearUnorderedAccessViewUint); TRACK(ClearUnorderedAccessViewFloat); TRACK(ClearDepthStencilView);
    TRACK(GenerateMips); TRACK(SetResourceMinLOD); TRACK(GetResourceMinLOD); TRACK(ResolveSubresource); TRACK(ExecuteCommandList);
    TRACK(ClearState); TRACK(Flush); TRACK(GetType); TRACK(GetContextFlags); TRACK(FinishCommandList);
    TRACK(CopySubresourceRegion1); TRACK(UpdateSubresource1); TRACK(DiscardResource); TRACK(DiscardView);
    TRACK(SwapDeviceContextState); TRACK(ClearView); TRACK(DiscardView1);
    if (version >= 2) {
        TRACK(UpdateTileMappings); TRACK(CopyTileMappings); TRACK(CopyTiles); TRACK(UpdateTiles); TRACK(ResizeTilePool);
        TRACK(TiledResourceBarrier); TRACK(IsAnnotationEnabled); TRACK(SetMarkerInt); TRACK(BeginEventInt); TRACK(EndEvent);
    }
    if (version >= 3) { TRACK(Flush1); TRACK(SetHardwareProtectionState); TRACK(GetHardwareProtectionState); }
    if (version >= 4) { TRACK(Signal); TRACK(Wait); }
#undef TRACK
}
bool Replace(Table* from, Table* to) noexcept {
    return InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(&watched->lpVtbl), to, from) == from;
}
} // namespace

PresentScope::PresentScope() noexcept { ++testing; }
PresentScope::~PresentScope() noexcept { --testing; }

void Start(ID3D11DeviceContext1* immediate, const int* syncDepth) noexcept {
    owner = GetCurrentThreadId();
    old = fault::On(fault::kOldCapture);
    depth = syncDepth;
    report = {};
    watched = reinterpret_cast<Context*>(immediate);
    saved = watched->lpVtbl;
    Prepare();
    if (!Replace(saved, &observed)) watched = nullptr;
}

void Stop() noexcept {
    if (!depth) return; // startup may have failed before Start
    const bool installed = watched != nullptr;
    const bool restored = installed && Replace(&observed, saved);
    watched = nullptr;
    depth = nullptr;
    try {
        Log("gpu_watch: old=%d installed=%d restored=%d context=%d bypass=%llu sync=%llu present=%llu excess=%llu",
            old, installed, restored, version, report.bypass, report.sync, report.present, report.excess);
        for (unsigned i = 0; i < report.used; ++i) {
            const auto& s = report.sites[i];
            MEMORY_BASIC_INFORMATION m{};
            char path[MAX_PATH]{};
            const char* name = "?";
            if (VirtualQuery(s.caller, &m, sizeof(m)) && m.Type == MEM_IMAGE &&
                GetModuleFileNameA(static_cast<HMODULE>(m.AllocationBase), path, _countof(path))) {
                const char* slash = strrchr(path, '\\');
                name = slash ? slash + 1 : path;
            }
            Log("gpu_watch: %s caller=%s+0x%llX count=%llu", s.method, name,
                uintptr_t(s.caller) - uintptr_t(m.AllocationBase), s.count);
        }
    } catch (...) {}
}
} // namespace perf::gpu_watch
#endif
