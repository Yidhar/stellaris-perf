// Observe creation, including calls made through the engine's cached device
// pointers. Use the SDK's typed slots. No allocation, context methods, DXGI
// calls or resource references on this path.
#define CINTERFACE
#define D3D11_NO_HELPERS
#include <d3d11_4.h>
#include "perf_device_trace.hpp"
#include "perf_gpu_trace.hpp"
#include <atomic>
#include <tuple>
#include <intrin.h>
#include <type_traits>
#include <cstddef>
#include <cstring>
#pragma comment(lib, "dxguid.lib")

namespace perf::device_trace {
namespace {
using Device = ID3D11Device5;
using Table = ID3D11Device5Vtbl;

// Never recycle a dispatch table under an asynchronous caller. Once
// published both tables stay immutable, even between views. Only attach
// when the DLL already has process lifetime.
// The native runtime also dispatches private methods through this
// pointer. Preserve the complete contiguous executable prefix, including
// the metadata word at -1. Never publish a guessed or truncated table.
constexpr size_t Public = sizeof(Table) / sizeof(uintptr_t);
constexpr size_t Limit = 512;
struct Dispatch {
    uintptr_t meta;
    Table api;
    uintptr_t extra[Limit - Public];
};
static_assert(offsetof(Dispatch, api) == sizeof(uintptr_t));
static_assert(sizeof(Dispatch) == (Limit + 1) * sizeof(uintptr_t));
Dispatch original{}, copy{};
Table& observed = copy.api;
size_t savedCount{};

DWORD access(const void* p) noexcept {
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(p, &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & PAGE_GUARD)) return 0;
    return m.Protect & 0xff;
}
constexpr DWORD writable = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD readable = writable | PAGE_READONLY | PAGE_EXECUTE_READ;
constexpr DWORD code = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

// Aligned word reads do not straddle pages. Refuse an unreadable end,
// including a guard page, or a table with no terminator below the cap.
size_t snapshot(Table* table, Dispatch& out) noexcept {
    const auto p = reinterpret_cast<uintptr_t>(table);
    if (p < sizeof p || p % alignof(uintptr_t) || p > UINTPTR_MAX - sizeof out) return 0;
    __try {
        for (size_t i = 0; i <= Limit; ++i) {
            const auto* at = reinterpret_cast<const void*>(p - sizeof p + i * sizeof p);
            if (!(access(at) & readable)) return 0;
            uintptr_t value;
            std::memcpy(&value, at, sizeof value);
            if (i && !(access(reinterpret_cast<void*>(value)) & code))
                return i > Public ? i - 1 : 0;
            std::memcpy(reinterpret_cast<unsigned char*>(&out) + i * sizeof value, &value, sizeof value);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return 0;
}

Table* saved{};
std::atomic<Device*> active{};

template<class T, class... Rest>
inline uint64_t sizeOf([[maybe_unused]] T p, [[maybe_unused]] Rest... args) noexcept {
    using D = std::remove_cv_t<std::remove_pointer_t<T>>;
    if constexpr (std::is_same_v<D, D3D11_BUFFER_DESC>) return p ? p->ByteWidth : 0;
    else if constexpr (std::is_same_v<D, D3D11_TEXTURE1D_DESC>) return p ? p->Width : 0;
    else if constexpr (std::is_same_v<D, D3D11_TEXTURE2D_DESC> || std::is_same_v<D, D3D11_TEXTURE2D_DESC1> ||
                       std::is_same_v<D, D3D11_TEXTURE3D_DESC> || std::is_same_v<D, D3D11_TEXTURE3D_DESC1>)
        return p ? (uint64_t(p->Width) << 32) | p->Height : 0;
    else if constexpr (std::is_same_v<D, D3D11_INPUT_ELEMENT_DESC>) return std::get<2>(std::tie(args...));
    else if constexpr (std::is_void_v<D>) return std::get<0>(std::tie(args...)); // shader bytecode
    else return 0; // a state or view has no byte extent of its own
}

template<auto Member, typename F> struct Method;
template<auto Member, class... A>
struct Method<Member, HRESULT (STDMETHODCALLTYPE *)(Device*, A...)> {
    inline static const char* label;
    static HRESULT STDMETHODCALLTYPE Call(Device* d, A... args) {
        const auto fn = original.api.*Member;
        if (active.load(std::memory_order_acquire) != d) return fn(d, args...);
        struct Borrow {
            bool owns;
            ~Borrow() { if (owns) LeaveCreate(); }
        } guard{EnterCreate(_ReturnAddress())};
        const auto size = sizeOf(args...);
        gpu_trace::Step(gpu_trace::Track::Create, label, S_OK, size);
        const HRESULT hr = fn(d, args...);
        if (FAILED(hr)) {
            gpu_trace::Step(gpu_trace::Track::Create, label, hr, size);
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG ||
                hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
                gpu_trace::Lost(gpu_trace::Role::Scene, label, hr, reinterpret_cast<ID3D11Device*>(d));
        }
        return hr;
    }
};

void prepare(Table* from, const Dispatch& image, size_t count) noexcept {
    original = copy = image;
    savedCount = count;
#define TRACE(m, suffix) do { using F = Method<&Table::m, decltype(Table::m)>; \
    F::label = #m suffix; observed.m = F::Call; } while (false)
    TRACE(CreateBuffer, ".bytes");
    TRACE(CreateTexture1D, ".width");
    TRACE(CreateTexture2D, ".wh");
    TRACE(CreateTexture2D1, ".wh");
    TRACE(CreateTexture3D, ".wh");
    TRACE(CreateTexture3D1, ".wh");
    TRACE(CreateInputLayout, ".bytes");
    TRACE(CreateVertexShader, ".bytes");
    TRACE(CreatePixelShader, ".bytes");
    TRACE(CreateComputeShader, ".bytes");
    TRACE(CreateGeometryShader, ".bytes");
    TRACE(CreateGeometryShaderWithStreamOutput, ".bytes");
    TRACE(CreateHullShader, ".bytes");
    TRACE(CreateDomainShader, ".bytes");
#define OBSERVE(m) TRACE(m, "")
    OBSERVE(CreateShaderResourceView);
    OBSERVE(CreateShaderResourceView1);
    OBSERVE(CreateUnorderedAccessView);
    OBSERVE(CreateUnorderedAccessView1);
    OBSERVE(CreateRenderTargetView);
    OBSERVE(CreateRenderTargetView1);
    OBSERVE(CreateDepthStencilView);
    OBSERVE(CreateClassLinkage);
    OBSERVE(CreateBlendState);
    OBSERVE(CreateBlendState1);
    OBSERVE(CreateDepthStencilState);
    OBSERVE(CreateRasterizerState);
    OBSERVE(CreateRasterizerState1);
    OBSERVE(CreateRasterizerState2);
    OBSERVE(CreateSamplerState);
    OBSERVE(CreateQuery);
    OBSERVE(CreateQuery1);
    OBSERVE(CreatePredicate);
    OBSERVE(CreateCounter);
    OBSERVE(CreateDeferredContext);
    OBSERVE(CreateDeferredContext1);
    OBSERVE(CreateDeferredContext2);
    OBSERVE(CreateDeferredContext3);
    OBSERVE(CreateDeviceContextState);
    OBSERVE(CreateFence);
#undef OBSERVE
#undef TRACE
    saved = from;
}
bool replace(Device* d, Table* from, Table* to) noexcept {
    return InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(&d->lpVtbl), to, from) == from;
}
} // namespace

bool Start(void* raw) noexcept {
    auto* d = static_cast<Device*>(raw);
    if (!d || active.load() || (uintptr_t(d) % alignof(void*)) || !(access(d) & writable)) return false;
    auto* table = d->lpVtbl;
    if (saved && table != saved) return false;
    Dispatch image{};
    const size_t count = snapshot(table, image);
    if (!count || (saved && (count != savedCount || std::memcmp(&original, &image, sizeof image)))) return false;
    Device* five = nullptr;
    auto* base = static_cast<ID3D11Device*>(raw);
    if (FAILED(base->lpVtbl->QueryInterface(base, IID_ID3D11Device5, reinterpret_cast<void**>(&five)))) return false;
    const bool same = five == d;
    five->lpVtbl->Release(five);
    if (!same) return false;
    if (!saved) prepare(table, image, count);
    if (saved != d->lpVtbl || !replace(d, saved, &observed)) return false;
    active.store(d, std::memory_order_release);
    return true;
}

void Stop() noexcept {
    if (auto* d = active.exchange(nullptr)) {
        // Do not overwrite anybody else's later change.
        if (!replace(d, &observed, saved)) gpu_trace::Step("device.trace.detached.elsewhere");
    }
}
} // namespace perf::device_trace
